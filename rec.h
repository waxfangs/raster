/* RASTER - RESAMPLE: records the processed picture to an MP4 on the SD card,
 * on its own thread. The file can be loaded back as a clip and processed again. */
#ifndef RASTER_REC_H
#define RASTER_REC_H
#include <stdint.h>

typedef struct Rec Rec;
Rec *rec_start(const char *path, int w, int h, int fps, char *why, int why_n);
/* hands over one frame (w x h RGBA, top row first). Waits up to wait_ms if the
 * encoder is behind; returns 0 if the frame had to be dropped. */
int rec_push(Rec *r, const uint8_t *rgba, int wait_ms);
int rec_room(Rec *r);                 /* frames rec_push can take now without waiting */
int rec_frames(Rec *r);
int rec_dropped(Rec *r);
int rec_failed(Rec *r);                             /* 1: writing stopped working (card full or removed) */
int rec_stop(Rec *r, int *frames);   /* finishes the file; returns 1 if it was written cleanly */

#endif
