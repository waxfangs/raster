/* Plays clips through video.c and records through rec.c, without a screen.
 *   videotest clip... : saves stills, checks looping, times the decoding,
 *   then records 90 frames to /tmp/rt/rs_test.mp4 and plays that back. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../video.h"
#include "../rec.h"

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static void save(const uint8_t *px, const char *name)
{
    FILE *f = fopen(name, "wb");
    fprintf(f, "P6 640 480 255\n");
    for (int i = 0; i < 640 * 480; i++) fwrite(px + i * 4, 1, 3, f);
    fclose(f);
}

static int play(const char *path, const char *tag)
{
    char why[200] = "", d[200];
    Video *v = video_open(path, 640, 480, 0, why, sizeof(why));
    if (!v) { printf("%s: can't open: %s\n", path, why); return 0; }
    video_describe(v, d, sizeof(d));
    printf("%s: %s\n", path, d);
    const uint8_t *px = NULL;
    int got = 0;
    double t0 = now_s();
    /* every frame, as when recording */
    for (int i = 0; i < 150; i++) {
        if (video_frame(v, i / 30.0, 400, &px) && px) got++;
        if (i == 15 && px) { char n[300]; snprintf(n, sizeof(n), "/tmp/rt/v_%s.ppm", tag); save(px, n); }
    }
    double el = now_s() - t0;
    video_stats(v, d, sizeof(d));
    printf("  5 s of clip time in %.2f s, %d new frames, duration %.2f | %s\n", el, got, video_duration(v), d);
    video_close(v);
    return got > 0;
}

int main(int argc, char **argv)
{
    int ok = 1;
    for (int i = 1; i < argc; i++) { char tag[16]; snprintf(tag, sizeof(tag), "%d", i); ok &= play(argv[i], tag); }

    /* record a moving gradient, then play it back */
    char why[200] = "";
    Rec *r = rec_start("/tmp/rt/rs_test.mp4", 640, 480, 30, why, sizeof(why));
    if (!r) { printf("rec_start: %s\n", why); return 1; }
    static uint8_t px[640 * 480 * 4];
    double t0 = now_s();
    for (int f = 0; f < 90; f++) {
        for (int y = 0; y < 480; y++)
            for (int x = 0; x < 640; x++) {
                uint8_t *p = px + (y * 640 + x) * 4;
                p[0] = (uint8_t)(x + f * 4); p[1] = (uint8_t)(y / 2); p[2] = (uint8_t)(255 - x / 3); p[3] = 255;
            }
        if (!rec_push(r, px, 500)) printf("dropped %d\n", f);
    }
    int frames = rec_frames(r);
    int clean = rec_stop(r, &frames);
    printf("recorded 90 frames (%d written) in %.2f s, clean %d\n", frames, now_s() - t0, clean);
    ok &= frames == 90;
    ok &= clean && play("/tmp/rt/rs_test.mp4", "rec");
    printf(ok ? "ALL OK\n" : "PROBLEM\n");
    return !ok;
}
