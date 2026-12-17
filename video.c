/* RASTER - clip playback (see video.h) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <pthread.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/display.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
#include "video.h"

#define NSLOT 4
#define STEP (1.0 / 30)          /* RASTER shows 30 pictures a second: more than that is dropped early */
enum { FREE, QUEUED, SHOWN };

/* reverse: a stretch of the clip is decoded forwards into small frames, then shown from its
 * end, while the stretch before it is being decoded */
#define REV_N 90
typedef struct { AVFrame *f[REV_N]; double src[REV_N], off; int n; } Chunk;

struct Video {
    AVFormatContext *fmt;
    AVCodecContext *dec;
    AVStream *st;
    int si;
    struct SwsContext *sws;
    int sws_fmt, sws_w, sws_h;
    int W, H, rot;                    /* rot: clockwise degrees needed to show it upright */
    uint8_t *slot[NSLOT], *tmp;
    double pts[NSLOT];
    unsigned long long seq[NSLOT], next_seq;
    int state[NSLOT], shown;
    pthread_t th;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int quit, failed, started;
    double frame_dur, base, loop_off, last_t, first_loop_len;
    int64_t first_pts;
    int frames_this_loop;
    double due;                       /* when the next picture is wanted (thins 50/60/240 fps clips) */
    double want, last_conv;           /* the clip time on screen now, and when a picture was last made */
    double step;                      /* the time between pictures worth making */
    int mode, turn, dirn;             /* what's asked for; a change is waiting; which way it goes now */
    double src[NSLOT], skip_to;
    Chunk ch[2], *cur, *next;
    struct SwsContext *small_sws;
    int small_fmt, small_w, small_h;
    int live;                         /* not recording: pictures may be skipped to keep up */
    /* speed */
    double busy;
    int decoded, late, waits;
    char desc[200];
};

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int get_rotation(AVStream *st)
{
    const AVPacketSideData *sd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                         st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
    if (!sd || sd->size < 9 * 4) return 0;
    double th = -av_display_rotation_get((const int32_t *)sd->data);
    if (isnan(th)) return 0;
    int r = (int)lround(th / 90.0) * 90;
    r %= 360;
    if (r < 0) r += 360;
    return r;
}

/* the part of the source with the right shape, from the middle: its size, and where each plane starts */
static int crop(Video *v, AVFrame *f, int *cw_, int *ch_, const uint8_t *src[4])
{
    const AVPixFmtDescriptor *desc = av_pix_fmt_desc_get(f->format);
    if (!desc) return 0;
    int sideways = v->rot == 90 || v->rot == 270;
    int ow = sideways ? v->H : v->W, oh = sideways ? v->W : v->H;   /* size before rotating */
    int cw = f->width, ch = f->height, cx = 0, cy = 0;
    if (!(desc->flags & AV_PIX_FMT_FLAG_PAL)) {
        if ((long long)f->width * oh > (long long)f->height * ow) cw = (int)((long long)f->height * ow / oh);
        else ch = (int)((long long)f->width * oh / ow);
        cw &= ~3; ch &= ~3;
        if (cw < 4) cw = f->width;
        if (ch < 4) ch = f->height;
        cx = ((f->width - cw) / 2) & ~3;
        cy = ((f->height - ch) / 2) & ~3;
    }
    int step[4] = { 0 };
    av_image_fill_max_pixsteps(step, NULL, desc);
    for (int p = 0; p < 4 && f->data[p]; p++) {
        int chroma = 0;
        if (!(desc->flags & AV_PIX_FMT_FLAG_RGB))
            for (int c = 1; c <= 2 && c < desc->nb_components; c++) if (desc->comp[c].plane == p) chroma = 1;
        int sx = chroma ? desc->log2_chroma_w : 0, sy = chroma ? desc->log2_chroma_h : 0;
        src[p] = (desc->flags & AV_PIX_FMT_FLAG_PAL) && p == 1 ? f->data[p] :
                 f->data[p] + (size_t)(cy >> sy) * f->linesize[p] + (size_t)(cx >> sx) * step[p];
    }
    *cw_ = cw; *ch_ = ch;
    return 1;
}

static int is_full(AVFrame *f)
{
    return f->color_range == AVCOL_RANGE_JPEG ||
           f->format == AV_PIX_FMT_YUVJ420P || f->format == AV_PIX_FMT_YUVJ422P || f->format == AV_PIX_FMT_YUVJ444P;
}
static int is_709(AVFrame *f) { return f->colorspace == AVCOL_SPC_BT709 || (f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height >= 720); }

/* a small copy (YUV, before rotating) to keep for playing backwards: a third of the memory of RGBA */
static AVFrame *shrink(Video *v, AVFrame *f)
{
    int cw, ch, sideways = v->rot == 90 || v->rot == 270;
    const uint8_t *src[4] = { 0 };
    if (!crop(v, f, &cw, &ch, src)) return NULL;
    AVFrame *o = av_frame_alloc();
    if (!o) return NULL;
    o->format = AV_PIX_FMT_YUV420P;
    o->width = sideways ? v->H : v->W; o->height = sideways ? v->W : v->H;
    if (av_frame_get_buffer(o, 0) < 0) { av_frame_free(&o); return NULL; }
    int cs = is_709(f) ? SWS_CS_ITU709 : SWS_CS_DEFAULT;
    if (!v->small_sws || v->small_fmt != f->format || v->small_w != cw || v->small_h != ch) {
        sws_freeContext(v->small_sws);
        v->small_sws = sws_getContext(cw, ch, f->format, o->width, o->height, AV_PIX_FMT_YUV420P, SWS_BILINEAR, NULL, NULL, NULL);
        if (!v->small_sws) { av_frame_free(&o); return NULL; }
        v->small_fmt = f->format; v->small_w = cw; v->small_h = ch;
        sws_setColorspaceDetails(v->small_sws, sws_getCoefficients(cs), is_full(f), sws_getCoefficients(cs), 0, 0, 1 << 16, 1 << 16);
    }
    sws_scale(v->small_sws, src, f->linesize, 0, ch, o->data, o->linesize);
    o->colorspace = cs == SWS_CS_ITU709 ? AVCOL_SPC_BT709 : AVCOL_SPC_SMPTE170M;
    o->color_range = AVCOL_RANGE_MPEG;
    return o;
}

/* scale + crop to fill W x H (as it will be shown, after rotating), into dst */
static int convert(Video *v, AVFrame *f, uint8_t *dst)
{
    int sideways = v->rot == 90 || v->rot == 270, cw, ch;
    int ow = sideways ? v->H : v->W, oh = sideways ? v->W : v->H;
    const uint8_t *src[4] = { 0 };
    if (!crop(v, f, &cw, &ch, src)) return 0;
    if (!v->sws || v->sws_fmt != f->format || v->sws_w != cw || v->sws_h != ch) {
        sws_freeContext(v->sws);
        v->sws = sws_getContext(cw, ch, f->format, ow, oh, AV_PIX_FMT_RGBA, SWS_BILINEAR, NULL, NULL, NULL);
        if (!v->sws) return 0;
        v->sws_fmt = f->format; v->sws_w = cw; v->sws_h = ch;
        int cs = is_709(f) ? SWS_CS_ITU709 : SWS_CS_DEFAULT;
        sws_setColorspaceDetails(v->sws, sws_getCoefficients(cs), is_full(f), sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    }
    uint8_t *out = v->rot ? v->tmp : dst;
    int ols = ow * 4;
    sws_scale(v->sws, src, f->linesize, 0, ch, &out, &ols);

    if (v->rot) {
        const uint32_t *s = (const uint32_t *)v->tmp;
        uint32_t *d = (uint32_t *)dst;
        int W = v->W, H = v->H;
        if (v->rot == 180) {
            for (int i = 0; i < W * H; i++) d[i] = s[W * H - 1 - i];
        } else if (v->rot == 90) {   /* source is ow(=H) wide, oh(=W) tall */
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) d[y * W + x] = s[(oh - 1 - x) * ow + y];
        } else {
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) d[y * W + x] = s[x * ow + (ow - 1 - y)];
        }
    }
    return 1;
}

/* for the camera: the same cropping and scaling, for pictures that don't come from a file */
Video *video_scaler(int w, int h)
{
    Video *v = calloc(1, sizeof(Video));
    if (v) { v->W = w; v->H = h; }
    return v;
}
int video_scale(Video *v, struct AVFrame *f, uint8_t *rgba) { return convert(v, f, rgba); }

static void emit(Video *v, AVFrame *f, double t_start)
{
    int64_t pts = f->best_effort_timestamp;
    double t;
    if (pts == AV_NOPTS_VALUE) t = v->last_t + v->frame_dur;
    else {
        if (v->first_pts == AV_NOPTS_VALUE) v->first_pts = pts;
        t = (pts - v->first_pts) * av_q2d(v->st->time_base) + v->loop_off;
    }
    if (v->frames_this_loop > 0 && t < v->last_t - 0.5) t = v->last_t + v->frame_dur;   /* timestamps that jump back */
    v->last_t = t;
    v->frames_this_loop++;
    if (t - v->loop_off < v->skip_to - .002) return;         /* on the way to where it should start */
    double step = v->step;
    if (t + .004 < v->due) return;
    v->due = t - v->due > step ? t + step : v->due + step;

    pthread_mutex_lock(&v->mu);
    if (v->live && v->want - t > .1 && now_s() - v->last_conv < .15) {   /* late: don't spend time on it */
        v->busy += now_s() - t_start;
        pthread_mutex_unlock(&v->mu);
        return;
    }
    v->busy += now_s() - t_start;
    int s = -1;
    while (!v->quit && !v->turn) {
        for (int i = 0; i < NSLOT && s < 0; i++) if (v->state[i] == FREE) s = i;
        if (s >= 0) break;
        pthread_cond_wait(&v->cv, &v->mu);
    }
    pthread_mutex_unlock(&v->mu);
    if (v->quit || s < 0) return;
    double c0 = now_s();
    if (!convert(v, f, v->slot[s])) return;
    pthread_mutex_lock(&v->mu);
    v->last_conv = now_s();
    v->busy += v->last_conv - c0;
    v->decoded++;
    v->pts[s] = t;
    v->src[s] = t - v->loop_off;
    v->seq[s] = v->next_seq++;
    v->state[s] = QUEUED;
    pthread_cond_broadcast(&v->cv);
    pthread_mutex_unlock(&v->mu);
}

static double length(Video *v) { return v->first_loop_len > 0 ? v->first_loop_len : v->fmt->duration > 0 ? v->fmt->duration / (double)AV_TIME_BASE : 0; }

static void seek_to(Video *v, double src)
{
    int64_t st0 = v->first_pts != AV_NOPTS_VALUE ? v->first_pts : v->st->start_time != AV_NOPTS_VALUE ? v->st->start_time : 0;
    if (v->first_pts == AV_NOPTS_VALUE) v->first_pts = st0;
    if (src < 0) src = 0;
    if (av_seek_frame(v->fmt, v->si, st0 + (int64_t)(src / av_q2d(v->st->time_base)), AVSEEK_FLAG_BACKWARD) < 0)
        av_seek_frame(v->fmt, v->si, 0, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(v->dec);
}

static void chunk_clear(Chunk *c) { while (c->n > 0) av_frame_free(&c->f[--c->n]); }

/* hands pictures from the current stretch to the screen, last one first */
static void feed(Video *v, int wait)
{
    Chunk *c = v->cur;
    while (c->n > 0) {
        double t = c->off - c->src[c->n - 1];
        int s = -1;
        pthread_mutex_lock(&v->mu);
        while (!v->quit && !v->turn) {
            for (int i = 0; i < NSLOT && s < 0; i++) if (v->state[i] == FREE) s = i;
            if (s >= 0 || !wait) break;
            pthread_cond_wait(&v->cv, &v->mu);
        }
        int late = v->live && v->want - t > .1 && now_s() - v->last_conv < .15;
        pthread_mutex_unlock(&v->mu);
        if (s < 0) return;
        double c0 = now_s();
        int ok = !late && convert(v, c->f[c->n - 1], v->slot[s]);
        pthread_mutex_lock(&v->mu);
        if (ok) {
            v->last_conv = now_s();
            v->busy += v->last_conv - c0;
            v->pts[s] = t;
            v->src[s] = c->src[c->n - 1];
            v->seq[s] = v->next_seq++;
            v->state[s] = QUEUED;
            pthread_cond_broadcast(&v->cv);
        }
        pthread_mutex_unlock(&v->mu);
        av_frame_free(&c->f[--c->n]);
    }
}

/* decodes from a to b (seconds in the file) into c, feeding the screen in between */
static void fill(Video *v, Chunk *c, double a, double b)
{
    AVPacket *pkt = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    double tb = av_q2d(v->st->time_base), due = -1e9, step = v->step;
    int done = !pkt || !f, end = 0;
    seek_to(v, a);
    while (!done && !v->quit && !v->turn) {
        if (!end) {
            if (av_read_frame(v->fmt, pkt) < 0) { end = 1; avcodec_send_packet(v->dec, NULL); }
            else {
                if (pkt->stream_index == v->si) {
                    int64_t p = pkt->pts != AV_NOPTS_VALUE ? pkt->pts : pkt->dts;
                    v->dec->skip_frame = p != AV_NOPTS_VALUE && (p - v->first_pts) * tb < a - .3 ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
                    avcodec_send_packet(v->dec, pkt);
                }
                av_packet_unref(pkt);
            }
        }
        double t0 = now_s();
        int got = 0;
        while (avcodec_receive_frame(v->dec, f) >= 0) {
            got = 1;
            double src = f->best_effort_timestamp == AV_NOPTS_VALUE ? -1 : (f->best_effort_timestamp - v->first_pts) * tb;
            if (src >= b - .001) done = 1;
            else if (src >= a - .001 && src + .004 >= due && c->n < REV_N) {
                due = src - due > step ? src + step : due + step;
                AVFrame *o = shrink(v, f);
                if (o) { c->f[c->n] = o; c->src[c->n++] = src; }
                pthread_mutex_lock(&v->mu);
                v->decoded++;
                pthread_mutex_unlock(&v->mu);
            }
            av_frame_unref(f);
            feed(v, 0);
            if (done) break;
        }
        pthread_mutex_lock(&v->mu);
        v->busy += now_s() - t0;
        pthread_mutex_unlock(&v->mu);
        feed(v, 0);
        if (end && !got) done = 1;
    }
    av_packet_free(&pkt);
    av_frame_free(&f);
}

/* starts going forwards from a place in the file, at clip time t */
static void go_forward(Video *v, double src, double t)
{
    seek_to(v, src);
    v->dirn = 1;
    v->skip_to = src > .01 ? src : -1;
    v->loop_off = t - src;
    v->last_t = t - v->frame_dur;
    v->frames_this_loop = 0;
    v->due = -1e9;
    sws_freeContext(v->sws);
    v->sws = NULL;
}

/* plays backwards until told otherwise (or, bouncing, until the start) */
static void play_reverse(Video *v, double from, double off)
{
    double b = from;
    int want = 12, got_any = 0, empty = 0;
    sws_freeContext(v->sws);
    v->sws = NULL;
    chunk_clear(v->cur); chunk_clear(v->next);
    while (!v->quit && !v->turn) {
        double a = b - want * v->step;          /* short at first, so it answers quickly */
        if (a < .02) a = 0;
        want = want * 2 > REV_N - 2 ? REV_N - 2 : want * 2;
        v->next->off = off;
        fill(v, v->next, a, b);
        if (v->next->n) got_any = 1; else off -= b - a;       /* nothing there (a cut-off file): don't wait for it */
        feed(v, 1);
        if (v->quit || v->turn) break;
        Chunk *c = v->cur; v->cur = v->next; v->next = c;
        b = a;
        if (b > 0) continue;
        if (v->mode == 2) {
            feed(v, 1);
            if (!v->quit && !v->turn) go_forward(v, 0, off + v->frame_dur);
            break;
        }
        if (!got_any && ++empty > 1) { v->failed = 1; break; }
        b = length(v) + v->frame_dur * .5;      /* round again, from the end */
        off += length(v);
        got_any = 0;
    }
    chunk_clear(v->cur); chunk_clear(v->next);
}

static void *run(void *arg)
{
    Video *v = arg;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    int empty_loops = 0;
    double rev_from = 0, rev_off = 0;
    v->dirn = 1;
    while (!v->quit && !v->failed) {
        pthread_mutex_lock(&v->mu);
        int turn = v->turn, mode = v->mode, was = v->dirn;
        double pos = v->shown >= 0 ? v->src[v->shown] : 0, at = v->want;
        if (turn) {
            v->turn = 0;
            int dir = length(v) <= 0 ? 1 : mode == 1 ? -1 : mode == 0 ? 1 : was;
            if (dir == was && dir > 0) turn = 0;               /* already going that way */
            else {
                v->dirn = dir;
                for (int i = 0; i < NSLOT; i++) if (v->state[i] == QUEUED) v->state[i] = FREE;
            }
        }
        pthread_mutex_unlock(&v->mu);
        if (turn) {
            if (v->dirn > 0) go_forward(v, pos, at);
            else { rev_from = pos; rev_off = at + pos; }
        }
        if (v->dirn < 0) { play_reverse(v, rev_from, rev_off); continue; }

        double t0 = now_s();
        int r = av_read_frame(v->fmt, pkt);
        if (r < 0) {
            avcodec_send_packet(v->dec, NULL);
            while (!v->quit && !v->turn && avcodec_receive_frame(v->dec, f) >= 0) { emit(v, f, t0); av_frame_unref(f); t0 = now_s(); }
            if (v->turn) { avcodec_flush_buffers(v->dec); if (v->mode == 2) v->turn = 0; else continue; }
            if (v->frames_this_loop == 0) {
                if (++empty_loops > 2) { v->failed = 1; break; }
            } else empty_loops = 0;
            double len = v->last_t - v->loop_off + v->frame_dur;
            if (v->first_loop_len <= 0 && len > 0 && v->frames_this_loop > 0) v->first_loop_len = len;
            v->skip_to = -1;
            if (v->mode == 2 && length(v) > 0 && v->frames_this_loop > 0) {      /* bounce: turn round at the end */
                v->dirn = -1;
                rev_from = length(v) - v->frame_dur * .5;
                rev_off = v->loop_off + 2 * length(v) - v->frame_dur;
                continue;
            }
            /* round again: the next loop's times carry on from the end of this one */
            v->loop_off += v->first_loop_len > 0 ? v->first_loop_len : 1.0;
            v->last_t = v->loop_off - v->frame_dur;
            v->frames_this_loop = 0;
            av_seek_frame(v->fmt, v->si, v->st->start_time != AV_NOPTS_VALUE ? v->st->start_time : 0, AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(v->dec);
            continue;
        }
        pthread_mutex_lock(&v->mu);
        int behind = (v->live && v->want - v->last_t > .2) || v->last_t - v->loop_off < v->skip_to - .4;
        pthread_mutex_unlock(&v->mu);
        v->dec->skip_frame = behind ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
        if (pkt->stream_index == v->si && avcodec_send_packet(v->dec, pkt) >= 0) {
            while (!v->quit && !v->turn && avcodec_receive_frame(v->dec, f) >= 0) { emit(v, f, t0); av_frame_unref(f); t0 = now_s(); }
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    av_frame_free(&f);
    pthread_mutex_lock(&v->mu);
    pthread_cond_broadcast(&v->cv);
    pthread_mutex_unlock(&v->mu);
    return NULL;
}

void video_play(Video *v, int mode, double speed)
{
    pthread_mutex_lock(&v->mu);
    v->step = STEP * (speed < .1 ? .1 : speed > 2 ? 2 : speed);
    if (mode != v->mode) { v->mode = mode; v->turn = 1; pthread_cond_broadcast(&v->cv); }
    pthread_mutex_unlock(&v->mu);
}

double video_pos(Video *v)
{
    pthread_mutex_lock(&v->mu);
    double p = v->shown >= 0 ? v->src[v->shown] : 0;
    pthread_mutex_unlock(&v->mu);
    return p;
}

int video_probe(const char *path, VideoInfo *o)
{
    memset(o, 0, sizeof(*o));
    AVFormatContext *f = NULL;
    if (avformat_open_input(&f, path, NULL, NULL) < 0) { snprintf(o->why, sizeof(o->why), "Damaged, or not a video"); return 0; }
    AVCodecParameters *c = NULL;
    AVStream *st = NULL;
    for (unsigned i = 0; i < f->nb_streams && !c; i++)
        if (f->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !(f->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC)) { st = f->streams[i]; c = st->codecpar; }
    if (c) {
        int turned = get_rotation(st) % 180 != 0;
        o->w = turned ? c->height : c->width; o->h = turned ? c->width : c->height;
        o->fps = st->avg_frame_rate.num && st->avg_frame_rate.den ? av_q2d(st->avg_frame_rate) : 0;
        o->dur = f->duration > 0 ? f->duration / (double)AV_TIME_BASE : st->duration > 0 ? st->duration * av_q2d(st->time_base) : 0;
        if ((long long)c->width * c->height > VIDEO_MAX_PIXELS) snprintf(o->why, sizeof(o->why), "Too big: use 1080p or smaller");
        else if (c->codec_id != AV_CODEC_ID_NONE && !avcodec_find_decoder(c->codec_id)) snprintf(o->why, sizeof(o->why), "Format not supported: use H.264");
    } else if (f->nb_streams) snprintf(o->why, sizeof(o->why), "No video in this file");
    avformat_close_input(&f);
    return !o->why[0];
}

Video *video_open(const char *path, int w, int h, int from_half, char *why, int why_n)
{
    Video *v = calloc(1, sizeof(Video));
    if (!v) return NULL;
    v->W = w; v->H = h; v->shown = -1; v->first_pts = AV_NOPTS_VALUE;
    int r = avformat_open_input(&v->fmt, path, NULL, NULL);
    if (r < 0) { snprintf(why, why_n, "damaged, or not a video"); goto fail; }
    for (unsigned i = 0; i < v->fmt->nb_streams; i++) {   /* before any decoding: 4K could use up the memory */
        AVCodecParameters *c = v->fmt->streams[i]->codecpar;
        if (c->codec_type == AVMEDIA_TYPE_VIDEO && !(v->fmt->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC) &&
            (long long)c->width * c->height > VIDEO_MAX_PIXELS) { snprintf(why, why_n, "too big (%dx%d), use 1080p or smaller", c->width, c->height); goto fail; }
    }
    avformat_find_stream_info(v->fmt, NULL);
    const AVCodec *codec = NULL;
    v->si = av_find_best_stream(v->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (v->si < 0 || !codec) { snprintf(why, why_n, "its format isn't supported (use H.264)"); goto fail; }
    v->st = v->fmt->streams[v->si];
    if ((long long)v->st->codecpar->width * v->st->codecpar->height > VIDEO_MAX_PIXELS) { snprintf(why, why_n, "too big, use 1080p or smaller"); goto fail; }
    v->dec = avcodec_alloc_context3(codec);
    avcodec_parameters_to_context(v->dec, v->st->codecpar);
    v->dec->thread_count = 4;
    v->dec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    if ((r = avcodec_open2(v->dec, codec, NULL)) < 0) { av_strerror(r, why, why_n); goto fail; }
    v->rot = get_rotation(v->st);
    AVRational fr = v->st->avg_frame_rate.num ? v->st->avg_frame_rate : v->st->r_frame_rate;
    v->frame_dur = fr.num ? av_q2d(av_inv_q(fr)) : 1.0 / 30;
    if (v->frame_dur <= 0 || v->frame_dur > 1) v->frame_dur = 1.0 / 30;
    v->last_t = -v->frame_dur;
    v->due = -1e9;
    v->live = 1;
    v->step = STEP;
    v->skip_to = -1;
    v->cur = &v->ch[0]; v->next = &v->ch[1];
    for (int i = 0; i < NSLOT; i++) if (!(v->slot[i] = malloc((size_t)w * h * 4))) goto nomem;
    if (!(v->tmp = malloc((size_t)w * h * 4))) goto nomem;
    double dur = v->fmt->duration > 0 ? v->fmt->duration / (double)AV_TIME_BASE : 0;
    snprintf(v->desc, sizeof(v->desc), "%s %dx%d %.2f fps %d:%02d%s%s", codec->name, v->dec->width, v->dec->height,
             1.0 / v->frame_dur, (int)dur / 60, (int)dur % 60, v->rot ? ", turned " : "", v->rot == 90 ? "90" : v->rot == 180 ? "180" : v->rot == 270 ? "270" : "");
    if (from_half && dur > 1) {
        int64_t st0 = v->st->start_time != AV_NOPTS_VALUE ? v->st->start_time : 0;
        if (av_seek_frame(v->fmt, v->si, st0 + (int64_t)(dur / 2 / av_q2d(v->st->time_base)), AVSEEK_FLAG_BACKWARD) >= 0) v->first_pts = st0;
    }
    pthread_mutex_init(&v->mu, NULL);
    pthread_cond_init(&v->cv, NULL);
    if (pthread_create(&v->th, NULL, run, v)) { snprintf(why, why_n, "no thread"); goto fail; }
    v->started = 1;
    return v;
nomem:
    snprintf(why, why_n, "not enough memory");
fail:
    video_close(v);
    return NULL;
}

int video_frame(Video *v, double t, int wait_ms, const uint8_t **rgba)
{
    int changed = 0;
    double until = now_s() + wait_ms / 1000.0;
    pthread_mutex_lock(&v->mu);
    v->want = t;
    v->live = wait_ms <= 0;
    for (;;) {
        int best = -1;
        for (int i = 0; i < NSLOT; i++)
            if (v->state[i] == QUEUED && v->pts[i] <= t + 0.002 && (best < 0 || v->seq[i] > v->seq[best])) best = i;
        if (best >= 0) {
            for (int i = 0; i < NSLOT; i++)
                if ((v->state[i] == QUEUED && v->seq[i] < v->seq[best]) || v->state[i] == SHOWN) v->state[i] = FREE;
            v->state[best] = SHOWN;
            v->shown = best;
            changed = 1;
            pthread_cond_broadcast(&v->cv);
            /* is a later frame (still at or before t) already waiting? then take that instead */
            continue;
        }
        if (wait_ms <= 0 || v->failed || v->quit) break;
        /* the one showing is right for t if the next frame is already known to be later */
        int later = 0;
        for (int i = 0; i < NSLOT; i++) if (v->state[i] == QUEUED && v->pts[i] > t + 0.002) later = 1;
        if (later || (v->shown >= 0 && v->pts[v->shown] > t - v->frame_dur * .5)) break;
        double left = until - now_s();
        if (left <= 0) { v->late++; break; }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        long ns = ts.tv_nsec + (long)(left * 1e9);
        ts.tv_sec += ns / 1000000000L; ts.tv_nsec = ns % 1000000000L;
        v->waits++;
        pthread_cond_timedwait(&v->cv, &v->mu, &ts);
    }
    *rgba = v->shown >= 0 ? v->slot[v->shown] : NULL;
    pthread_mutex_unlock(&v->mu);
    return changed;
}

double video_lag(Video *v, double t)
{
    double lag = 0;
    pthread_mutex_lock(&v->mu);
    if (!v->failed) {
        int later = 0;
        for (int i = 0; i < NSLOT; i++) if (v->state[i] == QUEUED && v->pts[i] > t) later = 1;
        double d = v->frame_dur > v->step ? v->frame_dur : v->step;
        if (!later) lag = v->shown >= 0 ? t - v->pts[v->shown] - d : t;
        if (lag < 0) lag = 0;
    }
    pthread_mutex_unlock(&v->mu);
    return lag;
}

int video_failed(Video *v) { return v->failed; }
double video_duration(Video *v) { return v->first_loop_len > 0 ? v->first_loop_len : v->fmt->duration > 0 ? v->fmt->duration / (double)AV_TIME_BASE : 0; }
void video_describe(Video *v, char *b, int n) { snprintf(b, n, "%s", v->desc); }

void video_stats(Video *v, char *b, int n)
{
    pthread_mutex_lock(&v->mu);
    snprintf(b, n, "%d frames decoded, %.1f ms each (decode + scale), %d late, %d waits%s",
             v->decoded, v->decoded ? v->busy * 1000 / v->decoded : 0, v->late, v->waits, v->failed ? ", STOPPED (bad file?)" : "");
    v->decoded = 0; v->busy = 0; v->late = 0; v->waits = 0;
    pthread_mutex_unlock(&v->mu);
}

void video_close(Video *v)
{
    if (!v) return;
    if (v->started) {
        pthread_mutex_lock(&v->mu);
        v->quit = 1;
        pthread_cond_broadcast(&v->cv);
        pthread_mutex_unlock(&v->mu);
        pthread_join(v->th, NULL);
        pthread_mutex_destroy(&v->mu);
        pthread_cond_destroy(&v->cv);
    }
    sws_freeContext(v->sws);
    sws_freeContext(v->small_sws);
    chunk_clear(&v->ch[0]); chunk_clear(&v->ch[1]);
    avcodec_free_context(&v->dec);
    avformat_close_input(&v->fmt);
    for (int i = 0; i < NSLOT; i++) free(v->slot[i]);
    free(v->tmp);
    free(v);
}
