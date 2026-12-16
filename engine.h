/* RASTER - the picture engine: a chain of processes on the graphics chip.
 *
 *   source (clip frame) --> history (the last few seconds, kept on the GPU)
 *        |
 *        v
 *   TIME  each part of the picture comes from a different moment
 *   BEND  the picture warps itself (by its own edges, brightness or color) or by waves/noise
 *   FEED  the last output, moved and turned, is mixed or keyed back in
 *   COLOR hue, palette, posterize, solarize, channel split
 *        |
 *        v
 *   flash limiter --> output (screen, and RESAMPLE recordings)
 */
#ifndef RASTER_ENGINE_H
#define RASTER_ENGINE_H
#include <stdint.h>
#include "glmini.h"

enum { PR_TIME, PR_BEND, PR_FEED, PR_COLOR, PR_COUNT };

#define MAX_ROWS 6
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
/* text for the readouts */
void proc_xtext(int p, const Proc *pr, char *buf, int n);
void proc_ytext(int p, const Proc *pr, char *buf, int n);
void proc_rowtext(int p, const Proc *pr, int row, char *buf, int n);

/* rows every process shares, at the end of its list */
#define ROW_WOBBLE(pd) ((pd)->nrows - 2)
#define ROW_WSHAPE(pd) ((pd)->nrows - 1)

int engine_init(int w, int h, int max_history);   /* 0 if the graphics chip can't */
const char *engine_error(void);
int engine_history(void);                         /* frames of history it keeps */
void engine_source_rgba(const uint8_t *rgba);     /* a new clip frame, w x h, top row first */
void engine_source_pattern(float t);              /* no clip: a test picture */
void engine_step(const Proc pr[PR_COUNT], float t, float dt, int flash_limit, int freeze_history);
GLuint engine_output(void);
void engine_read(uint8_t *rgba);                  /* the output, top row first */
void engine_blit(GLuint tex, int sw, int sh);     /* draw a texture over the whole screen */
void engine_clear_feedback(void);

#endif
