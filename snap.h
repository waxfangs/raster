/* RASTER - SNAPSHOT: saves one picture as a PNG (no extra libraries needed). */
#ifndef RASTER_SNAP_H
#define RASTER_SNAP_H
#include <stdint.h>

/* rgba: w x h, top row first. Writes an RGB PNG; returns 1 if it was written. */
int snap_png(const char *path, const uint8_t *rgba, int w, int h);

#endif
