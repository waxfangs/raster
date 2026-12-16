/* Runs the real engine shaders without a screen (Mesa, surfaceless EGL) on frames
 * from a file, and saves stills for each look so they can be checked by eye.
 *   enginetest frames.rgba nframes outdir */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include "../engine.h"

typedef void *EGLDisplay, *EGLContext, *EGLConfig, *EGLSurface;
typedef int EGLint;
#define EGL_NONE 0x3038
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES2_BIT 4
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD

static void *(*egl_proc)(const char *);
static void *getproc(const char *n) { return egl_proc(n); }

#define W 640
#define H 480

static void save(const char *dir, const char *name, int frame)
{
    static uint8_t px[W * H * 4];
    engine_read(px);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s_%03d.ppm", dir, name, frame);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int i = 0; i < W * H; i++) fwrite(px + i * 4, 1, 3, f);
    fclose(f);
}

typedef struct { const char *name; void (*set)(Proc *); } Look;

static void l_plain(Proc *p) { p[PR_FEED].on = 0; }
static void l_feed_tunnel(Proc *p) { p[PR_FEED].on = 1; p[PR_FEED].v[0] = 1; p[PR_FEED].v[1] = .45f; p[PR_FEED].y = .8f; p[PR_FEED].x = .62f; p[PR_FEED].v[2] = 2; }
static void l_feed_blend(Proc *p) { p[PR_FEED].on = 1; p[PR_FEED].v[0] = 0; p[PR_FEED].amt = .9f; p[PR_FEED].y = .25f; p[PR_FEED].x = .5f; p[PR_FEED].px = .6f; p[PR_FEED].v[3] = 0; }
static void l_feed_diff(Proc *p) { p[PR_FEED].on = 1; p[PR_FEED].v[0] = 4; p[PR_FEED].amt = 1; p[PR_FEED].y = .7f; p[PR_FEED].x = .45f; p[PR_FEED].v[3] = 1; }
static void l_time_sweep(Proc *p) { p[PR_FEED].on = 0; p[PR_TIME].on = 1; p[PR_TIME].x = .9f; p[PR_TIME].v[0] = 0; }
static void l_time_radial(Proc *p) { p[PR_FEED].on = 0; p[PR_TIME].on = 1; p[PR_TIME].x = .9f; p[PR_TIME].v[0] = 2; p[PR_TIME].y = .3f; }
static void l_time_bright(Proc *p) { p[PR_FEED].on = 0; p[PR_TIME].on = 1; p[PR_TIME].x = 1; p[PR_TIME].v[0] = 3; p[PR_TIME].v[1] = 1; }
static void l_bend_edges(Proc *p) { p[PR_FEED].on = 0; p[PR_BEND].on = 1; p[PR_BEND].x = .7f; p[PR_BEND].y = .4f; p[PR_BEND].v[0] = 0; }
static void l_bend_bright(Proc *p) { p[PR_FEED].on = 0; p[PR_BEND].on = 1; p[PR_BEND].x = .55f; p[PR_BEND].y = .3f; p[PR_BEND].v[0] = 1; p[PR_BEND].px = .5f; }
static void l_bend_noise(Proc *p) { p[PR_FEED].on = 0; p[PR_BEND].on = 1; p[PR_BEND].x = .6f; p[PR_BEND].y = .25f; p[PR_BEND].v[0] = 3; p[PR_BEND].v[2] = 2; }
static void l_bend_color(Proc *p) { p[PR_FEED].on = 0; p[PR_BEND].on = 1; p[PR_BEND].x = .6f; p[PR_BEND].v[0] = 4; p[PR_BEND].v[1] = 1; }
static void l_col_palette(Proc *p) { p[PR_FEED].on = 0; p[PR_COLOR].on = 1; p[PR_COLOR].v[0] = 1; p[PR_COLOR].x = .1f; p[PR_COLOR].y = .5f; }
static void l_col_solar(Proc *p) { p[PR_FEED].on = 0; p[PR_COLOR].on = 1; p[PR_COLOR].v[0] = 3; p[PR_COLOR].x = .55f; p[PR_COLOR].y = .45f; }
static void l_col_split(Proc *p) { p[PR_FEED].on = 0; p[PR_COLOR].on = 1; p[PR_COLOR].v[0] = 4; p[PR_COLOR].x = .1f; p[PR_COLOR].y = .6f; }
static void l_combo1(Proc *p) { l_time_radial(p); l_feed_tunnel(p); p[PR_COLOR].on = 1; p[PR_COLOR].v[0] = 1; p[PR_COLOR].x = .6f; p[PR_COLOR].amt = .7f; }
static void l_combo2(Proc *p) { l_bend_noise(p); l_feed_blend(p); p[PR_FEED].v[2] = 3; p[PR_COLOR].on = 1; p[PR_COLOR].v[0] = 2; p[PR_COLOR].y = .2f; }
static void l_wobble(Proc *p) { l_feed_tunnel(p); p[PR_FEED].v[4] = 3; p[PR_FEED].v[5] = 0; }

static const Look LOOKS[] = {
    { "plain", l_plain }, { "feed_tunnel", l_feed_tunnel }, { "feed_blend", l_feed_blend }, { "feed_diff", l_feed_diff },
    { "time_sweep", l_time_sweep }, { "time_radial", l_time_radial }, { "time_bright", l_time_bright },
    { "bend_edges", l_bend_edges }, { "bend_bright", l_bend_bright }, { "bend_noise", l_bend_noise }, { "bend_color", l_bend_color },
    { "col_palette", l_col_palette }, { "col_solar", l_col_solar }, { "col_split", l_col_split },
    { "combo1", l_combo1 }, { "combo2", l_combo2 }, { "wobble", l_wobble },
};

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: enginetest frames.rgba|- n outdir [look]\n"); return 1; }
    int n = atoi(argv[2]);
    uint8_t *frames = malloc((size_t)W * H * 4 * n);
    if (!strcmp(argv[1], "-")) {   /* no clip: moving shapes, enough to run every shader */
        for (int i = 0; i < n; i++)
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    uint8_t *p = frames + ((size_t)W * H * i + (size_t)y * W + x) * 4;
                    int dx = x - 320 - i * 2, dy = y - 240;
                    int in = dx * dx + dy * dy < 9000;
                    p[0] = in ? 240 : (uint8_t)(x / 3); p[1] = in ? 170 : (uint8_t)(y / 2); p[2] = in ? 60 : 90; p[3] = 255;
                }
    } else {
        FILE *f = fopen(argv[1], "rb");
        if (!f || fread(frames, (size_t)W * H * 4, n, f) != (size_t)n) { fprintf(stderr, "can't read frames\n"); return 1; }
        fclose(f);
    }

    void *egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_GLOBAL);
    egl_proc = dlsym(egl, "eglGetProcAddress");
    EGLDisplay (*getdisp)(int, void *, const EGLint *) = egl_proc("eglGetPlatformDisplayEXT");
    int (*init)(EGLDisplay, EGLint *, EGLint *) = dlsym(egl, "eglInitialize");
    int (*bind)(int) = dlsym(egl, "eglBindAPI");
    int (*choose)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = dlsym(egl, "eglChooseConfig");
    EGLContext (*mkctx)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) = dlsym(egl, "eglCreateContext");
    int (*cur)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = dlsym(egl, "eglMakeCurrent");
    EGLDisplay d = getdisp(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    EGLint ma, mi;
    if (!d || !init(d, &ma, &mi)) { fprintf(stderr, "no EGL\n"); return 1; }
    bind(EGL_OPENGL_ES_API);
    EGLint ca[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
    EGLConfig cfg; EGLint nc;
    choose(d, ca, &cfg, 1, &nc);
    EGLint xa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ctx = mkctx(d, nc ? cfg : NULL, NULL, xa);
    if (!ctx || !cur(d, NULL, NULL, ctx)) { fprintf(stderr, "no context\n"); return 1; }
    const char *miss = gl_load(getproc);
    if (miss) { fprintf(stderr, "missing %s\n", miss); return 1; }
    printf("GL: %s / %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    if (!engine_init(W, H, 120)) { fprintf(stderr, "engine: %s\n", engine_error()); return 1; }
    printf("history: %d frames\n", engine_history());

    for (size_t L = 0; L < sizeof(LOOKS) / sizeof(LOOKS[0]); L++) {
        if (argc > 4 && strcmp(argv[4], LOOKS[L].name)) continue;
        Proc pr[PR_COUNT];
        for (int p = 0; p < PR_COUNT; p++) proc_default(p, &pr[p]);
        LOOKS[L].set(pr);
        engine_clear_feedback();
        clock_t c0 = clock();
        for (int i = 0; i < n; i++) {
            engine_source_rgba(frames + (size_t)W * H * 4 * i);
            engine_step(pr, i / 30.f, 1 / 30.f, 1, 0);
            if (i == n / 2 || i == n - 1) save(argv[3], LOOKS[L].name, i);
        }
        glFinish();
        printf("%-12s %.1f ms a frame (software)\n", LOOKS[L].name, (clock() - c0) * 1000.0 / CLOCKS_PER_SEC / n);
    }
    return 0;
}
