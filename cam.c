/* RASTER - live video from a USB camera (see cam.h) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <errno.h>
#include <time.h>
#include <limits.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <linux/videodev2.h>
#include <libavcodec/avcodec.h>
#include "cam.h"
#include "video.h"
#include "log.h"

/* everything asked of the system goes through these, so the tests can plug in a pretend camera */
#ifdef CAM_FAKE
#include "test/fakecam.h"
#else
#define sys_root ""
static unsigned long long sys_node(int i)      /* which device /dev/videoN is right now (0: none) */
{
    char p[32];
    struct stat s;
    snprintf(p, sizeof(p), "/dev/video%d", i);
    if (stat(p, &s) != 0 || !S_ISCHR(s.st_mode)) return 0;
    /* a new file each time it's plugged in (not its date: that changes when the system sets its rights) */
    return ((unsigned long long)s.st_ino << 20 ^ (unsigned long long)s.st_rdev << 1) | 1;
}
static int sys_open(int i) { char p[32]; snprintf(p, sizeof(p), "/dev/video%d", i); return open(p, O_RDWR | O_NONBLOCK | O_CLOEXEC); }
static int sys_ioctl(int fd, unsigned long req, void *arg) { int r; do r = ioctl(fd, req, arg); while (r < 0 && errno == EINTR); return r; }
static void *sys_mmap(size_t len, int fd, off_t off) { return mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, off); }
static void sys_munmap(void *p, size_t len) { munmap(p, len); }
static int sys_poll(int fd, int ms, short *ev) { struct pollfd p = { fd, POLLIN, 0 }; int r = poll(&p, 1, ms); *ev = r > 0 ? p.revents : 0; return r; }
static void sys_close(int fd) { close(fd); }
#endif

#define NODES 32
#define NBUFS 4
#define MAX_MODES 96
#define LINGER 4.0           /* keep it running this long after it was last wanted: cameras dislike quick stops and starts */

#define FOURCC_TXT(f) (char)((f) & 255), (char)((f) >> 8 & 255), (char)((f) >> 16 & 255), (char)((f) >> 24 & 127)

typedef struct { uint32_t fmt; int w, h; double fps; struct v4l2_fract step; float score; } Mode;

enum { V_NONE, V_CAMERA, V_FORMAT, V_NOT, V_RETRY };

static struct {
    /* shared, under mu */
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int quit, done, want, steady, turn;
    double wanted_at;
    CamInfo info;
    uint8_t *slot[3];
    int back, ready, front, fresh;
    int n_in, n_made, n_bad, n_skip;
    double busy;
    /* the thread's own */
    pthread_t th;
    int started, W, H;
    struct { unsigned long long id; int verdict, tries; char name[40]; } node[NODES];
    int cur;                         /* /dev/videoN in use, -1: none */
    unsigned long long cur_id;
    Mode mode[MAX_MODES];
    int nmodes, at, worked, again, rounds, no_open;
    int lenient, loose, no_end;          /* take damaged pictures; take untidy JPEGs; take ones without an end mark */
    int proven, saw_bad;                 /* the mode that ran well for a while (-1: none yet); damaged pictures came */
    int tried, back_to; double before;   /* trying the small size, once, if the first choice is slow */
    double next_try;
    uint8_t *data; size_t data_n;
    AVCodecContext *dec;
    AVPacket *pkt;
    AVFrame *jpg, *raw;
    Video *scale;
    char usb[1500];
    int usb_video, no_node;
    int lines;
} C = { .mu = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER, .cur = -1 };

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* to raster-log.txt, but a camera that keeps coming and going can't fill the card */
static void clog_(const char *fmt, ...)
{
    if (C.lines >= 300) return;
    char b[700];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    nlog("camera: %s", b);
    if (++C.lines == 300) nlog("camera: (that's enough, no more about the camera this time)");
}

/* names come from the device: only plain letters go to the log and the screen */
static void plain(char *s)
{
    char *o = s;
    for (const char *i = s; *i; i++) if (*i >= 32 && *i < 127) *o++ = *i;
    while (o > s && o[-1] == ' ') o--;
    *o = 0;
}

static const char *fmt_name(uint32_t f) { return f == V4L2_PIX_FMT_YUYV ? "YUYV" : "MJPEG"; }
static int is_jpeg(uint32_t f) { return f == V4L2_PIX_FMT_MJPEG || f == V4L2_PIX_FMT_JPEG; }
static int usable(uint32_t f) { return is_jpeg(f) || f == V4L2_PIX_FMT_YUYV; }

/* ---------- what's plugged in ---------- */

static int read_line(const char *path, char *o, int n)
{
    o[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    if (!fgets(o, n, f)) o[0] = 0;
    fclose(f);
    plain(o);
    return o[0] != 0;
}

/* the USB list, for the log and the hints: a camera showing its saved files is a drive here,
 * and a camera the system has no driver for is here but has no /dev/video */
static void look_usb(void)
{
    char dir[300], now[sizeof(C.usb)] = "";
    int n = 0, video = 0, drive = 0;
    snprintf(dir, sizeof(dir), "%s/sys/bus/usb/devices", sys_root);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !strncmp(e->d_name, "usb", 3)) continue;
        char p[700], a[80], b[80], c[80];
        if (strchr(e->d_name, ':')) {           /* one function of a device */
            snprintf(p, sizeof(p), "%s/%s/bInterfaceClass", dir, e->d_name);
            if (!read_line(p, a, sizeof(a))) continue;
            int k = (int)strtol(a, NULL, 16);
            if (k == 0x0e) video = 1;
            if (k == 0x08) drive = 1;
            if (k != 0x0e && k != 0x08 && k != 0x01 && k != 0xff) continue;
            char link[200] = "";
            snprintf(p, sizeof(p), "%s/%s/driver", dir, e->d_name);
            ssize_t l = readlink(p, link, sizeof(link) - 1);
            link[l > 0 ? l : 0] = 0;
            const char *drv = strrchr(link, '/');
            if (n < (int)sizeof(now)) n += snprintf(now + n, sizeof(now) - n, " | %s %s (driver: %s)", e->d_name,
                k == 0x0e ? "video" : k == 0x08 ? "drive" : k == 0x01 ? "sound" : "special", drv ? drv + 1 : "none");
        } else {
            snprintf(p, sizeof(p), "%s/%s/idVendor", dir, e->d_name);
            if (!read_line(p, a, sizeof(a))) continue;
            snprintf(p, sizeof(p), "%s/%s/idProduct", dir, e->d_name); read_line(p, b, sizeof(b));
            snprintf(p, sizeof(p), "%s/%s/product", dir, e->d_name); read_line(p, c, sizeof(c));
            char sp[40];
            snprintf(p, sizeof(p), "%s/%s/speed", dir, e->d_name); read_line(p, sp, sizeof(sp));
            if (n < (int)sizeof(now)) n += snprintf(now + n, sizeof(now) - n, " | %s = %s:%s \"%s\" %s Mbit", e->d_name, a, b, c, sp);
        }
    }
    closedir(d);
    C.usb_video = video;
    if (strcmp(now, C.usb)) {
        memcpy(C.usb, now, sizeof(now));
        char t[sizeof(now)];                    /* in pieces: a log line has its limits */
        snprintf(t, sizeof(t), "%s", now);
        clog_("USB now:%s", now[0] ? "" : " nothing");
        char *save = NULL;
        for (char *q = strtok_r(t, "|", &save); q; q = strtok_r(NULL, "|", &save)) if (q[1]) clog_(" %s", q);
    }
    pthread_mutex_lock(&C.mu);
    C.info.drive = drive && !video;
    pthread_mutex_unlock(&C.mu);
}

static int cmp_mode(const void *a, const void *b)
{
    float x = ((const Mode *)a)->score, y = ((const Mode *)b)->score;
    return x < y ? 1 : x > y ? -1 : 0;
}

/* how well a size and speed suit RASTER: 640x480 is its own size, 320x240 is fine and light;
 * a steady 25-30 pictures a second counts for more than size */
static float score(const Mode *m)
{
    const double full = 640 * 480;
    double area = (double)m->w * m->h, s;
    if (m->w == 640 && m->h == 480) s = 1;
    else if (m->w == 320 && m->h == 240) s = .9;
    else {
        double r = area < full ? area / full : full / area;
        s = .45 + .35 * r;
        if (area > 1280 * 720) s *= .5;
    }
    double f = m->fps > 30 ? 30 : m->fps;
    return (float)(s * sqrt(f / 30) + (is_jpeg(m->fmt) ? .01 : 0));   /* MJPEG asks less of the USB cable */
}

static void add_mode(uint32_t fmt, int w, int h, double fps, struct v4l2_fract step)
{
    if (C.nmodes == MAX_MODES || w < 32 || h < 32 || (long long)w * h > VIDEO_MAX_PIXELS) return;
    for (int i = 0; i < C.nmodes; i++) if (C.mode[i].fmt == fmt && C.mode[i].w == w && C.mode[i].h == h) return;
    Mode *m = &C.mode[C.nmodes++];
    *m = (Mode){ fmt, w, h, fps, step, 0 };
    m->score = score(m);
}

/* the best speed for a size: the slowest that's still 30, or the fastest there is */
static void add_size(int fd, uint32_t fmt, int w, int h, char *txt, int n)
{
    double best = 0;
    struct v4l2_fract step = { 0, 0 };
    int len = (int)strlen(txt);
    if (len < n) len += snprintf(txt + len, n - len, " %dx%d@", w, h);
    for (int i = 0; i < 32; i++) {
        struct v4l2_frmivalenum iv;
        memset(&iv, 0, sizeof(iv));
        iv.index = i; iv.pixel_format = fmt; iv.width = w; iv.height = h;
        if (sys_ioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &iv) < 0) break;
        struct v4l2_fract t = iv.type == V4L2_FRMIVAL_TYPE_DISCRETE ? iv.discrete : iv.stepwise.min;
        if (iv.type != V4L2_FRMIVAL_TYPE_DISCRETE && t.numerator && (double)t.denominator / t.numerator > 30.5) t = (struct v4l2_fract){ 1, 30 };
        if (!t.numerator || !t.denominator) continue;
        double f = (double)t.denominator / t.numerator;
        if (len < n) len += snprintf(txt + len, n - len, "%s%.0f", i ? "/" : "", f);
        if (!best || (best < 29 ? f > best : f >= 29 && f < best)) { best = f; step = t; }
        if (iv.type != V4L2_FRMIVAL_TYPE_DISCRETE) break;
    }
    if (!best && len < n) snprintf(txt + len, n - len, "?");
    add_mode(fmt, w, h, best > 0 ? best : 25, step);
}

/* asks the camera for everything it offers, best for RASTER first. Returns how many modes can be used. */
static int ask_modes(int fd, int tell)
{
    C.nmodes = 0;
    for (int i = 0; i < 32; i++) {
        struct v4l2_fmtdesc fd_;
        memset(&fd_, 0, sizeof(fd_));
        fd_.index = i; fd_.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (sys_ioctl(fd, VIDIOC_ENUM_FMT, &fd_) < 0) break;
        uint32_t f = fd_.pixelformat;
        char txt[500] = "";
        int any = 0;
        for (int k = 0; k < 64; k++) {
            struct v4l2_frmsizeenum fs;
            memset(&fs, 0, sizeof(fs));
            fs.index = k; fs.pixel_format = f;
            if (sys_ioctl(fd, VIDIOC_ENUM_FRAMESIZES, &fs) < 0) break;
            any = 1;
            if (fs.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
                if (usable(f)) add_size(fd, f, fs.discrete.width, fs.discrete.height, txt, sizeof(txt));
                else { int l = (int)strlen(txt); snprintf(txt + l, sizeof(txt) - l, " %ux%u", fs.discrete.width, fs.discrete.height); }
            } else {                                     /* any size in a range */
                int l = (int)strlen(txt);
                snprintf(txt + l, sizeof(txt) - l, " any from %ux%u to %ux%u:", fs.stepwise.min_width, fs.stepwise.min_height, fs.stepwise.max_width, fs.stepwise.max_height);
                static const int want[2][2] = { { 640, 480 }, { 320, 240 } };
                int fits = 0;
                for (int s = 0; s < 2 && usable(f); s++)
                    if (want[s][0] >= (int)fs.stepwise.min_width && want[s][0] <= (int)fs.stepwise.max_width &&
                        want[s][1] >= (int)fs.stepwise.min_height && want[s][1] <= (int)fs.stepwise.max_height) { fits = 1; add_size(fd, f, want[s][0], want[s][1], txt, sizeof(txt)); }
                if (!fits && usable(f)) add_size(fd, f, fs.stepwise.min_width, fs.stepwise.min_height, txt, sizeof(txt));
                break;
            }
        }
        if (!any && usable(f)) {                         /* it won't say: ask for the usual ones and see */
            struct v4l2_fract no = { 0, 0 };
            add_mode(f, 640, 480, 25, no);
            add_mode(f, 320, 240, 25, no);
            snprintf(txt, sizeof(txt), " (it doesn't list its sizes)");
        }
        if (tell) clog_("  %c%c%c%c%s%s", FOURCC_TXT(f), usable(f) ? ":" : " (RASTER can't use this one):", txt);
    }
    qsort(C.mode, C.nmodes, sizeof(Mode), cmp_mode);
    return C.nmodes;
}

/* what is /dev/videoN? The Brick's own video chips have numbers here too: those are left alone. */
static int look_at(int i)
{
    char p[300], real[PATH_MAX], name[80];
    snprintf(p, sizeof(p), "%s/sys/class/video4linux/video%d/name", sys_root, i);
    if (!read_line(p, name, sizeof(name))) snprintf(name, sizeof(name), "?");
    snprintf(p, sizeof(p), "%s/sys/class/video4linux/video%d/device", sys_root, i);
    if (realpath(p, real) && !strstr(real, "/usb")) {
        clog_("/dev/video%d: \"%s\", part of the Brick, not a USB camera", i, name);
        return V_NOT;
    }
    int fd = sys_open(i);
    if (fd < 0) {
        int e = errno;
        if (C.node[i].tries == 0 || C.node[i].tries == 9) clog_("/dev/video%d: \"%s\", can't open it: %s", i, name, strerror(e));
        return ++C.node[i].tries < 10 ? V_RETRY : V_NOT;   /* it may still be waking up */
    }
    struct v4l2_capability cap;
    memset(&cap, 0, sizeof(cap));
    int v = V_NOT;
    if (sys_ioctl(fd, VIDIOC_QUERYCAP, &cap) < 0) {
        if (C.node[i].tries == 0) clog_("/dev/video%d: \"%s\", doesn't answer: %s", i, name, strerror(errno));
        v = ++C.node[i].tries < 5 ? V_RETRY : V_NOT;
    } else {
        char card[40], drv[20], bus[40];
        snprintf(card, sizeof(card), "%.32s", (const char *)cap.card); plain(card);
        snprintf(drv, sizeof(drv), "%.16s", (const char *)cap.driver); plain(drv);
        snprintf(bus, sizeof(bus), "%.32s", (const char *)cap.bus_info); plain(bus);
        uint32_t can = cap.capabilities & V4L2_CAP_DEVICE_CAPS ? cap.device_caps : cap.capabilities;
        clog_("/dev/video%d: \"%s\", driver %s, at %s, abilities %08x", i, card, drv, bus, can);
        if (strcmp(drv, "uvcvideo") && strncmp(bus, "usb", 3)) clog_("  not a USB camera");
        else if (!(can & V4L2_CAP_VIDEO_CAPTURE) || !(can & V4L2_CAP_STREAMING)) clog_("  no pictures from this one (a camera often has a second, empty device)");
        else if (!ask_modes(fd, 1)) { clog_("  nothing here that RASTER can use"); v = V_FORMAT; }
        else {
            v = V_CAMERA;
            snprintf(C.node[i].name, sizeof(C.node[i].name), "%s", card[0] ? card : "USB camera");
        }
    }
    sys_close(fd);
    return v;
}

/* goes through /dev/video0, 1, 2 ... and looks at whatever is new */
static void look_around(void)
{
    int cam = -1, format = 0;
    for (int i = 0; i < NODES; i++) {
        unsigned long long id = sys_node(i);
        if (id != C.node[i].id) {
            if (C.node[i].id && !id) clog_("/dev/video%d: gone", i);
            if (C.cur == i) C.cur = -1;
            C.node[i].id = id;
            C.node[i].verdict = id ? V_RETRY : V_NONE;
            C.node[i].tries = 0;
        }
        if (C.node[i].verdict == V_RETRY) C.node[i].verdict = look_at(i);
        if (C.node[i].verdict == V_CAMERA && cam < 0) cam = i;
        if (C.node[i].verdict == V_FORMAT) format = 1;
    }
    if (C.cur < 0 && cam >= 0) {                         /* a new camera, or the same one back again */
        C.cur = cam;
        C.cur_id = C.node[cam].id;
        C.at = C.worked = C.again = C.rounds = C.no_open = C.lenient = C.loose = C.no_end = C.tried = C.saw_bad = 0;
        C.back_to = C.proven = -1;
        C.next_try = now_s() + .3;                       /* it has only just woken up */
        pthread_mutex_lock(&C.mu);
        snprintf(C.info.name, sizeof(C.info.name), "%s", C.node[cam].name);
        C.info.mode[0] = 0;
        C.info.failed = 0;
        pthread_mutex_unlock(&C.mu);
    }
    C.no_node = C.usb_video && C.cur < 0 && !format ? C.no_node + 1 : 0;
    if (C.no_node == 5) clog_("there's a camera on USB, but the system made no video device for it (no camera driver?)");
    pthread_mutex_lock(&C.mu);
    C.info.found = C.cur >= 0;
    C.info.bad_format = format && C.cur < 0;
    C.info.no_driver = C.no_node >= 5;
    if (C.cur < 0) C.info.live = C.info.failed = 0;
    pthread_mutex_unlock(&C.mu);
}

/* ---------- making pictures ---------- */

static int open_decoder(void)
{
    if (C.dec) return 1;
    const AVCodec *k = avcodec_find_decoder(AV_CODEC_ID_MJPEG);
    if (!k || !(C.dec = avcodec_alloc_context3(k))) return 0;
    C.dec->thread_count = 1;                             /* (more threads would show each picture later) */
    C.dec->log_level_offset = 200;                       /* broken pictures are counted here, not told one by one */
    C.dec->max_pixels = VIDEO_MAX_PIXELS;                /* a broken picture can claim to be huge */
    if (!C.lenient && !C.loose) C.dec->err_recognition = AV_EF_EXPLODE | AV_EF_BITSTREAM | AV_EF_BUFFER;
    if (avcodec_open2(C.dec, k, NULL) < 0) { avcodec_free_context(&C.dec); return 0; }
    return 1;
}

/* is the end mark there (with perhaps some filling after it)? If not, part of the picture is missing. */
static int has_end(const uint8_t *d, size_t n)
{
    for (size_t i = n; i-- > 2; ) if (d[i] == 0xd9 && d[i - 1] == 0xff) return 1;
    return 0;
}

static void turn_picture(uint8_t *px, int W, int H, int bits)
{
    uint32_t *p = (uint32_t *)px;
    if (bits & CAM_MIRROR)
        for (int y = 0; y < H; y++)
            for (uint32_t *a = p + (size_t)y * W, *b = a + W - 1; a < b; a++, b--) { uint32_t t = *a; *a = *b; *b = t; }
    if (bits & CAM_FLIP)
        for (int y = 0; y < H / 2; y++) {
            uint32_t *a = p + (size_t)y * W, *b = p + (size_t)(H - 1 - y) * W;
            for (int x = 0; x < W; x++) { uint32_t t = a[x]; a[x] = b[x]; b[x] = t; }
        }
}

/* one picture from the camera (in C.data, n bytes, with room after it) into dst: 0 if it's broken.
 * *no_end: the only thing wrong is a missing end mark */
static int make_picture(size_t n, const struct v4l2_pix_format *pf, int turn, uint8_t *dst, int *no_end)
{
    AVFrame *f;
    *no_end = 0;
    if (is_jpeg(pf->pixelformat)) {
        if (n < 100 || C.data[0] != 0xff || C.data[1] != 0xd8) return 0;
        int end = has_end(C.data, n);
        if (!open_decoder()) return 0;
        C.pkt->data = C.data; C.pkt->size = (int)n;
        C.pkt->flags = AV_PKT_FLAG_KEY;
        av_frame_unref(C.jpg);
        int r = avcodec_send_packet(C.dec, C.pkt);
        if (r >= 0) r = avcodec_receive_frame(C.dec, C.jpg);
        C.pkt->data = NULL; C.pkt->size = 0;
        if (r < 0) { avcodec_flush_buffers(C.dec); return 0; }
        f = C.jpg;
        if (!C.lenient && !C.loose) {
            if (f->decode_error_flags || (f->flags & AV_FRAME_FLAG_CORRUPT)) return 0;
            if (f->width != (int)pf->width || f->height != (int)pf->height) return 0;
        }
        if (!end) { *no_end = 1; if (!C.no_end && !C.lenient && !C.loose) return 0; }
    } else {
        int w = (int)pf->width & ~1, line = pf->bytesperline >= pf->width * 2 ? (int)pf->bytesperline : (int)pf->width * 2;
        size_t need = (size_t)line * pf->height;
        if (n < need && (!C.lenient || n < need / 2)) return 0;
        if (n < need) for (size_t i = n & ~(size_t)1; i + 1 < need; i += 2) { C.data[i] = 16; C.data[i + 1] = 128; }
        f = C.raw;
        f->format = AV_PIX_FMT_YUYV422;
        f->width = w; f->height = (int)pf->height;
        f->data[0] = C.data; f->linesize[0] = line;
        f->colorspace = AVCOL_SPC_SMPTE170M;
        f->color_range = pf->quantization == V4L2_QUANTIZATION_FULL_RANGE ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
    }
    if (!video_scale(C.scale, f, dst)) return 0;
    turn_picture(dst, C.W, C.H, turn);
    return 1;
}

/* ---------- running the camera ---------- */

enum { END_QUIT, END_IDLE, END_GONE, END_STALL, END_START, END_OTHER };

static int unplugged(int e) { return e == ENODEV || e == ENXIO || sys_node(C.cur) != C.cur_id; }

static int queue(int fd, int i)
{
    struct v4l2_buffer b;
    memset(&b, 0, sizeof(b));
    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE; b.memory = V4L2_MEMORY_MMAP; b.index = i;
    return sys_ioctl(fd, VIDIOC_QBUF, &b);
}

/* runs it in one mode until something ends it */
static int run_mode(int fd, const Mode *m)
{
    struct { uint8_t *p; size_t n; } buf[NBUFS * 4];
    int nbuf = 0, end = END_START, e = 0;
    const char *what = "";
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    struct v4l2_format f;
    memset(&f, 0, sizeof(f));
    f.type = type;
    f.fmt.pix.width = m->w; f.fmt.pix.height = m->h; f.fmt.pix.pixelformat = m->fmt; f.fmt.pix.field = V4L2_FIELD_ANY;
    what = "setting the size";
    if (sys_ioctl(fd, VIDIOC_S_FMT, &f) < 0) { e = errno; goto out; }
    struct v4l2_pix_format pf = f.fmt.pix;              /* what it really gives: it may have changed the wish */
    if (!usable(pf.pixelformat) || !pf.width || !pf.height || (long long)pf.width * pf.height > VIDEO_MAX_PIXELS) { what = "it changed the format"; goto out; }

    double fps = 0;
    struct v4l2_streamparm sp;
    memset(&sp, 0, sizeof(sp));
    sp.type = type;
    if (m->step.numerator) {
        sp.parm.capture.timeperframe = m->step;
        sys_ioctl(fd, VIDIOC_S_PARM, &sp);               /* (not all cameras let you choose) */
    } else if (sys_ioctl(fd, VIDIOC_G_PARM, &sp) < 0) memset(&sp, 0, sizeof(sp));
    if (sp.parm.capture.timeperframe.numerator) fps = (double)sp.parm.capture.timeperframe.denominator / sp.parm.capture.timeperframe.numerator;

    struct v4l2_requestbuffers rb;
    memset(&rb, 0, sizeof(rb));
    rb.count = NBUFS; rb.type = type; rb.memory = V4L2_MEMORY_MMAP;
    what = "asking for memory";
    if (sys_ioctl(fd, VIDIOC_REQBUFS, &rb) < 0) { e = errno; goto out; }
    if (rb.count < 2) { e = ENOMEM; goto out; }
    int want = rb.count > NBUFS * 4 ? NBUFS * 4 : (int)rb.count;
    size_t most = 0;
    for (int i = 0; i < want; i++) {
        struct v4l2_buffer b;
        memset(&b, 0, sizeof(b));
        b.type = type; b.memory = V4L2_MEMORY_MMAP; b.index = i;
        if (sys_ioctl(fd, VIDIOC_QUERYBUF, &b) < 0) { e = errno; goto out; }
        void *p = sys_mmap(b.length, fd, b.m.offset);
        if (p == MAP_FAILED) { e = errno; goto out; }
        buf[i].p = p; buf[i].n = b.length;
        nbuf = i + 1;
        if (b.length > most) most = b.length;
        if (queue(fd, i) < 0) { e = errno; goto out; }
    }
    size_t raw = (size_t)(pf.bytesperline >= pf.width * 2 ? pf.bytesperline : pf.width * 2) * pf.height;
    size_t room = (most > raw ? most : raw) + AV_INPUT_BUFFER_PADDING_SIZE + 64;
    if (room > C.data_n) {
        uint8_t *p = av_realloc(C.data, room);
        if (!p) { e = ENOMEM; goto out; }
        C.data = p; C.data_n = room;
    }
    what = "starting";
    if (sys_ioctl(fd, VIDIOC_STREAMON, &type) < 0) { e = errno; goto out; }

    char txt[64];
    if (fps > 0) snprintf(txt, sizeof(txt), "%u x %u, %.0f fps, %s", pf.width, pf.height, fps, fmt_name(pf.pixelformat));
    else snprintf(txt, sizeof(txt), "%u x %u, %s", pf.width, pf.height, fmt_name(pf.pixelformat));
    clog_("using %s%s", txt, (int)pf.width != m->w || (int)pf.height != m->h ? " (it chose this size itself)" : "");
    pthread_mutex_lock(&C.mu);
    C.fresh = 0;                                         /* nothing from before */
    pthread_mutex_unlock(&C.mu);

    double t0 = now_s(), good_at = t0, first = 0, spent = 0, look = t0;
    int made = 0, bad_run = 0, end_run = 0, trouble = 0, judged = 0, arrived = 0;
    for (;;) {
        double now = now_s();
        pthread_mutex_lock(&C.mu);
        int quit = C.quit, idle = !C.want && now - C.wanted_at > LINGER, turn = C.turn, steady = C.steady;
        pthread_mutex_unlock(&C.mu);
        if (quit) { end = END_QUIT; break; }
        if (idle) { end = END_IDLE; break; }
        if (now - good_at > (made ? 3 : 5)) { end = END_STALL; break; }
        if (now - look > 1) { look = now; if (sys_node(C.cur) != C.cur_id) { end = END_GONE; break; } }

        short ev = 0;
        int r = sys_poll(fd, 100, &ev);
        if (r < 0 && errno != EINTR) { e = errno; end = unplugged(e) ? END_GONE : END_STALL; break; }
        if (r <= 0) continue;

        /* take everything that's waiting, keep only the newest */
        int newest = -1, broken = 0;
        size_t used = 0;
        e = 0;
        for (int k = 0; k < nbuf * 2; k++) {
            struct v4l2_buffer b;
            memset(&b, 0, sizeof(b));
            b.type = type; b.memory = V4L2_MEMORY_MMAP;
            if (sys_ioctl(fd, VIDIOC_DQBUF, &b) < 0) { if (errno != EAGAIN) e = errno; break; }
            if ((int)b.index >= nbuf) continue;
            arrived++;
            int ok = !(b.flags & V4L2_BUF_FLAG_ERROR) && b.bytesused > 0 && b.bytesused <= buf[b.index].n;
            pthread_mutex_lock(&C.mu);
            C.n_in++;
            if (!ok) C.n_bad++; else if (newest >= 0) C.n_skip++;
            pthread_mutex_unlock(&C.mu);
            if (!ok) { broken++; queue(fd, b.index); continue; }
            if (newest >= 0) queue(fd, newest);
            newest = (int)b.index; used = b.bytesused;
        }
        if (e && unplugged(e)) { end = END_GONE; break; }
        if (newest < 0) {
            bad_run += broken;
            if (broken) C.saw_bad = 1;
            if (e || (ev & (POLLERR | POLLHUP | POLLNVAL))) {    /* not a picture, an error: give it a moment */
                if (++trouble > 20) { end = END_STALL; break; }
                usleep(50000);
            }
            continue;
        }
        trouble = 0;
        double c0 = now_s();
        memcpy(C.data, buf[newest].p, used);
        memset(C.data + used, 0, AV_INPUT_BUFFER_PADDING_SIZE);
        queue(fd, newest);                               /* the camera can have it back at once */
        int no_end = 0;
        int ok = make_picture(used, &pf, turn, C.slot[C.back], &no_end);
        double c1 = now_s();
        pthread_mutex_lock(&C.mu);
        C.busy += c1 - c0;
        if (ok) {
            int s = C.ready; C.ready = C.back; C.back = s;
            C.fresh = 1;
            C.n_made++;
            C.info.live = 1;
            C.info.failed = 0;
            if (!made) snprintf(C.info.mode, sizeof(C.info.mode), "%s", txt);
        } else C.n_bad++;
        pthread_mutex_unlock(&C.mu);
        if (!ok) {
            bad_run++;
            C.saw_bad = 1;
            end_run = no_end ? end_run + 1 : 0;
            if (end_run == 8 && !C.no_end) { C.no_end = 1; clog_("its pictures come without an end mark: fine, using them"); }
            /* JPEGs that all break a small rule can still look fine */
            if (!made && C.proven < 0 && bad_run == 20 && is_jpeg(pf.pixelformat) && !C.loose) { C.loose = 1; avcodec_free_context(&C.dec); clog_("every picture breaks a rule: taking them as they are"); }
            continue;
        }
        good_at = c1;
        bad_run = end_run = 0;
        spent += c1 - c0;
        if (!made++) {
            first = c1;
            arrived = 0;
            spent = 0;
            C.worked = 1;
            C.rounds = 0;
            clog_("first picture after %.1f s", c1 - t0);
        }
        /* slow? Then see, once, if the small size runs better; if it doesn't, go back */
        if (!judged && c1 - first > 5) {
            double got = arrived / (c1 - first), ms = spent * 1000 / (made > 1 ? made - 1 : 1);
            judged = 1;
            if (C.back_to < 0) C.proven = C.at;          /* from now on it's this one, whatever happens */
            C.again = 0;                                 /* it runs well: a hiccup later isn't held against it */
            clog_("it gives %.1f pictures a second, %.1f ms of work each", got, ms);
            if (ms > 0 && got > 1000 / ms) got = 1000 / ms;
            if (C.back_to >= 0) {                        /* this is the small one: was it worth it? */
                int b = C.back_to;
                C.back_to = -1;
                if (got >= C.before * 1.25 || steady) C.proven = C.at;
                else { clog_("no better: back to the first choice"); C.at = b; C.worked = 0; end = END_OTHER; break; }
            } else if (!C.tried && got < 18 && !steady) {
                for (int i = 0; i < C.nmodes; i++) {
                    const Mode *o = &C.mode[i];
                    if (i == C.at || o->w * o->h > 320 * 240 || o->w * o->h < 160 * 120 || o->w * o->h >= m->w * m->h || o->fps < got * 1.4) continue;
                    clog_("slow: trying %dx%d %s", o->w, o->h, fmt_name(o->fmt));
                    C.tried = 1; C.before = got; C.back_to = C.at; C.at = i; C.worked = 0;
                    end = END_OTHER;
                    break;
                }
                if (end == END_OTHER) break;
            }
        }
    }
    if (end == END_STALL) clog_("no good pictures any more (%d made, the last %d were broken)%s%s", made, bad_run, e ? ": " : "", e ? strerror(e) : "");
    sys_ioctl(fd, VIDIOC_STREAMOFF, &type);
out:
    if (end == END_START) {
        if (unplugged(e)) end = END_GONE;
        else clog_("%dx%d %s doesn't work: %s%s%s", m->w, m->h, fmt_name(m->fmt), what, e ? ": " : "", e ? strerror(e) : "");
    }
    for (int i = 0; i < nbuf; i++) sys_munmap(buf[i].p, buf[i].n);
    pthread_mutex_lock(&C.mu);
    C.info.live = 0;
    C.fresh = 0;                                         /* opened again later, it mustn't begin with an old picture */
    pthread_mutex_unlock(&C.mu);
    return end;
}

static void run_camera(void)
{
    int fd = sys_open(C.cur);
    if (fd < 0) {
        int e = errno;
        if (!C.no_open++) clog_("can't open /dev/video%d: %s", C.cur, strerror(e));
        C.next_try = now_s() + 1;
        if (C.no_open == 5) { pthread_mutex_lock(&C.mu); C.info.failed = 1; pthread_mutex_unlock(&C.mu); }
        return;
    }
    if (!ask_modes(fd, 0)) { sys_close(fd); C.next_try = now_s() + 1; return; }
    if (C.at >= C.nmodes) C.at = 0;
    Mode m = C.mode[C.at];
    C.no_open = 0;
    int end = run_mode(fd, &m);
    sys_close(fd);                                       /* a fresh start for whatever comes next */
    avcodec_free_context(&C.dec);
    if (end == END_GONE) { clog_("unplugged"); C.node[C.cur].verdict = V_RETRY; C.node[C.cur].tries = 0; C.cur = -1; return; }
    if (end == END_IDLE) { clog_("stopped: not in use"); return; }
    if (end == END_QUIT || end == END_OTHER) return;
    /* it has run well before: the camera has only gone quiet, so wait for it, at the same size and as strict as before */
    if (C.proven >= 0 && C.at == C.proven) {
        C.again++;
        C.next_try = now_s() + (C.again < 3 ? .3 : 1.5);
        if (C.again == 3) clog_("it has gone quiet; it keeps trying the same way");
        if (C.again >= 3) { pthread_mutex_lock(&C.mu); C.info.failed = 1; pthread_mutex_unlock(&C.mu); }
        return;
    }
    /* it didn't start, or it stopped: the same again if it has worked, else the next best */
    if (end == END_STALL && C.worked && C.again++ < 2) { C.next_try = now_s() + .3; return; }
    C.again = C.worked = 0;
    if (C.back_to >= 0) { C.at = C.back_to; C.back_to = -1; C.next_try = now_s() + .3; return; }
    C.at++;
    C.next_try = now_s() + .3;
    if (C.at >= C.nmodes || C.at >= 8) {
        C.at = 0;
        C.next_try = now_s() + 3;
        /* (a camera that sends nothing at all is only slow to wake up: no reason to take damaged ones) */
        if (C.saw_bad && !C.lenient) { C.lenient = 1; clog_("nothing gave a whole picture: trying again, taking damaged ones too"); }
        if (++C.rounds == 2) clog_("still no picture; it keeps trying");
        pthread_mutex_lock(&C.mu);
        C.info.failed = 1;
        pthread_mutex_unlock(&C.mu);
    }
}

static void *run(void *arg)
{
    (void)arg;
    /* which way round the USB port works (only looking) */
    static const char *role[] = { "/sys/devices/platform/soc/usbc0/otg_role", "/sys/devices/platform/soc@3000000/10.usbc0/otg_role",
                                  "/sys/class/typec/port0/data_role", NULL };
    for (int i = 0; role[i]; i++) { char p[200], t[80]; snprintf(p, sizeof(p), "%s%s", sys_root, role[i]); if (read_line(p, t, sizeof(t))) clog_("USB port: %s (%s)", t, role[i]); }
    for (;;) {
        look_usb();
        look_around();
        pthread_mutex_lock(&C.mu);
        double now = now_s();
        if (!C.quit && !(C.cur >= 0 && C.want && now >= C.next_try)) {
            struct timespec ts;                          /* look again in a moment, or sooner if it's wanted */
            clock_gettime(CLOCK_REALTIME, &ts);
            long ns = ts.tv_nsec + (C.cur >= 0 && C.want ? 200000000L : 700000000L);
            ts.tv_sec += ns / 1000000000L; ts.tv_nsec = ns % 1000000000L;
            pthread_cond_timedwait(&C.cv, &C.mu, &ts);
        }
        int quit = C.quit, go = C.cur >= 0 && C.want && now_s() >= C.next_try;
        pthread_mutex_unlock(&C.mu);
        if (quit) break;
        if (go && sys_node(C.cur) == C.cur_id) run_camera();
    }
    pthread_mutex_lock(&C.mu);
    C.done = 1;
    pthread_cond_broadcast(&C.cv);
    pthread_mutex_unlock(&C.mu);
    return NULL;
}

/* ---------- for RASTER ---------- */

int cam_start(int w, int h)
{
    if (C.started) return 1;
    C.W = w; C.H = h;
    for (int i = 0; i < 3; i++) if (!(C.slot[i] = calloc((size_t)w * h, 4))) goto fail;
    C.back = 0; C.ready = 1; C.front = 2; C.fresh = 0;
    C.quit = C.done = C.want = 0;
    C.pkt = av_packet_alloc(); C.jpg = av_frame_alloc(); C.raw = av_frame_alloc();
    C.scale = video_scaler(w, h);
    if (!C.pkt || !C.jpg || !C.raw || !C.scale) goto fail;
    if (pthread_create(&C.th, NULL, run, NULL)) goto fail;
    C.started = 1;
    return 1;
fail:
    nlog("camera: not enough memory, no camera this time");
    return 0;
}

void cam_want(int on, int steady)
{
    if (!C.started) return;
    pthread_mutex_lock(&C.mu);
    if (on) C.wanted_at = now_s();
    if (on && !C.want) pthread_cond_broadcast(&C.cv);
    C.want = on;
    C.steady = steady;
    pthread_mutex_unlock(&C.mu);
}

void cam_turn(int bits) { pthread_mutex_lock(&C.mu); C.turn = bits; pthread_mutex_unlock(&C.mu); }

void cam_info(CamInfo *o) { pthread_mutex_lock(&C.mu); *o = C.info; pthread_mutex_unlock(&C.mu); }

int cam_frame(const uint8_t **rgba)
{
    if (!C.started) return 0;
    pthread_mutex_lock(&C.mu);
    int got = C.fresh;
    if (got) { int s = C.front; C.front = C.ready; C.ready = s; C.fresh = 0; *rgba = C.slot[C.front]; }
    pthread_mutex_unlock(&C.mu);
    return got;
}

void cam_stats(char *b, int n)
{
    pthread_mutex_lock(&C.mu);
    snprintf(b, n, "camera %s: %d pictures in, %d shown, %.1f ms each, %d broken, %d skipped", C.info.live ? "live" : "not live",
             C.n_in, C.n_made, C.n_made ? C.busy * 1000 / C.n_made : 0, C.n_bad, C.n_skip);
    C.n_in = C.n_made = C.n_bad = C.n_skip = 0;
    C.busy = 0;
    pthread_mutex_unlock(&C.mu);
}

void cam_stop(void)
{
    if (!C.started) return;
    pthread_mutex_lock(&C.mu);
    C.quit = 1;
    pthread_cond_broadcast(&C.cv);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 3;
    while (!C.done) if (pthread_cond_timedwait(&C.cv, &C.mu, &ts)) break;
    int done = C.done;
    pthread_mutex_unlock(&C.mu);
    if (!done) { nlog("camera: it doesn't answer, leaving without it"); return; }   /* a stuck USB device mustn't keep RASTER open */
    pthread_join(C.th, NULL);
    C.started = 0;
    avcodec_free_context(&C.dec);
    av_packet_free(&C.pkt);
    av_frame_free(&C.jpg);
    av_frame_free(&C.raw);                               /* (its picture is C.data, not its own) */
    video_close(C.scale);
    C.scale = NULL;
    av_freep(&C.data);
    C.data_n = 0;
    for (int i = 0; i < 3; i++) { free(C.slot[i]); C.slot[i] = NULL; }
}
