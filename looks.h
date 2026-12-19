/* RASTER - looks: every process's settings at once. Some come with RASTER, and there
 * are places for your own, kept in looks.cfg. */
#ifndef RASTER_LOOKS_H
#define RASTER_LOOKS_H
#include "engine.h"

#define LOOK_SLOTS 100
#define LOOK_FACTORY 25                     /* slots 1-25 start as the looks that come with RASTER */
int looks_count(void);
const char *looks_name(int i);
int looks_used(int i);                      /* 0: one of your places, still empty */
int looks_is_factory(int i);                /* 1: still the original */
int looks_restore(int i, const char *path); /* put an original back (slots 1-25) */
int looks_get(int i, Proc out[PR_COUNT]);   /* 0: empty */
void looks_load(const char *path);
int looks_save(int i, const Proc p[PR_COUNT], const char *path);   /* 0: couldn't write the file */
/* where you left off: the processes, the clip and clip B (names as in the clip list, "" for none) */
int session_save(const char *path, const Proc p[PR_COUNT], const char *clip, const char *clip_b);
int session_load(const char *path, Proc p[PR_COUNT], char *clip, int clip_n, char *clip_b, int b_n);   /* 0: nothing kept */
#endif
