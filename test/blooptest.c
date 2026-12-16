/* Checks bloop.c without a screen: filling, closing the loop, wrapping, bounce,
 * a clip shorter than the loop, memory, and how long a picture takes.
 *   cc -O2 -o blooptest test/blooptest.c bloop.c -lm && ./blooptest */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../bloop.h"

#define W 640
#define H 480
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

/* picture number k: flat gray k, so the picture shown says which one it is */
static void make(uint8_t *px, int k) { for (int i = 0; i < W * H; i++) { px[i*4] = px[i*4+1] = px[i*4+2] = (uint8_t)k; px[i*4+3] = 255; } }
static int which(const uint8_t *px) { return px[(H / 4 * (W / 2) + W / 4) * 4]; }   /* a half-size picture */

int main(void)
{
    uint8_t *px = malloc(W * H * 4);

    /* 1. a long clip at 30 fps, starting 7 s in: should stop at 4 s, 120 pictures */
    BLoop *b = bloop_new(W, H, BLOOP_SECONDS, BLOOP_MAX_FRAMES);
    CHECK(b, "bloop_new");
    int k, done = 0;
    for (k = 0; k < 200 && !done; k++) { make(px, k); done = bloop_add(b, px, 7.0 + k / 30.0); }
    CHECK(bloop_ready(b), "ready after 4 s");
    CHECK(bloop_frames(b) == 120, "120 pictures, got %d", bloop_frames(b));
    CHECK(bloop_length(b) > 3.99 && bloop_length(b) < 4.01, "length 4 s, got %.3f", bloop_length(b));
    int ch;
    const uint8_t *o = bloop_frame(b, 0, 0, &ch);
    CHECK(o && which(o) == 0 && ch, "t=0 shows picture 0 (changed)");
    o = bloop_frame(b, 0.01, 0, &ch);
    CHECK(which(o) == 0 && !ch, "same picture again: not changed");
    o = bloop_frame(b, 1.0, 0, &ch);
    CHECK(which(o) == 30 && ch, "t=1 shows 30, got %d", which(o));
    o = bloop_frame(b, 4.0 + 1.0, 0, &ch);
    CHECK(which(o) == 30, "wraps: t=5 shows 30, got %d", which(o));
    o = bloop_frame(b, 3.99, 0, &ch);
    CHECK(which(o) == 119, "end shows 119, got %d", which(o));
    /* bounce: there and back, no jump */
    int prev = -1, maxjump = 0;
    for (double t = 0; t < 12; t += 1 / 30.0) {
        o = bloop_frame(b, t, 1, &ch);
        int w = which(o);
        if (prev >= 0 && abs(w - prev) > maxjump) maxjump = abs(w - prev);
        prev = w;
    }
    CHECK(maxjump <= 2, "bounce never jumps (biggest step %d)", maxjump);
    o = bloop_frame(b, bloop_length(b) - 1 / 30.0 + 1.0, 1, &ch);   /* past the end: on the way back */
    CHECK(which(o) < 119 && which(o) > 80, "bounce comes back, got %d", which(o));

    /* speed: making one full-size picture */
    double t0 = now_s(); int n = 0;
    for (int i = 0; i < 300; i++) { bloop_frame(b, i / 30.0 + 0.001, 0, &ch); n += ch; }
    double ms = (now_s() - t0) * 1000 / (n ? n : 1);
    printf("picture from the loop: %.4f ms here (%d)\n", ms, n);
    t0 = now_s();
    for (int i = 0; i < 50; i++) bloop_full(b, bloop_frame(b, i / 30.0, 0, &ch));
    printf("made full size on the CPU (backup only): %.2f ms here\n", (now_s() - t0) * 20);
    /* adding a picture (only while filling) */
    BLoop *b2 = bloop_new(W, H, BLOOP_SECONDS, BLOOP_MAX_FRAMES);
    t0 = now_s();
    for (int i = 0; i < 100; i++) bloop_add(b2, px, i / 30.0);
    printf("adding a picture: %.2f ms here\n", (now_s() - t0) * 10);
    printf("memory for a full loop: %.1f MB\n", 120.0 * (W / 2) * (H / 2) * 4 / 1e6);
    bloop_free(b2);
    bloop_free(b);

    /* 2. a 1.5 s clip that loops: the loop is the whole clip */
    b = bloop_new(W, H, BLOOP_SECONDS, BLOOP_MAX_FRAMES);
    done = 0;
    for (k = 0; k < 200 && !done; k++) { make(px, k % 45); done = bloop_add(b, px, (k % 45) / 30.0); }
    CHECK(bloop_ready(b) && bloop_frames(b) == 45, "short clip: 45 pictures, got %d", bloop_frames(b));
    CHECK(bloop_length(b) > 1.49 && bloop_length(b) < 1.51, "short clip length 1.5, got %.3f", bloop_length(b));
    o = bloop_frame(b, 1.5 + 0.5, 0, &ch);
    CHECK(which(o) == 15, "short clip wraps, got %d", which(o));
    bloop_free(b);

    /* 3. the same picture handed in twice, and a 60 fps clip: capped at the most pictures */
    b = bloop_new(W, H, BLOOP_SECONDS, BLOOP_MAX_FRAMES);
    done = 0;
    for (k = 0; k < 1000 && !done; k++) { make(px, k & 255); bloop_add(b, px, (k / 2) / 60.0 * 0 + k / 120.0); done = bloop_ready(b); }
    CHECK(bloop_frames(b) == BLOOP_MAX_FRAMES, "capped at %d, got %d", BLOOP_MAX_FRAMES, bloop_frames(b));
    bloop_free(b);
    b = bloop_new(W, H, BLOOP_SECONDS, BLOOP_MAX_FRAMES);
    make(px, 9); bloop_add(b, px, 1.0); bloop_add(b, px, 1.0); bloop_add(b, px, 1.0 + 1 / 30.0);
    CHECK(bloop_frames(b) == 2, "a repeated picture isn't kept twice, got %d", bloop_frames(b));
    CHECK(!bloop_frame(b, 0, 0, &ch), "nothing handed out before it's ready");
    bloop_free(b);

    /* 4. smoothness: a sharp edge comes back as an edge, not blocks */
    b = bloop_new(W, H, 1, 10);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) { uint8_t v = x < W / 2 ? 0 : 200; uint8_t *p = px + (y * W + x) * 4; p[0] = p[1] = p[2] = v; p[3] = 255; }
    bloop_add(b, px, 0); bloop_add(b, px, 2);   /* second one ends it (past 1 s) */
    o = bloop_full(b, bloop_frame(b, 0, 0, &ch));
    CHECK(o[(10 * W + 100) * 4] == 0 && o[(10 * W + 500) * 4] == 200, "flat parts stay flat");
    CHECK(o[(0 * W + 0) * 4] == 0 && o[((H - 1) * W + W - 1) * 4] == 200, "corners are fine");
    CHECK(o[(10 * W + 319) * 4] > 0 && o[(10 * W + 319) * 4] < 200, "the edge is smooth, not a step");
    bloop_free(b);

    free(px);
    printf(fails ? "%d FAILED\n" : "all good\n", fails);
    return fails != 0;
}
