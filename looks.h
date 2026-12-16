/* RASTER - looks: every process's settings at once. Some come with RASTER, and there
 * are places for your own, kept in looks.cfg. */
#ifndef RASTER_LOOKS_H
#define RASTER_LOOKS_H
#include "engine.h"

#define MY_LOOKS 12
int looks_count(void);                      /* your places first, then the ones that come with it */
const char *looks_name(int i);
int looks_used(int i);                      /* 0: one of your places, still empty */
int looks_get(int i, Proc out[PR_COUNT]);   /* 0: empty */
void looks_load(const char *path);
int looks_save(int i, const Proc p[PR_COUNT], const char *path);   /* 0: couldn't write the file */
#endif
