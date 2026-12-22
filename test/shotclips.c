/* TEST ONLY: makes the clips for the screenshot test, and checks the recording it made.
 *   shotclips make FOLDER            two small drawn clips, saved with Raster's own recorder
 *   shotclips check FILE STILL.ppm   opens a video with Raster's own player, saves a still */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../rec.h"
#include "../video.h"

#define W 640
#define H 480
#define FRAMES 240             /* 8 seconds */
static uint8_t px[W * H * 4];

static void dot(int x, int y, int r, int g, int b)
{
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    uint8_t *p = px + (y * W + x) * 4;
    p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b; p[3] = 255;
}
static void box(int x0, int y0, int w, int h, int r, int g, int b)
{
    for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) dot(x, y, r, g, b);
}

/* a lighthouse that stands still, waves, and a red kite flying loops: something still for
 * WEATHER, something moving for INK and MELT, bright and dark parts, and plain colors */
static void harbor(int f)
{
    double t = f / 30.0, loop = 2 * M_PI * f / FRAMES;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        double s = y / 330.0;
        double hill = 290 + 26 * sin(x * .011) + 12 * sin(x * .031 + 1);
        double sea = 340 + 7 * sin(x * .035 + loop * 4) + 4 * sin(x * .09 - loop * 6);
        if (y > sea) { int foam = y < sea + 5, band = (int)(y + 5 * sin(x * .05 + loop * 4)) / 14 % 2;
            dot(x, y, foam ? 235 : 14 + band * 14, foam ? 245 : 74 + band * 26, foam ? 245 : 108 + band * 30); }
        else if (y > hill) dot(x, y, 46, 96 + (x / 24 + y / 12) % 2 * 14, 62);
        else dot(x, y, (int)(70 + 170 * s), (int)(140 + 60 * s), (int)(215 - 50 * s));
    }
    for (int y = 120; y < 345; y++) {             /* the lighthouse */
        int half = 24 + (y - 120) / 14, red = (y - 120) / 38 % 2;
        for (int x = 480 - half; x < 480 + half; x++) {
            int shade = (x - 480 + half) * 60 / (2 * half);
            dot(x, y, 238 - shade, red ? 62 - shade / 2 : 232 - shade, red ? 52 - shade / 2 : 222 - shade);
        }
    }
    box(446, 112, 68, 9, 40, 40, 46); box(462, 78, 36, 34, 255, 236, 150); box(456, 70, 48, 9, 190, 44, 40);
    box(470, 180, 18, 24, 50, 56, 70); box(468, 262, 22, 28, 50, 56, 70);
    double kx = 220 + 130 * cos(loop * 2), ky = 140 + 66 * sin(loop * 4);
    for (int i = 0; i < 150; i++) {               /* its tail */
        double a = i / 150.0, x = kx - 14 * a + 12 * sin(a * 12 - t * 7) * a, y = ky + 34 + 96 * a;
        box((int)x - 2, (int)y - 2, 4, 4, i / 15 % 2 ? 255 : 40, i / 15 % 2 ? 214 : 190, i / 15 % 2 ? 60 : 200);
    }
    for (int y = -36; y <= 36; y++) for (int x = -28; x <= 28; x++)
        if (abs(x) / 28.0 + abs(y) / 36.0 <= 1) { int q = (x > 0) ^ (y > 0); dot((int)kx + x, (int)ky + y, q ? 226 : 255, q ? 40 : 120, q ? 48 : 60); }
}

/* bright ribbons sliding past each other */
static void ribbons(int f)
{
    static const int c[5][3] = { { 240, 84, 70 }, { 250, 190, 60 }, { 40, 170, 160 }, { 70, 90, 200 }, { 236, 232, 220 } };
    double loop = 2 * M_PI * f / FRAMES;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        double v = (y + 46 * sin(x * .012 + loop * 2) + 20 * sin(x * .03 - loop * 4)) / 64 + 8;
        int i = (int)v; double e = v - i, l = .65 + .35 * sin(e * M_PI);
        const int *k = c[i % 5];
        dot(x, y, (int)(k[0] * l), (int)(k[1] * l), (int)(k[2] * l));
    }
}

static int make(const char *dir, const char *name, void (*draw)(int))
{
    char path[500], why[200] = "";
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    Rec *r = rec_start(path, W, H, 30, why, sizeof(why));
    if (!r) { printf("can't make %s: %s\n", path, why); return 0; }
    for (int f = 0; f < FRAMES; f++) { draw(f); if (!rec_push(r, px, 10000)) { printf("%s: lost a frame\n", path); return 0; } }
    int n = 0;
    return rec_stop(r, &n) && n == FRAMES;
}

static int check(const char *path, const char *still)
{
    char why[200] = "";
    Video *v = video_open(path, W, H, 0, why, sizeof(why));
    if (!v) { printf("can't open %s: %s\n", path, why); return 0; }
    double len = video_duration(v);
    const uint8_t *p = NULL;
    int got = 0, n = (int)(len * 30 + .5);
    FILE *f = NULL;
    for (int i = 0; i < n; i++) {
        if (video_frame(v, i / 30.0, 3000, &p) && p) got++;
        if (i == n / 2 && p && (f = fopen(still, "wb"))) {
            fprintf(f, "P6 %d %d 255\n", W, H);
            for (int k = 0; k < W * H; k++) fwrite(p + k * 4, 1, 3, f);
            fclose(f);
        }
    }
    printf("recording: %.2f seconds, %d of %d pictures play\n", len, got, n);
    int ok = f && got >= n - 1 && n > 30 && !video_failed(v);
    video_close(v);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "make"))
        return !(make(argv[2], "harbor.mp4", harbor)
              && make(argv[2], "ribbons with quite a long file name, like phones make (2026-12-22).mp4", ribbons));
    if (argc == 4 && !strcmp(argv[1], "check")) return !check(argv[2], argv[3]);
    printf("shotclips make FOLDER | shotclips check FILE STILL.ppm\n");
    return 2;
}
