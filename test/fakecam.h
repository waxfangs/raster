/* A pretend USB camera for the tests: cam.c built with -DCAM_FAKE uses these in place of
 * /dev/videoN. It behaves like the Linux driver (queued buffers, EAGAIN, ENODEV when it's
 * unplugged), makes real JPEG and YUYV pictures, and can misbehave on request. */
#ifndef FAKECAM_H
#define FAKECAM_H
#include "fakecam_ctl.h"

#define FK_BUFS 8
typedef struct { uint8_t *p; size_t len, used; uint32_t flags; int state; } FkBuf;   /* 0 yours, 1 queued, 2 done */
typedef struct { int on, node, gen, stream, w, h, fps; uint32_t fmt; double next; FkBuf b[FK_BUFS]; int nb, order[FK_BUFS], no; } FkFd;
static FkFd fkf[4];
FakeCam fakecam[FK_NODES];
char fake_root[100] = "/nowhere";
int fake_opens, fake_leaks;
static pthread_mutex_t fkm = PTHREAD_MUTEX_INITIALIZER;
#define sys_root fake_root

static double fk_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* ---- pictures: 8x8 blocks of flat color: a ramp, a moving bar, and the number of the picture as brightness top left ---- */
static void fk_color(int bx, int by, int nbx, int nby, int n, int *y, int *u, int *v)
{
    *y = 40 + 150 * bx / nbx; *u = 128; *v = 128;
    if (by > nby / 2) *u = 60 + 120 * by / nby;
    if (bx == (n / 2) % nbx) { *y = 235; *v = 200; }
    if (bx < nbx / 4 && by < nby / 4) { *y = 16 + (n % 100) * 2; *u = *v = 128; }
    if (bx >= nbx * 3 / 4 && by < nby / 4) { *y = 80; *u = 90; *v = 240; }      /* red: top right */
}
typedef struct { uint8_t *o; size_t n; uint32_t acc; int bits; } FkBits;
static void fk_put(FkBits *b, int code, int len)
{
    b->acc = b->acc << len | (uint32_t)(code & ((1 << len) - 1)); b->bits += len;
    while (b->bits >= 8) { uint8_t c = (uint8_t)(b->acc >> (b->bits - 8)); b->o[b->n++] = c; if (c == 0xff) b->o[b->n++] = 0; b->bits -= 8; }
}
static const uint8_t fk_dc_n[16] = { 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 };
static void fk_dc(FkBits *b, int diff)
{
    static const int code[12] = { 0,2,3,4,5,6,14,30,62,126,254,510 }, len[12] = { 2,3,3,3,3,3,4,5,6,7,8,9 };
    int a = abs(diff), s = 0;
    while (a) { s++; a >>= 1; }
    fk_put(b, code[s], len[s]);
    if (s) fk_put(b, diff < 0 ? diff + (1 << s) - 1 : diff, s);
    fk_put(b, 0, 1);                                     /* end of block (this table's only code) */
}
/* a small but real baseline JPEG (4:4:4). end: with its end mark */
static size_t fk_jpeg(uint8_t *o, int w, int h, int n, int end)
{
    FkBits b = { o, 0, 0, 0 };
#define P1(x) o[b.n++] = (uint8_t)(x)
#define P2(x) do { P1((x) >> 8); P1(x); } while (0)
    P2(0xffd8);
    P2(0xffdb); P2(67); P1(0); for (int i = 0; i < 64; i++) P1(8);      /* DC step 8 = one gray level */
    P2(0xffc0); P2(17); P1(8); P2(h); P2(w); P1(3); for (int i = 1; i <= 3; i++) { P1(i); P1(0x11); P1(0); }
    P2(0xffc4); P2(31); P1(0); for (int i = 0; i < 16; i++) P1(fk_dc_n[i]); for (int i = 0; i < 12; i++) P1(i);
    P2(0xffc4); P2(20); P1(0x10); P1(1); for (int i = 1; i < 16; i++) P1(0); P1(0);
    P2(0xffda); P2(12); P1(3); for (int i = 1; i <= 3; i++) { P1(i); P1(0); } P1(0); P1(63); P1(0);
    int last[3] = { 0, 0, 0 }, nbx = (w + 7) / 8, nby = (h + 7) / 8;
    for (int by = 0; by < nby; by++) for (int bx = 0; bx < nbx; bx++) {
        int c[3];
        fk_color(bx, by, nbx, nby, n, &c[0], &c[1], &c[2]);
        for (int i = 0; i < 3; i++) { int d = c[i] - 128; fk_dc(&b, d - last[i]); last[i] = d; }
    }
    if (b.bits) fk_put(&b, 0x7f, 8 - b.bits);
    if (end) P2(0xffd9);
    return b.n;
}
static size_t fk_yuyv(uint8_t *o, int w, int h, int n)
{
    int nbx = (w + 7) / 8, nby = (h + 7) / 8;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x += 2) {
        int a, u, v;
        fk_color(x / 8, y / 8, nbx, nby, n, &a, &u, &v);
        uint8_t *p = o + ((size_t)y * w + x) * 2;
        p[0] = p[2] = (uint8_t)a; p[1] = (uint8_t)u; p[3] = (uint8_t)v;
    }
    return (size_t)w * h * 2;
}

static FakeCam *fk_cam(FkFd *f) { FakeCam *c = &fakecam[f->node]; return c->plugged && c->gen == f->gen ? c : NULL; }
static const FakeMode *fk_mode(FakeCam *c, uint32_t fmt, int w, int h)
{
    for (int i = 0; i < c->nmodes; i++) if (c->mode[i].fmt == fmt && c->mode[i].w == w && c->mode[i].h == h) return &c->mode[i];
    return NULL;
}

/* the pictures due by now land in the queued buffers; with none queued they're lost, as in life */
static void fk_advance(FkFd *f, FakeCam *c)
{
    double now = fk_now();
    if (!f->stream || c->stall) { f->next = now; return; }
    while (f->next <= now) {
        f->next += 1.0 / (c->real_fps > 0 ? c->real_fps : f->fps);
        int k = -1;
        for (int i = 0; i < f->no && k < 0; i++) if (f->b[f->order[i]].state == 1) k = f->order[i];
        int n = c->count++;
        if (k < 0) continue;
        FkBuf *b = &f->b[k];
        b->state = 2; b->flags = 0;
        int bad = c->bad_every && n % c->bad_every == c->bad_every - 1 ? 1 + (c->bad_kind ? c->bad_kind - 1 : (n / c->bad_every) % 6) : 0;
        if (c->all_short) bad = 2;
        b->used = f->fmt == V4L2_PIX_FMT_YUYV ? fk_yuyv(b->p, f->w, f->h, n) : fk_jpeg(b->p, f->w, f->h, n, !c->no_end);
        if (bad == 1) b->flags = V4L2_BUF_FLAG_ERROR;
        if (bad == 2) b->used /= 2;                                        /* half of it is missing */
        if (bad == 3) b->used = 0;
        if (bad == 4) for (size_t i = b->used / 3; i < b->used / 3 + 400 && i < b->used; i++) b->p[i] = (uint8_t)(i * 37);   /* rubbish in the middle */
        if (bad == 5 && (f->fmt != V4L2_PIX_FMT_YUYV)) { b->p[2 + 69 + 5] = 0x7f; }   /* says it's huge */
        if (bad == 6) memset(b->p, 0, b->used);
        if ((bad == 4 || bad == 5 || bad == 6) && !(f->fmt != V4L2_PIX_FMT_YUYV)) b->used -= 2;      /* (wrong values in YUYV can't be noticed) */
    }
}

static unsigned long long sys_node(int i)
{
    pthread_mutex_lock(&fkm);
    unsigned long long r = i < FK_NODES && fakecam[i].plugged ? (unsigned long long)fakecam[i].gen : 0;
    pthread_mutex_unlock(&fkm);
    return r;
}
static int sys_open(int i)
{
    pthread_mutex_lock(&fkm);
    int r = -1;
    if (i >= FK_NODES || !fakecam[i].plugged) errno = ENODEV;
    else if (fakecam[i].busy_opens > 0) { fakecam[i].busy_opens--; errno = EACCES; }
    else for (int k = 0; k < 4 && r < 0; k++) if (!fkf[k].on) { memset(&fkf[k], 0, sizeof(fkf[k])); fkf[k].on = 1; fkf[k].node = i; fkf[k].gen = fakecam[i].gen; fakecam[i].opens++; fake_opens++; r = 100 + k; }
    pthread_mutex_unlock(&fkm);
    return r;
}
static void sys_close(int fd)
{
    pthread_mutex_lock(&fkm);
    FkFd *f = &fkf[fd - 100];
    f->on = 0; fake_opens--;
    for (int i = 0; i < f->nb; i++) if (f->b[i].p) fake_leaks++;           /* closed without munmap */
    pthread_mutex_unlock(&fkm);
}
/* the picture memory ends right where a page does, so reading past it crashes the test */
static void *sys_mmap(size_t len, int fd, off_t off)
{
    FkBuf *b = &fkf[fd - 100].b[off >> 12];
    (void)len;
    size_t pg = (b->len + 4095) & ~(size_t)4095;
    uint8_t *base = mmap(NULL, pg + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mprotect(base + pg, 4096, PROT_NONE);
    b->p = base + (pg - b->len);
    return b->p;
}
static void sys_munmap(void *p, size_t len)
{
    pthread_mutex_lock(&fkm);
    for (int k = 0; k < 4; k++) for (int i = 0; i < fkf[k].nb; i++) if (fkf[k].b[i].p == p) fkf[k].b[i].p = NULL;
    size_t pg = (len + 4095) & ~(size_t)4095;
    munmap((uint8_t *)p - (pg - len), pg + 4096);
    pthread_mutex_unlock(&fkm);
}
static int sys_poll(int fd, int ms, short *ev)
{
    double until = fk_now() + ms / 1000.0;
    FkFd *f = &fkf[fd - 100];
    for (;;) {
        pthread_mutex_lock(&fkm);
        FakeCam *c = fk_cam(f);
        *ev = 0;
        if (!c) *ev = POLLERR | POLLHUP;
        else { fk_advance(f, c); for (int i = 0; i < f->nb; i++) if (f->b[i].state == 2) *ev = POLLIN; }
        pthread_mutex_unlock(&fkm);
        if (*ev) return 1;
        if (fk_now() >= until) return 0;
        usleep(2000);
    }
}
static int fk_ioctl(FkFd *f, FakeCam *c, unsigned long req, void *arg)
{
#define FAIL(e) do { errno = (e); return -1; } while (0)
    if (!c) FAIL(ENODEV);
    switch (req) {
    case VIDIOC_QUERYCAP: {
        struct v4l2_capability *q = arg;
        snprintf((char *)q->driver, 16, "%s", c->driver ? c->driver : "uvcvideo");
        snprintf((char *)q->card, 32, "%s", c->name ? c->name : "Pretend Cam");
        snprintf((char *)q->bus_info, 32, "%s", c->driver ? "platform:x" : "usb-sunxi-ehci-1");
        q->device_caps = (c->meta ? V4L2_CAP_META_CAPTURE : V4L2_CAP_VIDEO_CAPTURE) | V4L2_CAP_STREAMING;
        q->capabilities = q->device_caps | V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_DEVICE_CAPS;
        return 0; }
    case VIDIOC_ENUM_FMT: {
        struct v4l2_fmtdesc *d = arg; uint32_t seen[16]; int n = 0;
        for (int i = 0; i < c->nmodes; i++) { int k = 0; while (k < n && seen[k] != c->mode[i].fmt) k++; if (k == n) seen[n++] = c->mode[i].fmt; }
        if ((int)d->index >= n) FAIL(EINVAL);
        d->pixelformat = seen[d->index]; return 0; }
    case VIDIOC_ENUM_FRAMESIZES: {
        struct v4l2_frmsizeenum *s = arg; int k = 0;
        if (c->no_sizes) FAIL(ENOTTY);
        for (int i = 0; i < c->nmodes; i++) if (c->mode[i].fmt == s->pixel_format && k++ == (int)s->index) { s->type = V4L2_FRMSIZE_TYPE_DISCRETE; s->discrete.width = c->mode[i].w; s->discrete.height = c->mode[i].h; return 0; }
        FAIL(EINVAL); }
    case VIDIOC_ENUM_FRAMEINTERVALS: {
        struct v4l2_frmivalenum *v = arg; const FakeMode *m = fk_mode(c, v->pixel_format, v->width, v->height);
        if (!m || v->index > 1 || c->no_sizes) FAIL(EINVAL);
        v->type = V4L2_FRMIVAL_TYPE_DISCRETE; v->discrete.numerator = 1; v->discrete.denominator = v->index ? 5 : m->fps; return 0; }
    case VIDIOC_S_FMT: {
        struct v4l2_pix_format *p = &((struct v4l2_format *)arg)->fmt.pix; const FakeMode *m = fk_mode(c, p->pixelformat, p->width, p->height);
        if (!m) m = &c->mode[0];                         /* like a real driver: it changes the wish to what it has */
        p->pixelformat = m->fmt; p->width = m->w; p->height = m->h;
        p->bytesperline = m->fmt == V4L2_PIX_FMT_YUYV ? m->w * 2 : 0;
        p->sizeimage = m->fmt == V4L2_PIX_FMT_YUYV ? m->w * m->h * 2 : m->w * m->h + 4096;
        f->fmt = m->fmt; f->w = m->w; f->h = m->h; f->fps = m->fps; return 0; }
    case VIDIOC_S_PARM: return 0;
    case VIDIOC_G_PARM: FAIL(ENOTTY);
    case VIDIOC_REQBUFS: {
        struct v4l2_requestbuffers *r = arg;
        f->nb = r->count > FK_BUFS ? FK_BUFS : (int)r->count; r->count = f->nb;
        for (int i = 0; i < f->nb; i++) f->b[i].len = f->fmt == V4L2_PIX_FMT_YUYV ? f->w * f->h * 2 : f->w * f->h + 4096;
        return 0; }
    case VIDIOC_QUERYBUF: { struct v4l2_buffer *b = arg; b->length = (uint32_t)f->b[b->index].len; b->m.offset = b->index << 12; return 0; }
    case VIDIOC_QBUF: {
        struct v4l2_buffer *b = arg;
        if (f->b[b->index].state == 1) FAIL(EINVAL);
        int k = 0; for (int i = 0; i < f->no; i++) if (f->order[i] != (int)b->index) f->order[k++] = f->order[i];
        f->no = k; f->order[f->no++] = b->index; f->b[b->index].state = 1; return 0; }
    case VIDIOC_DQBUF: {
        struct v4l2_buffer *b = arg;
        fk_advance(f, c);
        for (int i = 0; i < f->no; i++) { int k = f->order[i]; if (f->b[k].state == 2) {
            f->b[k].state = 0; b->index = k; b->bytesused = (uint32_t)f->b[k].used; b->flags = f->b[k].flags;
            memmove(f->order + i, f->order + i + 1, (f->no - i - 1) * sizeof(int)); f->no--; return 0; } }
        FAIL(EAGAIN); }
    case VIDIOC_STREAMON:
        c->starts++;
        if (c->max_start_area && f->w * f->h > c->max_start_area) FAIL(ENOSPC);    /* "not enough USB bandwidth" */
        f->stream = 1; f->next = fk_now() + .05; c->now_w = f->w; c->now_h = f->h; c->now_fmt = f->fmt; return 0;
    case VIDIOC_STREAMOFF: f->stream = 0; return 0;
    }
    FAIL(ENOTTY);
}
static int sys_ioctl(int fd, unsigned long req, void *arg)
{
    pthread_mutex_lock(&fkm);
    FkFd *f = &fkf[fd - 100];
    int r = fk_ioctl(f, fk_cam(f), req, arg), e = errno;
    pthread_mutex_unlock(&fkm);
    errno = e;
    return r;
}

void fake_plug(int i, const FakeCam *how)
{
    static int gen = 1;
    pthread_mutex_lock(&fkm);
    fakecam[i] = *how;
    fakecam[i].gen = ++gen;
    fakecam[i].plugged = 1;
    pthread_mutex_unlock(&fkm);
}
void fake_unplug(int i) { pthread_mutex_lock(&fkm); fakecam[i].plugged = 0; pthread_mutex_unlock(&fkm); }
#endif
