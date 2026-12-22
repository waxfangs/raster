/* RASTER - the picture engine: a chain of processes on the graphics chip.
 *
 *   source (clip frame) --> history (the last few seconds, kept on the GPU)
 *        |
 *        v
 *   CLIP     how the clip plays: speed, reverse, bounce (done by main.c and video.c)
 *   TIME     each part of the picture comes from a different moment
 *   WEAVE    the picture cut into threads, woven over and under another picture
 *   PATTERN  waves, shapes or noise: mixed in, bending the picture, or a matte for KEY
 *   GEO      zoom, turn, pan, tile, pixelate
 *   MIRROR   mirror halves, quarters, or a kaleidoscope
 *   BEND     the picture warps itself (by its own edges, brightness or color) or by waves/noise
 *   KEY      clip B (or an echo, or the pattern) keyed in, with blend modes and a frame hold
 *   GLITCH   pixel sort, block shift, mosh smear, dither
 *   INK      movement in the clip drags ink across the picture, and the ink keeps flowing
 *   MELT     bright (or dark) parts drip and sag like warm wax; movement re-forms them
 *   WEATHER  parts that stay still slowly weather: fade, crack, crumble, grow over
 *   GROWTH   a living pattern (reaction-diffusion) grows over the picture, fed by its light
 *   FEED     the last output, moved and turned, is mixed or keyed back in
 *   SCAN     Rutt-Etra scan lines, pushed by brightness
 *   COLOR    hue, palette, posterize, solarize, channel split
 *        |
 *        v
 *   flash limiter --> output (screen, and RESAMPLE recordings)
 */
#ifndef RASTER_ENGINE_H
#define RASTER_ENGINE_H
#include <stdint.h>
#include "glmini.h"

/* in chain order: the screen shows them in this order too */
enum { PR_CLIP, PR_TIME, PR_WEAVE, PR_PAT, PR_GEO, PR_MIR, PR_BEND, PR_KEY, PR_GLT, PR_INK, PR_MELT, PR_WTH, PR_GROW,
       PR_FEED, PR_SCAN, PR_COLOR, PR_COUNT };

#define MAX_ROWS 12
enum { ROW_CHOICE, ROW_LEVEL };
typedef struct {
    const char *label;
    int type;
    int n;                   /* choices */
    const char *choice[8];
} Row;

typedef struct {
    const char *code, *name;
    const char *xname, *yname, *posname;
    int nrows;
    Row row[MAX_ROWS];
} ProcDef;

typedef struct {
    int on;
    float x, y;              /* right stick: the two main settings, 0..1 */
    float px, py;            /* left stick: position, -1..1 */
    float amt;               /* L2/R2: how much, 0..1 */
    float v[MAX_ROWS];       /* the settings list (choice index, or level 0..1) */
} Proc;

extern const ProcDef PROC_DEF[PR_COUNT];
void proc_default(int p, Proc *out);
/* names and text for the readouts (some change with the process's mode) */
const char *proc_xname(int p, const Proc *pr);
const char *proc_yname(int p, const Proc *pr);
void proc_xtext(int p, const Proc *pr, char *buf, int n);
void proc_ytext(int p, const Proc *pr, char *buf, int n);
void proc_rowtext(int p, const Proc *pr, int row, char *buf, int n);

/* rows every process shares, at the end of its list */
#define ROW_WOBBLE(pd) ((pd)->nrows - 4)
#define ROW_WSHAPE(pd) ((pd)->nrows - 3)
#define ROW_WMOVES(pd) ((pd)->nrows - 2)    /* which setting it moves */
#define ROW_WFROM(pd)  ((pd)->nrows - 1)    /* its own clock, the wobble before it in the chain, or the picture */

/* KEY's settings rows, for main.c (which feeds clip B) */
enum { KEY_ROW_FROM, KEY_ROW_BY, KEY_ROW_BLEND, KEY_ROW_HOLD };
enum { KEY_FROM_CLIPB, KEY_FROM_ECHO, KEY_FROM_PATTERN, KEY_FROM_LOOP, KEY_FROM_BOUNCE };   /* LOOP/BOUNCE: clip B's first seconds, from memory */

int engine_init(int w, int h, int max_history);   /* 0 if the graphics chip can't */
const char *engine_error(void);
int engine_history(void);                         /* frames of history it keeps */
void engine_source_rgba(const uint8_t *rgba);     /* a new clip frame, w x h, top row first */
void engine_source_pattern(float t);              /* no clip: a test picture */
void engine_source_b_rgba(const uint8_t *rgba);   /* a new frame of clip B (for KEY) */
int engine_source_b_half(const uint8_t *rgba);    /* ... or at half size (B LOOP); 0 if the chip can't */
void engine_source_b_none(void);                  /* no clip B: KEY uses an echo instead */
void engine_step(const Proc pr[PR_COUNT], float t, float dt, int flash_limit, int freeze_history);
const Proc *engine_now(int p);                    /* a process as it was last used, with its wobble */
float clip_speed(const Proc *p);                  /* CLIP: 0.125 .. 2 */
GLuint engine_output(void);
void engine_read(uint8_t *rgba);                  /* the output, top row first */
void engine_blit(GLuint tex, int sw, int sh);     /* draw a texture over the whole screen */
void engine_lift(float k);                        /* engine_blit lifts dark parts: 0 = not at all */
void engine_blit_rect(GLuint tex, int x, int y, int w, int h);   /* ... or a part of it (y from the bottom) */
void engine_clear_feedback(void);
/* a rough look at the source and the output (16 x 12 points), to notice a black or stuck picture */
#define PROBE_N 192
void engine_probe(uint8_t src_l[PROBE_N], uint8_t out_l[PROBE_N]);

#endif
