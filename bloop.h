/* RASTER - KEY's B LOOP: the first few seconds of clip B, kept in memory and
 * played round and round, so only one video is being decoded at a time.
 *
 * It fills while clip B plays live the first time through (each new picture is
 * added with its place in the file), then the decoder is closed and the loop
 * plays from memory. Pictures are kept at half size (a quarter of the memory);
 * the graphics chip makes them full size again, smoothly, for free. */
#ifndef RASTER_BLOOP_H
#define RASTER_BLOOP_H
#include <stdint.h>

#define BLOOP_SECONDS 4.0
#define BLOOP_MAX_FRAMES 150          /* 4 s at up to 37 fps; 320x240x4 each: 46 MB at the most */

typedef struct BLoop BLoop;

/* w x h is the full picture size (even numbers); NULL if there isn't the memory */
BLoop *bloop_new(int w, int h, double seconds, int max_frames);
/* a new picture of clip B at file position pos (seconds). Returns 1 once the loop
 * is complete: it reached its length, ran out of room, or the clip looped (or jumped
 * back) - a clip shorter than the loop becomes the whole loop. */
int bloop_add(BLoop *b, const uint8_t *rgba, double pos);
int bloop_ready(const BLoop *b);
int bloop_frames(const BLoop *b);
double bloop_length(const BLoop *b);
/* the picture for loop time t (any value, counts up; it wraps). bounce: there and
 * back, so it never jumps. Returns the half-size picture (w/2 x h/2) and sets *changed
 * when it's a different one from last time. Only once ready. */
const uint8_t *bloop_frame(BLoop *b, double t, int bounce, int *changed);
/* a half-size picture made full size, smoothly, on the CPU (only if the chip can't) */
const uint8_t *bloop_full(BLoop *b, const uint8_t *half);
void bloop_free(BLoop *b);

#endif
