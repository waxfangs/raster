/* RASTER - KEY's B LOOP (see bloop.h) */
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "bloop.h"

struct BLoop {
    int w, h, hw, hh;            /* full size, half size */
    int max, n, ready, shown;
    double len, want, pos0, last;
    uint8_t **px;                /* half-size pictures */
    double *t;                   /* each one's time from the start of the loop */
    uint8_t *out;                /* the full-size picture handed out */
};

BLoop *bloop_new(int w, int h, double seconds, int max_frames)
{
    BLoop *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    b->w = w; b->h = h; b->hw = w / 2; b->hh = h / 2;
    b->max = max_frames; b->want = seconds; b->shown = -1;
    b->px = calloc(max_frames, sizeof(*b->px));
    b->t = calloc(max_frames, sizeof(*b->t));
    b->out = malloc((size_t)w * h * 4);
    if (!b->px || !b->t || !b->out) { bloop_free(b); return NULL; }
    return b;
}

/* close the loop: its length is the last picture's time plus one picture's worth */
static void finish(BLoop *b)
{
    double step = b->n > 1 ? b->t[b->n - 1] / (b->n - 1) : 1.0 / 30;
    if (step <= 0) step = 1.0 / 30;
    b->len = b->t[b->n - 1] + step;
    b->ready = 1;
}

int bloop_add(BLoop *b, const uint8_t *rgba, double pos)
{
    if (b->ready) return 1;
    if (!b->n) b->pos0 = pos;
    double t = pos - b->pos0;
    if (b->n) {
        if (t < b->last - .001) { finish(b); return 1; }   /* the clip went round (or jumped back) */
        if (t < b->last + .001) return 0;                  /* the same moment again */
        if (t >= b->want) { finish(b); return 1; }
    }
    uint8_t *d = malloc((size_t)b->hw * b->hh * 4);
    if (!d) { if (b->n) finish(b); return b->ready; }     /* out of memory: keep what there is */
    /* 2x2 average down to half size */
    int W = b->w;
    for (int y = 0; y < b->hh; y++) {
        const uint8_t *r0 = rgba + (size_t)(y * 2) * W * 4, *r1 = r0 + (size_t)W * 4;
        uint8_t *o = d + (size_t)y * b->hw * 4;
        for (int x = 0; x < b->hw; x++, r0 += 8, r1 += 8, o += 4) {
            o[0] = (r0[0] + r0[4] + r1[0] + r1[4] + 2) >> 2;
            o[1] = (r0[1] + r0[5] + r1[1] + r1[5] + 2) >> 2;
            o[2] = (r0[2] + r0[6] + r1[2] + r1[6] + 2) >> 2;
            o[3] = 255;
        }
    }
    b->px[b->n] = d;
    b->t[b->n] = t;
    b->last = t;
    b->n++;
    if (b->n >= b->max) { finish(b); return 1; }
    return 0;
}

int bloop_ready(const BLoop *b) { return b && b->ready; }
int bloop_frames(const BLoop *b) { return b ? b->n : 0; }
double bloop_length(const BLoop *b) { return b ? b->len : 0; }

/* half size back to full size, smoothly (each new pixel sits a quarter of the way between old ones) */
const uint8_t *bloop_full(BLoop *b, const uint8_t *s)
{
    int hw = b->hw, hh = b->hh, W = b->w;
    for (int y = 0; y < b->h; y++) {
        /* y even: 1/4 of half-row y/2-1 and 3/4 of y/2; y odd: 3/4 of y/2 and 1/4 of y/2+1 */
        int ya, yb, wa, wb;
        if (y & 1) { ya = y >> 1; yb = ya + 1; wa = 3; wb = 1; }
        else       { ya = (y >> 1) - 1; yb = y >> 1; wa = 1; wb = 3; }
        if (ya < 0) ya = 0;
        if (yb >= hh) yb = hh - 1;
        const uint8_t *ra = s + (size_t)ya * hw * 4, *rb = s + (size_t)yb * hw * 4;
        uint8_t *o = b->out + (size_t)y * W * 4;
        for (int x = 0; x < W; x++, o += 4) {
            int xa, xb, ua, ub;
            if (x & 1) { xa = x >> 1; xb = xa + 1; ua = 3; ub = 1; }
            else       { xa = (x >> 1) - 1; xb = x >> 1; ua = 1; ub = 3; }
            if (xa < 0) xa = 0;
            if (xb >= hw) xb = hw - 1;
            const uint8_t *p00 = ra + xa * 4, *p01 = ra + xb * 4, *p10 = rb + xa * 4, *p11 = rb + xb * 4;
            for (int c = 0; c < 3; c++)
                o[c] = (uint8_t)((wa * (ua * p00[c] + ub * p01[c]) + wb * (ua * p10[c] + ub * p11[c]) + 8) >> 4);
            o[3] = 255;
        }
    }
    return b->out;
}

const uint8_t *bloop_frame(BLoop *b, double t, int bounce, int *changed)
{
    if (changed) *changed = 0;
    if (!b || !b->ready || !b->n) return NULL;
    double L = b->len;
    if (t < 0) t = 0;
    double u;
    if (bounce && b->n > 1) {
        /* there and back over the pictures' own times, without showing the ends twice */
        double end = b->t[b->n - 1];
        double p = fmod(t, 2 * end);
        u = p <= end ? p : 2 * end - p;
    } else u = fmod(t, L);
    /* the newest picture at or before u */
    int lo = 0, hi = b->n - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (b->t[mid] <= u + 1e-6) lo = mid; else hi = mid - 1;
    }
    if (lo != b->shown) {
        b->shown = lo;
        if (changed) *changed = 1;
    }
    return b->px[lo];
}

void bloop_free(BLoop *b)
{
    if (!b) return;
    if (b->px) for (int i = 0; i < b->n; i++) free(b->px[i]);
    free(b->px);
    free(b->t);
    free(b->out);
    free(b);
}
