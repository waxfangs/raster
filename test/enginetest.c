/* Runs the real engine shaders without a screen (Mesa, surfaceless EGL) on frames
 * from a file, and saves stills for each look so they can be checked by eye.
 *   enginetest frames.rgba nframes outdir */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include "../engine.h"
#include "../looks.h"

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

#define SOLO(P) p[PR_FEED].on = 0; p[P].on = 1
static void l_pat_mix(Proc *p) { SOLO(PR_PAT); p[PR_PAT].v[0] = 1; p[PR_PAT].x = .3f; p[PR_PAT].y = .7f; p[PR_PAT].v[2] = 3; p[PR_PAT].amt = 1; }
static void l_pat_bend(Proc *p) { SOLO(PR_PAT); p[PR_PAT].v[0] = 6; p[PR_PAT].v[1] = 1; p[PR_PAT].x = .35f; p[PR_PAT].amt = 1; }
static void l_geo_tile(Proc *p) { SOLO(PR_GEO); p[PR_GEO].v[0] = 2; p[PR_GEO].x = .56f; p[PR_GEO].v[2] = 1; }
static void l_geo_pix(Proc *p) { SOLO(PR_GEO); p[PR_GEO].v[1] = 4; p[PR_GEO].y = .62f; p[PR_GEO].x = .45f; p[PR_GEO].v[2] = 3; }
static void l_mir_half(Proc *p) { SOLO(PR_MIR); p[PR_MIR].v[0] = 0; }
static void l_mir_kal(Proc *p) { SOLO(PR_MIR); p[PR_MIR].v[0] = 5; p[PR_MIR].v[1] = 4; p[PR_MIR].x = .2f; p[PR_MIR].y = .6f; p[PR_MIR].v[2] = 1; }
static void l_key_echo(Proc *p) { SOLO(PR_KEY); p[PR_KEY].v[0] = 1; p[PR_KEY].v[1] = 0; p[PR_KEY].x = .45f; p[PR_KEY].v[2] = 4; p[PR_KEY].px = .4f; }
static void l_key_pat(Proc *p) { SOLO(PR_KEY); p[PR_KEY].v[0] = 1; p[PR_KEY].v[1] = 3; p[PR_PAT].v[0] = 3; p[PR_PAT].x = .25f; p[PR_PAT].y = .9f; p[PR_KEY].v[2] = 0; }
static void l_pat2_bend(Proc *p) { SOLO(PR_PAT); p[PR_PAT].v[0] = 0; p[PR_PAT].v[4] = 1; p[PR_PAT].v[5] = 5; p[PR_PAT].x = .35f; p[PR_PAT].y = .6f; p[PR_PAT].v[2] = 4; p[PR_PAT].amt = 1; }
static void l_pat2_blend(Proc *p) { SOLO(PR_PAT); p[PR_PAT].v[0] = 1; p[PR_PAT].v[4] = 2; p[PR_PAT].v[5] = 2; p[PR_PAT].v[6] = 1; p[PR_PAT].x = .3f; p[PR_PAT].y = .5f; p[PR_PAT].v[2] = 2; p[PR_PAT].amt = .8f; }
static void l_pat2_cross(Proc *p) { SOLO(PR_PAT); p[PR_PAT].v[0] = 0; p[PR_PAT].v[4] = 3; p[PR_PAT].v[5] = 1; p[PR_PAT].v[6] = 3; p[PR_PAT].x = .45f; p[PR_PAT].y = .7f; p[PR_PAT].v[2] = 4; p[PR_PAT].amt = 1; }
static void l_pat2_color(Proc *p) { SOLO(PR_PAT); p[PR_PAT].v[0] = 6; p[PR_PAT].v[4] = 1; p[PR_PAT].v[5] = 0; p[PR_PAT].v[6] = 2; p[PR_PAT].x = .25f; p[PR_PAT].y = .3f; p[PR_PAT].v[2] = 2; p[PR_PAT].amt = .7f; }
static void l_pat2_warp(Proc *p) { SOLO(PR_PAT); p[PR_PAT].v[0] = 1; p[PR_PAT].v[1] = 1; p[PR_PAT].v[4] = 1; p[PR_PAT].v[5] = 6; p[PR_PAT].v[6] = 1; p[PR_PAT].x = .3f; p[PR_PAT].amt = 1; }
static void l_key_pat2(Proc *p) { l_key_pat(p); p[PR_PAT].v[4] = 3; p[PR_PAT].v[5] = 1; p[PR_PAT].v[6] = 4; }
static void l_glt_sort(Proc *p) { SOLO(PR_GLT); p[PR_GLT].v[0] = 0; p[PR_GLT].x = .35f; p[PR_GLT].y = .9f; p[PR_GLT].v[2] = 2; }
static void l_glt_block(Proc *p) { SOLO(PR_GLT); p[PR_GLT].v[0] = 1; p[PR_GLT].x = .7f; p[PR_GLT].y = .3f; }
static void l_glt_mosh(Proc *p) { SOLO(PR_GLT); p[PR_GLT].v[0] = 2; p[PR_GLT].x = .9f; p[PR_GLT].y = .6f; }
static void l_glt_dither(Proc *p) { SOLO(PR_GLT); p[PR_GLT].v[0] = 3; p[PR_GLT].x = .1f; p[PR_GLT].y = .3f; p[PR_GLT].v[3] = 2; }
static void l_glt_half(Proc *p) { l_glt_block(p); p[PR_GLT].amt = .5f; }
static void l_scan_h(Proc *p) { SOLO(PR_SCAN); p[PR_SCAN].x = .5f; p[PR_SCAN].y = .35f; }
static void l_scan_grid(Proc *p) { SOLO(PR_SCAN); p[PR_SCAN].v[0] = 2; p[PR_SCAN].v[1] = 2; p[PR_SCAN].x = .3f; p[PR_SCAN].y = .2f; }
static void l_scan_rings(Proc *p) { SOLO(PR_SCAN); p[PR_SCAN].v[0] = 3; p[PR_SCAN].v[1] = 0; p[PR_SCAN].v[3] = 1; p[PR_SCAN].x = .4f; }
static void l_combo3(Proc *p) { l_mir_kal(p); p[PR_SCAN].on = 1; p[PR_SCAN].v[1] = 3; p[PR_SCAN].x = .4f; p[PR_SCAN].y = .5f; l_feed_tunnel(p); }
static void l_combo4(Proc *p) { l_geo_tile(p); p[PR_GLT].on = 1; p[PR_GLT].v[0] = 3; p[PR_GLT].v[3] = 1; p[PR_KEY].on = 1; p[PR_KEY].v[0] = 2; p[PR_KEY].v[1] = 4; p[PR_KEY].v[2] = 4; p[PR_PAT].v[0] = 1; }

/* 0.12 */
static void l_wve(Proc *p) { SOLO(PR_WEAVE); }
static void l_wve_turned(Proc *p) { SOLO(PR_WEAVE); p[PR_WEAVE].v[0] = 1; p[PR_WEAVE].v[1] = 2; p[PR_WEAVE].v[2] = 2; p[PR_WEAVE].x = .6f; p[PR_WEAVE].y = .2f; }
static void l_wve_neg(Proc *p) { SOLO(PR_WEAVE); p[PR_WEAVE].v[0] = 3; p[PR_WEAVE].v[1] = 4; p[PR_WEAVE].v[2] = 0; p[PR_WEAVE].x = .9f; p[PR_WEAVE].y = .55f; p[PR_WEAVE].px = .4f; }
static void l_ink(Proc *p) { SOLO(PR_INK); }
static void l_ink_hue(Proc *p) { SOLO(PR_INK); p[PR_INK].v[1] = 1; p[PR_INK].v[2] = 1; p[PR_INK].px = .6f; p[PR_INK].x = .8f; p[PR_INK].y = .85f; }
static void l_ink_edges(Proc *p) { SOLO(PR_INK); p[PR_INK].v[0] = 2; p[PR_INK].v[1] = 4; p[PR_INK].v[2] = 2; p[PR_INK].px = .9f; p[PR_INK].py = .5f; p[PR_INK].y = .9f; }
static void l_mlt(Proc *p) { SOLO(PR_MELT); }
static void l_mlt_drops(Proc *p) { SOLO(PR_MELT); p[PR_MELT].v[1] = 2; p[PR_MELT].x = .7f; p[PR_MELT].y = .95f; }
static void l_mlt_dark(Proc *p) { SOLO(PR_MELT); p[PR_MELT].v[0] = 1; p[PR_MELT].x = .6f; p[PR_MELT].y = .9f; p[PR_MELT].px = .25f; }
static void l_mlt_all(Proc *p) { SOLO(PR_MELT); p[PR_MELT].v[0] = 2; p[PR_MELT].v[1] = 1; p[PR_MELT].x = .5f; p[PR_MELT].y = .85f; }
static void wth(Proc *p, int m, int g) { SOLO(PR_WTH); p[PR_WTH].v[0] = m; p[PR_WTH].v[1] = g; p[PR_WTH].x = .95f; }
static void l_wth_fresco(Proc *p) { wth(p, 0, 1); }
static void l_wth_rust(Proc *p) { wth(p, 1, 1); }
static void l_wth_lichen(Proc *p) { wth(p, 2, 2); }
static void l_wth_frost(Proc *p) { wth(p, 3, 0); }
static void l_wth_ash(Proc *p) { wth(p, 4, 1); }
static void grw(Proc *p, int f, int s) { SOLO(PR_GROW); p[PR_GROW].v[0] = f; p[PR_GROW].v[1] = s; p[PR_GROW].x = 1; }
static void l_grw_coral(Proc *p) { grw(p, 0, 0); }
static void l_grw_spots(Proc *p) { grw(p, 1, 1); }
static void l_grw_maze(Proc *p) { grw(p, 2, 2); }
static void l_grw_worms(Proc *p) { grw(p, 3, 3); }
static void l_grw_holes(Proc *p) { grw(p, 4, 1); p[PR_GROW].v[2] = 1; }
static void l_new_mix1(Proc *p) { l_wve(p); p[PR_FEED].on = 1; p[PR_COLOR].on = 1; p[PR_COLOR].v[0] = 1; }
static void l_new_mix2(Proc *p) { l_ink_hue(p); p[PR_MIR].on = 1; }
static void l_new_mix3(Proc *p) { l_mlt(p); p[PR_GLT].on = 1; p[PR_GLT].v[0] = 2; p[PR_GROW].on = 1; p[PR_GROW].v[1] = 1; }
static void l_new_mix4(Proc *p) { l_wth_lichen(p); p[PR_SCAN].on = 1; p[PR_SCAN].v[3] = 2; p[PR_SCAN].amt = .5f; p[PR_WEAVE].on = 1; }
static void l_new_all(Proc *p) { for (int q = PR_TIME; q < PR_COUNT; q++) p[q].on = 1; }

static const Look LOOKS[] = {
    { "plain", l_plain }, { "feed_tunnel", l_feed_tunnel }, { "feed_blend", l_feed_blend }, { "feed_diff", l_feed_diff },
    { "time_sweep", l_time_sweep }, { "time_radial", l_time_radial }, { "time_bright", l_time_bright },
    { "bend_edges", l_bend_edges }, { "bend_bright", l_bend_bright }, { "bend_noise", l_bend_noise }, { "bend_color", l_bend_color },
    { "col_palette", l_col_palette }, { "col_solar", l_col_solar }, { "col_split", l_col_split },
    { "combo1", l_combo1 }, { "combo2", l_combo2 }, { "wobble", l_wobble },
    { "pat_mix", l_pat_mix }, { "pat_bend", l_pat_bend }, { "geo_tile", l_geo_tile }, { "geo_pix", l_geo_pix },
    { "mir_half", l_mir_half }, { "mir_kal", l_mir_kal }, { "key_echo", l_key_echo }, { "key_pat", l_key_pat },
    { "glt_sort", l_glt_sort }, { "glt_block", l_glt_block }, { "glt_mosh", l_glt_mosh }, { "glt_dither", l_glt_dither },
    { "glt_half", l_glt_half }, { "scan_h", l_scan_h }, { "scan_grid", l_scan_grid }, { "scan_rings", l_scan_rings },
    { "combo3", l_combo3 }, { "combo4", l_combo4 },
    { "pat2_bend", l_pat2_bend }, { "pat2_blend", l_pat2_blend }, { "pat2_cross", l_pat2_cross }, { "pat2_color", l_pat2_color },
    { "pat2_warp", l_pat2_warp }, { "key_pat2", l_key_pat2 },
    { "wve", l_wve }, { "wve_turned", l_wve_turned }, { "wve_neg", l_wve_neg },
    { "ink", l_ink }, { "ink_hue", l_ink_hue }, { "ink_edges", l_ink_edges },
    { "mlt", l_mlt }, { "mlt_drops", l_mlt_drops }, { "mlt_dark", l_mlt_dark }, { "mlt_all", l_mlt_all },
    { "wth_fresco", l_wth_fresco }, { "wth_rust", l_wth_rust }, { "wth_lichen", l_wth_lichen }, { "wth_frost", l_wth_frost }, { "wth_ash", l_wth_ash },
    { "grw_coral", l_grw_coral }, { "grw_spots", l_grw_spots }, { "grw_maze", l_grw_maze }, { "grw_worms", l_grw_worms }, { "grw_holes", l_grw_holes },
    { "new_mix1", l_new_mix1 }, { "new_mix2", l_new_mix2 }, { "new_mix3", l_new_mix3 }, { "new_mix4", l_new_mix4 }, { "new_all", l_new_all },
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
            if (i == n / 2 || i == n - 1 || (getenv("SAVEALL") && i % 10 == 9)) save(argv[3], LOOKS[L].name, i);
        }
        glFinish();
        printf("%-12s %.1f ms a frame (software)\n", LOOKS[L].name, (clock() - c0) * 1000.0 / CLOCKS_PER_SEC / n);
        /* the 0.12 effects must never leave the picture black */
        const char *nm = LOOKS[L].name;
        if (!strncmp(nm, "wve", 3) || !strncmp(nm, "ink", 3) || !strncmp(nm, "mlt", 3) || !strncmp(nm, "wth", 3) || !strncmp(nm, "grw", 3) || !strncmp(nm, "new_", 4)) {
            uint8_t s[PROBE_N], o[PROBE_N];
            long sum = 0;
            engine_probe(s, o);
            for (int i = 0; i < PROBE_N; i++) sum += o[i];
            if (sum < 12 * PROBE_N) { fprintf(stderr, "%s is black (%ld)\n", nm, sum / PROBE_N); return 1; }
        }
    }
    if (argc > 4) return 0;   /* just the one look */
    /* the looks that come with RASTER must never be black */
    for (int L = 0; L < LOOK_FACTORY; L++) {
        Proc pr[PR_COUNT];
        uint8_t s[PROBE_N], o[PROBE_N];
        long sum = 0;
        looks_get(L, pr);
        engine_clear_feedback();
        for (int i = 0; i < n; i++) { engine_source_rgba(frames + (size_t)W * H * 4 * i); engine_step(pr, i / 30.f, 1 / 30.f, 1, 0); }
        engine_probe(s, o);
        for (int i = 0; i < PROBE_N; i++) sum += o[i];
        char name[40]; snprintf(name, sizeof(name), "look_%02d", L);
        save(argv[3], name, n - 1);
        printf("look %-14s brightness %ld\n", looks_name(L), sum / PROBE_N);
        if (sum < 8 * PROBE_N) { fprintf(stderr, "this look is black\n"); return 1; }
    }
    /* KEY's B LOOP: clip B handed in at half size comes out full size, smoothly; a full-size
     * B (CLIP B) or an ECHO in between still works, and B LOOP comes back after them */
    {
        Proc pr[PR_COUNT];
        for (int p = 0; p < PR_COUNT; p++) { proc_default(p, &pr[p]); pr[p].on = 0; }
        pr[PR_KEY].on = 1;
        pr[PR_KEY].v[KEY_ROW_FROM] = KEY_FROM_LOOP;
        pr[PR_KEY].v[KEY_ROW_BY] = 4;      /* NONE: all of B */
        pr[PR_KEY].v[KEY_ROW_BLEND] = 0;   /* NORMAL */
        pr[PR_KEY].amt = 1; pr[PR_KEY].px = pr[PR_KEY].py = 0;
        uint8_t *half = malloc(W / 2 * H / 2 * 4), *full = malloc(W * H * 4), *out = malloc(W * H * 4);
        for (int i = 0; i < W / 2 * H / 2; i++) {
            int left = (i % (W / 2)) < W / 4;
            half[i * 4] = left ? 20 : 230; half[i * 4 + 1] = left ? 40 : 210; half[i * 4 + 2] = left ? 220 : 30; half[i * 4 + 3] = 255;
        }
        for (int i = 0; i < W * H; i++) { full[i * 4] = 220; full[i * 4 + 1] = 30; full[i * 4 + 2] = 30; full[i * 4 + 3] = 255; }
        int bad = 0;
        #define PX(x, y, c) out[((y) * W + (x)) * 4 + (c)]
        #define NEAR(x, y, r, g, b) (abs(PX(x, y, 0) - (r)) < 12 && abs(PX(x, y, 1) - (g)) < 12 && abs(PX(x, y, 2) - (b)) < 12)
        for (int round = 0; round < 2; round++) {
            if (!engine_source_b_half(half)) { fprintf(stderr, "B LOOP: no half-size texture\n"); return 1; }
            engine_source_rgba(frames); engine_step(pr, 0, 1 / 30.f, 0, 0); engine_read(out);
            if (!NEAR(100, 240, 20, 40, 220) || !NEAR(540, 240, 230, 210, 30)) { bad = 1; fprintf(stderr, "B LOOP %d: wrong colors (%d %d %d / %d %d %d)\n", round, PX(100, 240, 0), PX(100, 240, 1), PX(100, 240, 2), PX(540, 240, 0), PX(540, 240, 1), PX(540, 240, 2)); }
            int mid = PX(320, 240, 0);
            if (round == 0) printf("B LOOP edge: %d %d %d %d (smooth: between 20 and 230)\n", PX(318, 240, 0), PX(319, 240, 0), PX(320, 240, 0), PX(321, 240, 0));
            if (mid <= 20 || mid >= 230) { bad = 1; fprintf(stderr, "B LOOP: the edge isn't smooth\n"); }
            if (round == 0) save(argv[3], "key_bloop", 0);
            /* full size (CLIP B), then an echo, then back to B LOOP */
            pr[PR_KEY].v[KEY_ROW_FROM] = KEY_FROM_CLIPB;
            engine_source_b_rgba(full); engine_step(pr, 0, 1 / 30.f, 0, 0); engine_read(out);
            if (!NEAR(320, 240, 220, 30, 30)) { bad = 1; fprintf(stderr, "CLIP B after B LOOP: wrong (%d %d %d)\n", PX(320, 240, 0), PX(320, 240, 1), PX(320, 240, 2)); }
            pr[PR_KEY].v[KEY_ROW_FROM] = KEY_FROM_ECHO;
            engine_source_b_none(); engine_step(pr, 0, 1 / 30.f, 0, 0);
            pr[PR_KEY].v[KEY_ROW_FROM] = round ? KEY_FROM_LOOP : KEY_FROM_BOUNCE;
        }
        printf("B LOOP: %s\n", bad ? "FAILED" : "good");
        if (bad) return 1;
    }

    /* looks.cfg from before LAYER 2 (8 settings a line): PATTERN's wobble rows must land in
     * the wobble rows, not in LAYER 2; then save and load again in the new form */
    {
        char path[512];
        snprintf(path, sizeof(path), "%s/looks-old.cfg", argv[3]);
        FILE *f = fopen(path, "w");
        fprintf(f, "# RASTER looks 2\n");
        fprintf(f, "30 PAT 1 0.4000 0.5000 0.0000 0.0000 0.6000 6.0000 0.0000 2.0000 1.0000 2.0000 3.0000 1.0000 2.0000\n");
        fprintf(f, "30 FBK 1 0.5800 0.7500 0.0000 0.0000 0.9000 1.0000 0.4500 2.0000 3.0000 1.0000 0.0000 0.0000 0.0000\n");
        fclose(f);
        looks_load(path);
        Proc q[PR_COUNT];
        int bad = !looks_get(29, q);
        const ProcDef *d = &PROC_DEF[PR_PAT];
        const Proc *a = &q[PR_PAT];
        if (!bad && (a->v[0] != 6 || a->v[2] != 2 || a->v[3] != 1 || a->v[4] != 0 || a->v[5] != 1 || a->v[6] != 0
            || a->v[ROW_WOBBLE(d)] != 2 || a->v[ROW_WSHAPE(d)] != 3 || a->v[ROW_WMOVES(d)] != 1 || a->v[ROW_WFROM(d)] != 2
            || !a->on || q[PR_FEED].v[1] < .44f || q[PR_FEED].v[2] != 2)) bad = 1;
        q[PR_PAT].v[4] = 3; q[PR_PAT].v[5] = 4; q[PR_PAT].v[6] = 2;
        if (!bad && !looks_save(30, q, path)) bad = 1;
        looks_load(path);
        Proc r[PR_COUNT];
        if (!bad && (!looks_get(30, r) || r[PR_PAT].v[4] != 3 || r[PR_PAT].v[5] != 4 || r[PR_PAT].v[6] != 2
            || r[PR_PAT].v[ROW_WOBBLE(d)] != 2 || r[PR_PAT].v[ROW_WFROM(d)] != 2)) bad = 1;
        printf("looks.cfg (old and new): %s\n", bad ? "FAILED" : "good");
        if (bad) return 1;
    }
    return 0;
}
