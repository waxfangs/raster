/* RASTER - plays a clip from the SD card: decodes on its own thread, scales and
 * crops each frame to the engine's size, and keeps a few frames ready. Loops. */
#ifndef RASTER_VIDEO_H
#define RASTER_VIDEO_H
#include <stdint.h>

typedef struct Video Video;

Video *video_open(const char *path, int w, int h, char *why, int why_n);
/* The newest frame at or before clip time t (seconds, keeps counting past the end:
 * the clip loops). wait_ms > 0 waits that long for the decoder to catch up
 * (recording, so no frame is skipped). Returns 1 and sets *rgba when the frame
 * changed since the last call. *rgba stays valid until the next call. */
int video_frame(Video *v, double t, int wait_ms, const uint8_t **rgba);
double video_duration(Video *v);
void video_describe(Video *v, char *buf, int n);   /* codec, size, rate */
void video_stats(Video *v, char *buf, int n);      /* decoding speed since the last call */
void video_close(Video *v);

#endif
