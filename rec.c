/* RASTER - recording (see rec.h). MPEG-4 video in an ordinary MP4, with the index
 * moved to the front when the recording stops ("faststart"), because the Brick's own
 * video player won't open fragmented MP4s. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
#include "rec.h"

#define NBUF 8

struct Rec {
    AVFormatContext *oc;
    AVCodecContext *enc;
    AVStream *st;
    struct SwsContext *sws;
    AVFrame *yuv;
    AVPacket *pkt;
    int W, H;
    uint8_t *buf[NBUF];
    int rd, wr, n;
    pthread_t th;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    int stop, failed, started, header;
    int64_t next_pts;
    int frames, dropped;
};

static int drain(Rec *r)
{
    int ret;
    while ((ret = avcodec_receive_packet(r->enc, r->pkt)) >= 0) {
        if (!r->pkt->duration) r->pkt->duration = 1;
        av_packet_rescale_ts(r->pkt, r->enc->time_base, r->st->time_base);
        r->pkt->stream_index = r->st->index;
        if (av_interleaved_write_frame(r->oc, r->pkt) < 0) r->failed = 1;
    }
    return ret == AVERROR(EAGAIN) || ret == AVERROR_EOF;
}

static void encode(Rec *r, const uint8_t *rgba)
{
    if (av_frame_make_writable(r->yuv) < 0) { r->failed = 1; return; }
    const uint8_t *src[1] = { rgba };
    int ls[1] = { r->W * 4 };
    sws_scale(r->sws, src, ls, 0, r->H, r->yuv->data, r->yuv->linesize);
    r->yuv->pts = r->next_pts++;
    if (avcodec_send_frame(r->enc, r->yuv) < 0) { r->failed = 1; return; }
    drain(r);
}

static void *run(void *arg)
{
    Rec *r = arg;
    pthread_mutex_lock(&r->mu);
    for (;;) {
        while (!r->n && !r->stop) pthread_cond_wait(&r->cv, &r->mu);
        if (!r->n && r->stop) break;
        uint8_t *b = r->buf[r->rd];
        pthread_mutex_unlock(&r->mu);
        if (!r->failed) encode(r, b);
        pthread_mutex_lock(&r->mu);
        r->rd = (r->rd + 1) % NBUF;
        r->n--;
        if (!r->failed) r->frames++;
        pthread_cond_broadcast(&r->cv);
    }
    pthread_mutex_unlock(&r->mu);
    if (!r->failed) { avcodec_send_frame(r->enc, NULL); drain(r); }
    return NULL;
}

static void cleanup(Rec *r)
{
    sws_freeContext(r->sws);
    av_frame_free(&r->yuv);
    av_packet_free(&r->pkt);
    avcodec_free_context(&r->enc);
    if (r->oc) {
        if (r->oc->pb) avio_closep(&r->oc->pb);
        avformat_free_context(r->oc);
    }
    for (int i = 0; i < NBUF; i++) free(r->buf[i]);
    free(r);
}

Rec *rec_start(const char *path, int w, int h, int fps, char *why, int why_n)
{
    Rec *r = calloc(1, sizeof(Rec));
    if (!r) return NULL;
    r->W = w; r->H = h;
    int e;
    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!codec) { snprintf(why, why_n, "no MPEG-4 encoder"); goto fail; }
    if ((e = avformat_alloc_output_context2(&r->oc, NULL, "mp4", path)) < 0) { av_strerror(e, why, why_n); goto fail; }
    r->st = avformat_new_stream(r->oc, NULL);
    r->enc = avcodec_alloc_context3(codec);
    r->enc->width = w;
    r->enc->height = h;
    r->enc->pix_fmt = AV_PIX_FMT_YUV420P;
    r->enc->time_base = (AVRational){ 1, fps };
    r->enc->framerate = (AVRational){ fps, 1 };
    r->enc->gop_size = fps;              /* a keyframe every second */
    r->enc->max_b_frames = 0;
    r->enc->flags |= AV_CODEC_FLAG_QSCALE;
    r->enc->global_quality = FF_QP2LAMBDA * 3;
    r->enc->thread_count = 2;
    r->enc->color_range = AVCOL_RANGE_MPEG;
    if (r->oc->oformat->flags & AVFMT_GLOBALHEADER) r->enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if ((e = avcodec_open2(r->enc, codec, NULL)) < 0) { av_strerror(e, why, why_n); goto fail; }
    avcodec_parameters_from_context(r->st->codecpar, r->enc);
    r->st->time_base = r->enc->time_base;
    if ((e = avio_open(&r->oc->pb, path, AVIO_FLAG_WRITE)) < 0) { av_strerror(e, why, why_n); goto fail; }
    AVDictionary *opt = NULL;
    av_dict_set(&opt, "movflags", "faststart", 0);   /* normal MP4; index moved to the front at the end */
    e = avformat_write_header(r->oc, &opt);
    av_dict_free(&opt);
    if (e < 0) { av_strerror(e, why, why_n); goto fail; }
    r->header = 1;
    r->sws = sws_getContext(w, h, AV_PIX_FMT_RGBA, w, h, AV_PIX_FMT_YUV420P, SWS_BILINEAR, NULL, NULL, NULL);
    r->yuv = av_frame_alloc();
    r->pkt = av_packet_alloc();
    if (!r->sws || !r->yuv || !r->pkt) { snprintf(why, why_n, "not enough memory"); goto fail; }
    r->yuv->format = AV_PIX_FMT_YUV420P; r->yuv->width = w; r->yuv->height = h;
    if (av_frame_get_buffer(r->yuv, 0) < 0) { snprintf(why, why_n, "not enough memory"); goto fail; }
    for (int i = 0; i < NBUF; i++) if (!(r->buf[i] = malloc((size_t)w * h * 4))) { snprintf(why, why_n, "not enough memory"); goto fail; }
    pthread_mutex_init(&r->mu, NULL);
    pthread_cond_init(&r->cv, NULL);
    if (pthread_create(&r->th, NULL, run, r)) { snprintf(why, why_n, "no thread"); goto fail; }
    r->started = 1;
    return r;
fail:
    if (r->header) av_write_trailer(r->oc);
    cleanup(r);
    return NULL;
}

int rec_push(Rec *r, const uint8_t *rgba, int wait_ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    long ns = ts.tv_nsec + (long)wait_ms * 1000000L;
    ts.tv_sec += ns / 1000000000L; ts.tv_nsec = ns % 1000000000L;
    pthread_mutex_lock(&r->mu);
    while (r->n == NBUF && wait_ms > 0)
        if (pthread_cond_timedwait(&r->cv, &r->mu, &ts)) break;
    if (r->n == NBUF) { r->dropped++; pthread_mutex_unlock(&r->mu); return 0; }
    int slot = r->wr;
    pthread_mutex_unlock(&r->mu);
    memcpy(r->buf[slot], rgba, (size_t)r->W * r->H * 4);   /* the encoder never touches a slot that isn't queued */
    pthread_mutex_lock(&r->mu);
    r->wr = (r->wr + 1) % NBUF;
    r->n++;
    pthread_cond_broadcast(&r->cv);
    pthread_mutex_unlock(&r->mu);
    return 1;
}

int rec_room(Rec *r)
{
    pthread_mutex_lock(&r->mu);
    int n = NBUF - r->n;
    pthread_mutex_unlock(&r->mu);
    return n;
}

int rec_frames(Rec *r) { return r->frames; }
int rec_dropped(Rec *r) { return r->dropped; }

int rec_failed(Rec *r) { return r->failed; }

int rec_stop(Rec *r, int *frames)
{
    pthread_mutex_lock(&r->mu);
    r->stop = 1;
    pthread_cond_broadcast(&r->cv);
    pthread_mutex_unlock(&r->mu);
    pthread_join(r->th, NULL);
    if (frames) *frames = r->frames;
    int ok = !r->failed && av_write_trailer(r->oc) >= 0;
    pthread_mutex_destroy(&r->mu);
    pthread_cond_destroy(&r->cv);
    cleanup(r);
    return ok;
}
