/* RASTER - plays a clip from the SD card: decodes on its own thread, scales and
 * crops each frame to the engine's size, and keeps a few frames ready. Loops. */
#ifndef RASTER_VIDEO_H
#define RASTER_VIDEO_H
#include <stdint.h>

typedef struct Video Video;

#define VIDEO_MAX_PIXELS (1920 * 1440)   /* bigger (4K) is too much for the Brick's memory */

/* a quick look at a file without decoding it: 1 if it should play, else why says what's wrong */
typedef struct { int w, h; double dur, fps; char why[100]; } VideoInfo;
int video_probe(const char *path, VideoInfo *o);

/* from_half: start half-way through (KEY's clip B, when it's the same clip) */
Video *video_open(const char *path, int w, int h, int from_half, char *why, int why_n);
/* The newest frame at or before clip time t (seconds, keeps counting past the end:
 * the clip loops). wait_ms > 0 waits that long for the decoder to catch up
 * (recording, so no frame is skipped). Returns 1 and sets *rgba when the frame
 * changed since the last call. *rgba stays valid until the next call. */
int video_frame(Video *v, double t, int wait_ms, const uint8_t **rgba);
/* how it plays: 0 forward, 1 reverse, 2 bounce (there and back). Clip time t always counts up,
 * whichever way the picture goes; the caller moves t faster or slower, and says how fast
 * here so the right number of pictures is made (slow motion uses every one a 60 or 240 fps
 * clip has). */
void video_play(Video *v, int mode, double speed);
double video_pos(Video *v);                        /* where in the file the shown picture is, in seconds */
/* how many seconds the picture is behind clip time t because decoding is too slow (0 = keeping up) */
double video_lag(Video *v, double t);
int video_failed(Video *v);                        /* 1: the file is damaged, nothing more will come */
double video_duration(Video *v);
void video_describe(Video *v, char *buf, int n);   /* codec, size, rate */
void video_stats(Video *v, char *buf, int n);      /* decoding speed since the last call */
void video_close(Video *v);

/* for the camera (cam.c): only the cropping and scaling, one picture at a time (end with video_close) */
struct AVFrame;
Video *video_scaler(int w, int h);
int video_scale(Video *v, struct AVFrame *f, uint8_t *rgba);   /* w x h RGBA; 0 if it can't */

#endif
