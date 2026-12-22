/* RASTER - looks (see looks.h) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include "looks.h"

static Proc mine[LOOK_SLOTS][PR_COUNT];
static int saved[LOOK_SLOTS];      /* 1: kept in looks.cfg (the first 25 are the built-in ones until saved over) */

/* x, y: the right stick; a: amount. on() switches a process on and returns it. */
static Proc *on(Proc *p, int i, float x, float y, float a) { p[i].on = 1; p[i].x = x; p[i].y = y; p[i].amt = a; return &p[i]; }
static void wob(Proc *p, int i, int rate, int shape, int moves, int from)
{
    const ProcDef *d = &PROC_DEF[i];
    p[i].v[ROW_WOBBLE(d)] = rate; p[i].v[ROW_WSHAPE(d)] = shape; p[i].v[ROW_WMOVES(d)] = moves; p[i].v[ROW_WFROM(d)] = from;
}

static void l_clean(Proc *p) { (void)p; }
static void l_tunnel(Proc *p) { Proc *q = on(p, PR_FEED, .62f, .8f, .95f); q->v[0] = 1; q->v[1] = .5f; q->v[2] = 2; wob(p, PR_FEED, 1, 0, 0, 0); }
static void l_slit(Proc *p) { on(p, PR_TIME, .8f, 0, 1)->v[0] = 1; }
static void l_ripple(Proc *p) { Proc *q = on(p, PR_TIME, .6f, .3f, 1); q->v[0] = 2; on(p, PR_COLOR, .08f, .7f, .8f)->v[0] = 0; }
static void l_lines(Proc *p) { Proc *q = on(p, PR_SCAN, .4f, .4f, 1); q->v[1] = 2; q->v[2] = 1; wob(p, PR_SCAN, 1, 0, 0, 2); }
static void l_petals(Proc *p) { Proc *q = on(p, PR_MIR, .2f, .6f, 1); q->v[0] = 5; q->v[1] = 5; q->v[2] = 1; on(p, PR_COLOR, .1f, .75f, 1)->v[1] = 1; }
static void l_melt(Proc *p) { Proc *q = on(p, PR_BEND, .5f, .25f, 1); q->v[0] = 3; q->v[1] = 1; q->v[2] = 1; wob(p, PR_BEND, 1, 0, 2, 0);
    q = on(p, PR_FEED, .5f, .55f, .8f); q->v[0] = 0; q->v[2] = 1; q->v[3] = 1; }
static void l_inks(Proc *p) { Proc *q = on(p, PR_COLOR, .55f, .4f, 1); q->v[0] = 1; q->v[1] = 1; q = on(p, PR_BEND, .35f, .3f, 1); q->v[0] = 0; q->v[1] = 1; }
static void l_streaks(Proc *p) { Proc *q = on(p, PR_GLT, .35f, .9f, 1); q->v[0] = 0; q->v[1] = 2; q->v[2] = 1; wob(p, PR_GLT, 2, 3, 0, 0); }
static void l_drag(Proc *p) { Proc *q = on(p, PR_GLT, .85f, .6f, 1); q->v[0] = 2; on(p, PR_COLOR, .9f, .65f, .7f)->v[0] = 0; }
static void l_dots(Proc *p) { Proc *q = on(p, PR_GLT, .05f, .4f, 1); q->v[0] = 3; q->v[3] = 2; }
static void l_echo(Proc *p) { Proc *q = on(p, PR_KEY, .4f, .5f, .8f); q->v[0] = 1; q->v[1] = 0; q->v[2] = 3; q->px = .1f; on(p, PR_FEED, .5f, .5f, .75f)->v[0] = 0; }
static void l_rings(Proc *p) { Proc *q = on(p, PR_PAT, .35f, .5f, .8f); q->v[0] = 1; q->v[1] = 0; q->v[2] = 3; q->v[3] = 1; on(p, PR_COLOR, .6f, .35f, 1)->v[0] = 1; }
static void l_chain(Proc *p) { Proc *q = on(p, PR_PAT, .3f, .3f, 1); q->v[0] = 6; q->v[1] = 1; q->v[3] = 2; wob(p, PR_PAT, 2, 0, 2, 0);
    q = on(p, PR_BEND, .4f, .3f, 1); q->v[0] = 2; q->v[1] = 1; wob(p, PR_BEND, 2, 0, 0, 1); on(p, PR_COLOR, .2f, .6f, 1); wob(p, PR_COLOR, 1, 0, 0, 1); }

static void l_tape(Proc *p) { Proc *q = on(p, PR_CLIP, .42f, .5f, 1); q->v[0] = 0; wob(p, PR_CLIP, 2, 3, 0, 0);
    q = on(p, PR_COLOR, .02f, .45f, .6f); q->v[0] = 4; wob(p, PR_COLOR, 2, 3, 1, 1); q = on(p, PR_FEED, .5f, .5f, .6f); q->v[0] = 0; }
static void l_rewind(Proc *p) { Proc *q = on(p, PR_CLIP, .33f, .5f, 1); q->v[0] = 1; q = on(p, PR_FEED, .5f, .62f, .85f); q->v[0] = 0; q->v[2] = 1; q->v[3] = 1; }

static void l_kaleido(Proc *p) { Proc *q = on(p, PR_MIR, .3f, .55f, 1); q->v[0] = 5; q->v[1] = 4; wob(p, PR_MIR, 1, 0, 0, 0); on(p, PR_COLOR, .3f, .7f, .8f)->v[1] = 1; }
static void l_rain(Proc *p) { Proc *q = on(p, PR_GLT, .3f, .6f, 1); q->v[0] = 1; q->v[1] = 2; q->v[2] = 2; q = on(p, PR_GEO, .5f, .5f, 1); q->v[1] = 2; }
static void l_grid(Proc *p) { Proc *q = on(p, PR_SCAN, .55f, .5f, 1); q->v[0] = 2; q->v[1] = 2; q->v[2] = 0; q->v[3] = 1; wob(p, PR_SCAN, 1, 0, 0, 0); }
static void l_solar(Proc *p) { Proc *q = on(p, PR_COLOR, .3f, .8f, 1); q->v[0] = 3; q->v[1] = 1; wob(p, PR_COLOR, 2, 0, 3, 2); }
static void l_veil(Proc *p) { Proc *q = on(p, PR_PAT, .4f, .5f, .6f); q->v[0] = 6; q->v[1] = 0; q->v[2] = 2; q->v[3] = 1; }
static void l_mosh(Proc *p) { Proc *q = on(p, PR_GLT, .55f, .3f, 1); q->v[0] = 2; q->v[1] = 0; q->v[2] = 0; q = on(p, PR_CLIP, .4f, .5f, 1); q->v[0] = 0; }
static void l_ghosts(Proc *p) { on(p, PR_COLOR, .5f, .7f, 1)->v[0] = 4; Proc *q = on(p, PR_FEED, .5f, .55f, .7f); q->v[0] = 0; q->v[2] = 1; }
static void l_warp(Proc *p) { Proc *q = on(p, PR_GEO, .5f, .5f, 1); q->v[0] = 3; q->v[2] = 1; q = on(p, PR_BEND, .45f, .35f, 1); q->v[0] = 2; q->v[1] = 1; q->v[2] = 1; }
static void l_breath(Proc *p) { Proc *q = on(p, PR_FEED, .5f, .7f, .85f); q->v[0] = 0; wob(p, PR_FEED, 1, 0, 1, 2); }

static const struct { const char *name; void (*set)(Proc *); } BUILT[] = {
    { "CLEAN SLATE", l_clean }, { "TUNNEL BLOOM", l_tunnel }, { "SLIT GLASS", l_slit }, { "TIME RIPPLE", l_ripple },
    { "GREEN LINES", l_lines }, { "PETALS", l_petals }, { "SLOW MELT", l_melt }, { "RUNNING INKS", l_inks },
    { "SORT STREAKS", l_streaks }, { "COLOR DRAG", l_drag }, { "DUOTONE DOTS", l_dots }, { "ECHO TRAILS", l_echo },
    { "RING WASH", l_rings }, { "CHAIN DRIFT", l_chain },
    { "WORN TAPE", l_tape }, { "SLOW REWIND", l_rewind },
    { "KALEIDO SPIN", l_kaleido }, { "PIXEL RAIN", l_rain }, { "VECTOR GRID", l_grid }, { "ACID SOLAR", l_solar },
    { "PLASMA VEIL", l_veil }, { "MOSH DRIFT", l_mosh }, { "RGB GHOSTS", l_ghosts }, { "WARP TILES", l_warp },
    { "BREATHING ZOOM", l_breath },
};
#define NBUILT ((int)(sizeof(BUILT) / sizeof(BUILT[0])))

int looks_count(void) { return LOOK_SLOTS; }
int looks_used(int i) { return i >= 0 && i < LOOK_SLOTS && (saved[i] || i < LOOK_FACTORY); }
int looks_is_factory(int i) { return i >= 0 && i < LOOK_FACTORY && !saved[i]; }

const char *looks_name(int i)
{
    static char b[96];
    int n = snprintf(b, sizeof(b), "%d  ", i + 1);
    if (looks_is_factory(i)) { snprintf(b + n, sizeof(b) - n, "%s", BUILT[i].name); return b; }
    if (!saved[i]) { snprintf(b + n, sizeof(b) - n, "(empty)"); return b; }
    n += snprintf(b + n, sizeof(b) - n, "MINE");
    for (int p = 0; p < PR_COUNT; p++) if (mine[i][p].on) n += snprintf(b + n, sizeof(b) - n, " %s", PROC_DEF[p].code);
    return b;
}

int looks_get(int i, Proc out[PR_COUNT])
{
    if (!looks_used(i)) return 0;
    if (saved[i]) { memcpy(out, mine[i], sizeof(mine[i])); return 1; }
    for (int p = 0; p < PR_COUNT; p++) { proc_default(p, &out[p]); out[p].on = 0; }
    BUILT[i].set(out);
    return 1;
}

static float lim(float v, float a, float b) { return isfinite(v) ? (v < a ? a : v > b ? b : v) : a; }

/* one line for each process: look number, its code, on, x, y, px, py, amount, settings.
 * "looks 3" files have a value for every settings row (MAX_ROWS). Older ones have 8, from
 * before PATTERN had LAYER 2: its wobble rows move down past the three new rows. */
void looks_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[400], code[8];
    int shift = LOOK_FACTORY, seen = 0, ver = 1;   /* an older file (no header) has MINE 1-12: they now live from slot 26 */
    while (fgets(line, sizeof(line), f)) {
        int n, o, used = 0;
        Proc q;
        memset(&q, 0, sizeof(q));
        float *v = q.v;
        if (!seen) {
            seen = 1;
            if (!strncmp(line, "# RASTER looks 3", 16)) { shift = 0; ver = 3; continue; }
            if (!strncmp(line, "# RASTER looks 2", 16)) { shift = 0; ver = 2; continue; }
        }
        if (line[0] == '#' || sscanf(line, "%d %7s %d %f %f %f %f %f%n", &n, code, &o, &q.x, &q.y, &q.px, &q.py, &q.amt, &used) != 8
            || (n += shift) < 1 || n > LOOK_SLOTS) continue;
        int want = ver >= 3 ? MAX_ROWS : 8, got = 0;
        char *s = line + used, *e;
        while (got < want) { float x = strtof(s, &e); if (e == s) break; v[got++] = x; s = e; }
        if (got != want) continue;
        for (int p = 0; p < PR_COUNT; p++) {
            if (strcmp(code, PROC_DEF[p].code)) continue;
            if (ver < 3 && p == PR_PAT) {          /* old PATTERN: SHAPE USE BLEND MOTION, then the four wobble rows */
                for (int r = 3; r >= 0; r--) v[ROW_WOBBLE(&PROC_DEF[p]) + r] = v[4 + r];
                v[4] = 0; v[5] = 1; v[6] = 0;      /* LAYER 2 off, SHAPE 2 rings, COLORS grey */
            }
            if (!saved[n - 1]) { for (int k = 0; k < PR_COUNT; k++) { proc_default(k, &mine[n - 1][k]); mine[n - 1][k].on = 0; } saved[n - 1] = 1; }
            q.on = o != 0;
            q.x = lim(q.x, 0, 1); q.y = lim(q.y, 0, 1); q.amt = lim(q.amt, 0, 1); q.px = lim(q.px, -1, 1); q.py = lim(q.py, -1, 1);
            for (int r = 0; r < MAX_ROWS; r++) {
                const Row *row = &PROC_DEF[p].row[r];
                if (r >= PROC_DEF[p].nrows) v[r] = 0;
                else v[r] = row->type == ROW_LEVEL ? lim(v[r], 0, 1) : floorf(lim(v[r], 0, (float)(row->n - 1)));
            }
            mine[n - 1][p] = q;
        }
    }
    fclose(f);
}

static int write_all(const char *path)
{
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s.new", path);      /* write a new file, then swap: a power cut can't lose the old one */
    FILE *f = fopen(tmp, "w");
    if (!f) return 0;
    fprintf(f, "# RASTER looks 3\n");
    for (int n = 0; n < LOOK_SLOTS; n++)
        for (int k = 0; saved[n] && k < PR_COUNT; k++) {
            const Proc *q = &mine[n][k];
            fprintf(f, "%d %s %d %.4f %.4f %.4f %.4f %.4f", n + 1, PROC_DEF[k].code, q->on, q->x, q->y, q->px, q->py, q->amt);
            for (int r = 0; r < MAX_ROWS; r++) fprintf(f, " %.4f", q->v[r]);
            fputc('\n', f);
        }
    int ok = !ferror(f) && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (fclose(f) != 0) ok = 0;
    return ok && rename(tmp, path) == 0;
}

int looks_save(int i, const Proc p[PR_COUNT], const char *path)
{
    if (i < 0 || i >= LOOK_SLOTS) return 0;
    memcpy(mine[i], p, sizeof(mine[i]));
    saved[i] = 1;
    return write_all(path);
}

int looks_restore(int i, const char *path)
{
    if (i < 0 || i >= LOOK_FACTORY) return 0;
    saved[i] = 0;
    return write_all(path);
}
