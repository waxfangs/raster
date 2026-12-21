/* RASTER - a video processor for the TrimUI Brick Pro.
 * Play clips from the SD card through a chain of processes, steer them with the
 * sticks, and RESAMPLE: record the result as a new clip that can be processed again.
 * KEY can bring in a second clip (B). Either can be a USB camera, live. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <time.h>
#include <pthread.h>
#include <dirent.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <sys/statvfs.h>
#include <SDL.h>
#include "glmini.h"
#include "engine.h"
#include "hud.h"
#include "video.h"
#include "rec.h"
#include "log.h"
#include "looks.h"
#include "battery.h"
#include "snap.h"
#include "bloop.h"
#include "cam.h"

#define VERSION "0.11.1"
#define PW 640              /* the processing size */
#define PH 480
#define FPS 30

enum { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_A, B_B, B_X, B_Y,
       B_L1, B_R1, B_L2, B_R2, B_START, B_SELECT, B_MENU, B_COUNT };
static const char *BNAME[B_COUNT] = { "up","down","left","right","a","b","x","y",
                                      "l1","r1","l2","r2","start","select","menu" };

static volatile int running = 1;
static int held[B_COUNT];
static double held_since[B_COUNT];
static int nintendo_labels = 1, flash_limit = 1;
static int raw_btn[B_COUNT];
static int raw_r3 = 10, raw_l2_axis = 2, raw_r2_axis = 5, raw_lx = 0, raw_ly = 1, raw_rx = 3, raw_ry = 4;
static float stick_lx, stick_ly, stick_rx, stick_ry;
static char clips_dir[256] = "clips", rec_dir[256] = "recordings", snap_dir[256] = "snapshots";

/* a pad SDL doesn't know: the setup SKIFF and GRAFT already made (pad.cfg) */
enum { SRC_NONE, SRC_BTN, SRC_HAT, SRC_AXIS };
typedef struct { int type, idx, val, base; } Src;
enum { P_LX = B_COUNT, P_LY, P_RX, P_RY, P_R3, P_L3, P_COUNT };
static const char *PNAME[P_COUNT] = { "up","down","left","right","a","b","x","y",
                                      "l1","r1","l2","r2","start","select","menu",
                                      "lx","ly","rx","ry","r3","l3" };
static Src pmap[P_COUNT];
static int pad_learned;

static Uint64 perf0;
static double clock_now(void) { return (double)(SDL_GetPerformanceCounter() - perf0) / (double)SDL_GetPerformanceFrequency(); }

/* ---------- what's going on ---------- */

static Proc pr[PR_COUNT];
static int sel = PR_FEED, menu_open, menu_row, hud_on = 1, frozen;
static int touched = PR_FEED;                 /* the process changed last (for the hints) */
static int start_used = 1, looks_open, look_row = 0, look_ask = -1, x_used, y_used = 1;
#define LOOKS_FILE "looks.cfg"
static char hint[128];                        /* why the picture is black or stuck */
static char toast[128];
static double toast_until;
static int toast_stays;

#define MAX_CLIPS 200
static char *clip[MAX_CLIPS + 1];             /* (+1: CAMERA) */
static int nclips, cur_clip = -1;
static Video *vid;
static double clip_t;
static char clip_desc[200];

static Rec *rec;
static char rec_name[64];
static double rec_t0, rec_owed;                /* owed: with the camera, frames the film is behind the clock */

/* clip B, for KEY: the next clip in the folder (or the same clip, half-way through) */
static Video *vidb;
static double clipb_t;
static int vidb_failed, vidb_got;
static char clipb_name[256];
static char b_pick[256];                      /* clip B chosen in CLIPS ("": the next one in the list) */
static BLoop *bl;                             /* B LOOP / B BOUNCE: clip B's first seconds, kept in memory */
static double bl_t;                           /* where in that loop */
static int bl_failed;                         /* no memory for it: clip B plays live instead */
static int browse, brow_row;                  /* the CLIPS screen */
static int slow_told;

/* a USB camera (cam.c): first in the list when one is plugged in, used like a clip */
static int cam_a, cam_a_got;                  /* it's the main picture; its first picture came */
static int camb;                              /* it's clip B, and KEY is using it */
static CamInfo cam;                           /* what cam.c says about it now */
static int cam_turned;                        /* CAM_MIRROR, CAM_FLIP */

/* every button the Brick sends, written to raster-log.txt, so missing buttons can be found */
static int input_logged;
#define INPUT_LOG_MAX 400
static int menu_unbound, select_used, quit_warned;

static void on_signal(int s) { (void)s; running = 0; }

static void say(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vsnprintf(toast, sizeof(toast), fmt, ap);
    va_end(ap);
    toast_until = clock_now() + 2.8;
    toast_stays = 0;
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

static void input_log(const char *fmt, ...)
{
    if (input_logged >= INPUT_LOG_MAX) return;
    char b[160];
    va_list ap; va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    nlog("input: %s", b);
    if (++input_logged == INPUT_LOG_MAX) nlog("input: (that's enough, no more input logged this time)");
}
static float frand(void) { return (float)rand() / (float)RAND_MAX; }

/* ---------- settings ---------- */

static void load_config(void)
{
    int def[B_COUNT] = { -1, -1, -1, -1, 1, 0, 3, 2, 4, 5, -1, -1, 7, 6, 8 };
    memcpy(raw_btn, def, sizeof(def));
    FILE *f = fopen("controls.cfg", "r");
    if (!f) return;
    char line[300];
    while (fgets(line, sizeof(line), f)) {
        char k[32], v[256];
        if (line[0] == '#' || sscanf(line, " %31[^= ] = %255[^\n]", k, v) != 2) continue;
        char *e = v + strlen(v);
        while (e > v && (e[-1] == ' ' || e[-1] == '\r')) *--e = 0;
        if (!strcmp(k, "labels")) nintendo_labels = !strncmp(v, "nintendo", 8);
        else if (!strcmp(k, "flash_limit")) flash_limit = atoi(v) != 0;
        else if (!strcmp(k, "clips_folder")) snprintf(clips_dir, sizeof(clips_dir), "%s", v);
        else if (!strcmp(k, "recordings_folder")) snprintf(rec_dir, sizeof(rec_dir), "%s", v);
        else if (!strcmp(k, "snapshots_folder")) snprintf(snap_dir, sizeof(snap_dir), "%s", v);
        else if (!strcmp(k, "raw_r3")) raw_r3 = atoi(v);
        else if (!strcmp(k, "raw_l2_axis")) raw_l2_axis = atoi(v);
        else if (!strcmp(k, "raw_r2_axis")) raw_r2_axis = atoi(v);
        else if (!strncmp(k, "raw_", 4))
            for (int i = 0; i < B_COUNT; i++) if (!strcmp(k + 4, BNAME[i])) raw_btn[i] = atoi(v);
    }
    fclose(f);
}

static void load_pad(void)
{
    FILE *f = fopen("pad.cfg", "r");
    if (!f) return;
    char line[128];
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        char name[16], type[8];
        int idx, val, base = 0;
        if (line[0] == '#' || sscanf(line, "%15s %7s %d %d %d", name, type, &idx, &val, &base) < 4) continue;
        for (int p = 0; p < P_COUNT; p++) {
            if (strcmp(name, PNAME[p])) continue;
            pmap[p].type = !strcmp(type, "btn") ? SRC_BTN : !strcmp(type, "hat") ? SRC_HAT : !strcmp(type, "axis") ? SRC_AXIS : SRC_NONE;
            pmap[p].idx = idx; pmap[p].val = val; pmap[p].base = base;
            n++;
        }
    }
    fclose(f);
    pad_learned = n > 0;
    nlog("pad.cfg: %d controls", n);
}

/* ---------- clips ---------- */

static int is_video(const char *n)
{
    const char *e = strrchr(n, '.');
    if (!e || n[0] == '.') return 0;
    static const char *ok[] = { ".mp4", ".mov", ".m4v", ".mkv", ".avi", ".webm", ".mpg", ".mpeg", ".3gp", NULL };
    for (int i = 0; ok[i]; i++) if (!strcasecmp(e, ok[i])) return 1;
    return 0;
}

/* names in the list: a recording's starts with REC_MARK, which says which folder it's in */
#define REC_MARK '\1'
static int is_rec(const char *n) { return n[0] == REC_MARK; }
#define CAM_CLIP "\2CAMERA"              /* the camera's name in the list: no file can be called that */
static int is_cam(const char *n) { return n[0] == CAM_CLIP[0]; }
static const char *nm(const char *n) { return is_rec(n) || is_cam(n) ? n + 1 : n; }       /* as shown on screen */
static void path_of(const char *n, char *out, int size) { snprintf(out, size, "%s/%s", is_rec(n) ? rec_dir : clips_dir, nm(n)); }

static int made_here(const char *n) { return !strncasecmp(n, "rs_", 3) && strlen(n) > 4 && !strcasecmp(n + strlen(n) - 4, ".mp4"); }

/* the camera, then your own videos, then RASTER's recordings, each from A to Z */
static int cmp_clip(const void *a, const void *b)
{
    int ca = is_cam(*(char *const *)a), cb = is_cam(*(char *const *)b);
    if (ca != cb) return cb - ca;
    int ra = is_rec(*(char *const *)a), rb = is_rec(*(char *const *)b);
    if (ra != rb) return ra - rb;
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

/* the first free rs_001.mp4, rs_002.mp4 ... in the recordings folder: 0 if there's none */
static int free_name(char *name, int name_n, char *path, int path_n)
{
    for (int n = 1; n < 10000; n++) {
        snprintf(name, name_n, "rs_%03d.mp4", n);
        snprintf(path, path_n, "%s/%s", rec_dir, name);
        if (access(path, F_OK) != 0) return 1;
    }
    return 0;
}

/* recordings from before they had a folder of their own: move them over (never over another file) */
static void move_old_recordings(void)
{
    if (!strcmp(clips_dir, rec_dir)) return;
    char *old[MAX_CLIPS];
    int n = 0, moved = 0;
    DIR *d = opendir(clips_dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && n < MAX_CLIPS) if (made_here(e->d_name)) old[n++] = strdup(e->d_name);
    closedir(d);
    qsort(old, n, sizeof(char *), cmp_clip);
    for (int i = 0; i < n; i++) {
        char from[600], to[600], name[64];
        snprintf(from, sizeof(from), "%s/%s", clips_dir, old[i]);
        snprintf(to, sizeof(to), "%s/%s", rec_dir, old[i]);
        int ok = access(to, F_OK) != 0 || free_name(name, sizeof(name), to, sizeof(to));
        if (ok && rename(from, to) == 0) { moved++; nlog("moved %s to %s", from, to); }
        free(old[i]);
    }
    if (moved) say("Moved %d recording%s to the recordings folder", moved, moved == 1 ? "" : "s");
}

static void scan_dir(const char *dir, int recs)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && nclips < MAX_CLIPS) {
        if (!is_video(e->d_name)) continue;
        char b[300];
        snprintf(b, sizeof(b), "%s%s", recs ? "\1" : "", e->d_name);
        if ((clip[nclips] = strdup(b))) nclips++;
    }
    closedir(d);
}

/* is the camera in the list? When it's plugged in, and as long as it's in use */
static int b_is_cam(void) { return is_cam(b_pick); }
static int cam_listed(void) { return cam.found || cam_a || b_is_cam(); }

static void scan_clips(void)
{
    char keep[300] = "";
    if (cur_clip >= 0 && cur_clip < nclips) snprintf(keep, sizeof(keep), "%s", clip[cur_clip]);
    for (int i = 0; i < nclips; i++) free(clip[i]);
    nclips = 0;
    mkdir(clips_dir, 0755);
    mkdir(rec_dir, 0755);
    move_old_recordings();
    scan_dir(clips_dir, 0);
    if (strcmp(clips_dir, rec_dir)) scan_dir(rec_dir, 1);
    if (cam_listed() && (clip[nclips] = strdup(CAM_CLIP))) nclips++;
    qsort(clip, nclips, sizeof(char *), cmp_clip);
    cur_clip = -1;
    for (int i = 0; i < nclips; i++) if (!strcmp(clip[i], keep)) cur_clip = i;
}

static void close_b(void)
{
    camb = 0;
    video_close(vidb);
    vidb = NULL;
    bloop_free(bl);
    bl = NULL;
    bl_failed = 0;
    engine_source_b_none();
}

/* KEY wants clip B: open the clip after the current one (or this one again, half-way in) */
static void open_b(void)
{
    if (vidb || vidb_failed || !nclips || cur_clip < 0) return;
    int k = (cur_clip + 1) % nclips;
    if (is_cam(clip[k])) k = (k + 1) % nclips;     /* the camera is only B when it's chosen */
    if (is_cam(clip[k])) return;
    for (int i = 0; i < nclips; i++) if (b_pick[0] && !strcmp(clip[i], b_pick)) k = i;
    char path[600], why[200] = "";
    vidb_got = 0;
    path_of(clip[k], path, sizeof(path));
    vidb = video_open(path, PW, PH, k == cur_clip, why, sizeof(why));
    if (!vidb) { vidb_failed = 1; nlog("clip B %s: can't play: %s", nm(clip[k]), why); say("Clip B can't play: %s", why); return; }
    snprintf(clipb_name, sizeof(clipb_name), "%s", nm(clip[k]));
    clipb_t = k == cur_clip ? video_duration(vidb) / 2 : 0;
    nlog("clip B: %s", nm(clip[k]));
}

/* opens clip k; if it can't, says why and leaves what was playing alone */
static int load_clip(int k)
{
    if (is_cam(clip[k])) {
        if (!cam.found) { say("Choose PC Camera on your camera"); return 0; }
        if (b_is_cam()) { b_pick[0] = 0; pr[PR_KEY].on = 0; }      /* it can't be mixed with itself */
        close_b();
        video_close(vid);
        vid = NULL;
        cam_a = 1;
        cam_a_got = 0;
        cur_clip = k;
        vidb_failed = toast_stays = 0;
        hint[0] = 0;
        if (sel == PR_CLIP) menu_open = 0;
        nlog("clip: the camera, %s", cam.name);
        return 1;
    }
    char path[600], why[200] = "";
    path_of(clip[k], path, sizeof(path));
    double t0 = clock_now();
    Video *v = video_open(path, PW, PH, 0, why, sizeof(why));
    if (!v) { nlog("clip %s: can't play: %s", nm(clip[k]), why); say("%.24s: %s", nm(clip[k]), why); return 0; }
    close_b();
    video_close(vid);
    vid = v;
    cam_a = 0;
    cur_clip = k;
    vidb_failed = slow_told = toast_stays = 0;
    hint[0] = 0;
    clip_t = 0;
    video_describe(vid, clip_desc, sizeof(clip_desc));
    nlog("clip %s: %s (opened in %.0f ms)", nm(clip[k]), clip_desc, (clock_now() - t0) * 1000);
    return 1;
}

/* L1/R1: the next one that plays */
static void open_clip(int i, int dir)
{
    for (int tries = 0; tries < nclips; tries++, i += dir) {
        int k = ((i % nclips) + nclips) % nclips;
        if (camb && is_cam(clip[k])) continue;         /* it's clip B now: going past it mustn't end the mix */
        if (load_clip(k)) return;
    }
}

/* ---------- the CLIPS screen ---------- */

/* what's known about each file, and a still of the chosen one: found on a thread of its
 * own, so the list never waits for a slow card or a big file */
#define TW 320
#define TH 240
typedef struct { char name[256]; VideoInfo v; long long bytes; } Info;
static Info *infos[MAX_CLIPS * 2];
static int ninfos;
static struct { pthread_t th; int busy, still; volatile int done, quit; char name[256], path[600]; VideoInfo v; long long bytes; int got; uint8_t px[TW * TH * 4]; } job;
static pthread_mutex_t job_mu = PTHREAD_MUTEX_INITIALIZER;
static char still_name[256];
static int still_ok;
static GLuint still_tex;
static double row_since;

static Info *info_for(const char *n)
{
    for (int i = 0; i < ninfos; i++) if (!strcmp(infos[i]->name, n)) return infos[i];
    return NULL;
}

static void *job_run(void *arg)
{
    (void)arg;
    struct stat sb;
    job.bytes = stat(job.path, &sb) == 0 ? (long long)sb.st_size : 0;
    int ok = video_probe(job.path, &job.v);
    job.got = 0;
    if (ok && job.still) {
        char why[100] = "";
        Video *v = video_open(job.path, TW, TH, 1, why, sizeof(why));   /* from the middle: the start is often black */
        for (int i = 0; v && i < 400 && !job.quit && !video_failed(v); i++) {
            const uint8_t *px = NULL;
            video_frame(v, 1e9, 0, &px);
            if (px) { memcpy(job.px, px, sizeof(job.px)); job.got = 1; break; }
            usleep(10000);
        }
        if (v && video_failed(v)) snprintf(job.v.why, sizeof(job.v.why), "Damaged: no picture in it");
        video_close(v);
        if (!v) snprintf(job.v.why, sizeof(job.v.why), "%s", why);
    }
    pthread_mutex_lock(&job_mu);
    job.done = 1;
    pthread_mutex_unlock(&job_mu);
    return NULL;
}

static void job_collect(int wait)
{
    if (!job.busy) return;
    pthread_mutex_lock(&job_mu);
    int done = job.done;
    pthread_mutex_unlock(&job_mu);
    if (!done && !wait) return;
    pthread_join(job.th, NULL);
    job.busy = 0;
    Info *f = info_for(job.name);
    if (!f && ninfos < MAX_CLIPS * 2 && (f = calloc(1, sizeof(Info)))) { infos[ninfos++] = f; snprintf(f->name, sizeof(f->name), "%s", job.name); }
    if (f) { f->v = job.v; f->bytes = job.bytes; }
    if (job.still) {
        snprintf(still_name, sizeof(still_name), "%s", job.name);
        still_ok = job.got;
        if (job.got) {
            glBindTexture(GL_TEXTURE_2D, still_tex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TW, TH, GL_RGBA, GL_UNSIGNED_BYTE, job.px);
        }
    }
}

static void job_start(const char *n, int still)
{
    job.done = job.quit = 0;
    job.still = still;
    snprintf(job.name, sizeof(job.name), "%s", n);
    path_of(n, job.path, sizeof(job.path));
    job.busy = pthread_create(&job.th, NULL, job_run, NULL) == 0;
}

/* CAMERA is the chosen row: its still is live, so you can see it works before you open it */
static void cam_preview(void)
{
    static uint8_t half[TW * TH * 4];
    const uint8_t *px;
    if (!cam_frame(&px)) return;
    for (int y = 0; y < TH; y++)
        for (int x = 0; x < TW; x++) {
            const uint8_t *p = px + ((size_t)y * 2 * PW + x * 2) * 4, *q = p + PW * 4;
            uint8_t *o = half + (y * TW + x) * 4;
            for (int c = 0; c < 4; c++) o[c] = (uint8_t)((p[c] + p[c + 4] + q[c] + q[c + 4] + 2) >> 2);
        }
    glBindTexture(GL_TEXTURE_2D, still_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TW, TH, GL_RGBA, GL_UNSIGNED_BYTE, half);
    snprintf(still_name, sizeof(still_name), "%s", CAM_CLIP);
    still_ok = 1;
}

/* the chosen clip's still first, then the other clips' details */
static void browse_tick(double now)
{
    if (job.busy && job.still && brow_row < nclips && strcmp(job.name, clip[brow_row])) job.quit = 1;
    job_collect(0);
    if (job.busy || !nclips) return;
    if (is_cam(clip[brow_row])) cam_preview();
    else if (strcmp(still_name, clip[brow_row])) {
        if (now - row_since > .2) job_start(clip[brow_row], 1);
        return;
    }
    if (ninfos < MAX_CLIPS * 2) for (int i = 0; i < nclips; i++) if (!is_cam(clip[i]) && !info_for(clip[i])) { job_start(clip[i], 0); return; }
}

static void browse_open(void)
{
    scan_clips();
    browse = 1;
    menu_open = looks_open = 0;
    brow_row = cur_clip >= 0 ? cur_clip : 0;
    row_since = clock_now();
    if (nclips) toast_stays = 0;
}

static void browse_close(void)
{
    start_used = select_used = x_used = y_used = 1;
    browse = 0;
    job.quit = 1;
    job_collect(1);                      /* the visuals get the whole chip */
}

static void browse_move(int by)
{
    if (!nclips) return;
    int to = brow_row + by;
    if (by == 1 || by == -1) to = (to + nclips) % nclips;
    brow_row = to < 0 ? 0 : to >= nclips ? nclips - 1 : to;
    row_since = clock_now();
}

/* X in CLIPS: delete a clip or recording from the card (press X twice, on the same one) */
static int del_ask = -1;
static double del_asked;

static void browse_delete(void)
{
    int i = brow_row, ask = del_ask;
    del_ask = -1;
    if (!nclips || i >= nclips) return;
    if (is_cam(clip[i])) { say("The camera can't be deleted"); return; }
    if ((vid || cam_a) && i == cur_clip) { say("It's playing: open another clip first"); return; }
    if (!strcmp(clip[i], b_pick)) { say("It's clip B: press Y on it first"); return; }
    if (ask != i || clock_now() - del_asked > 4) { del_ask = i; del_asked = clock_now(); say("Press X again to delete %.40s from the card", nm(clip[i])); return; }
    char path[600], name[256];
    path_of(clip[i], path, sizeof(path));
    snprintf(name, sizeof(name), "%s", nm(clip[i]));
    if (job.busy) { job.quit = 1; job_collect(1); }   /* not while it's being read */
    Info *gone = info_for(clip[i]);
    if (gone) gone->name[0] = 0;
    if (remove(path) != 0) { nlog("delete %s: %s", path, strerror(errno)); say("Couldn't delete it"); return; }
    nlog("deleted %s", path);
    if (!strcmp(still_name, clip[i])) still_name[0] = 0;
    scan_clips();
    if (brow_row >= nclips) brow_row = nclips ? nclips - 1 : 0;
    row_since = clock_now();
    say("Deleted %.50s", name);
}

static void browse_press(int b)
{
    if (b != B_X) del_ask = -1;
    switch (b) {
    case B_X: browse_delete(); break;
    case B_UP: browse_move(-1); break;
    case B_DOWN: browse_move(1); break;
    case B_LEFT: case B_L1: browse_move(-8); break;
    case B_RIGHT: case B_R1: browse_move(8); break;
    case B_A:
        if (!nclips) { browse_close(); say("No clips: here's a test picture"); break; }
        if ((vid || cam_a) && brow_row == cur_clip) { browse_close(); break; }
        if (load_clip(brow_row)) { frozen = 0; browse_close(); say("%.60s", nm(clip[cur_clip])); }
        break;
    case B_B:
        if (vid || cam_a) browse_close();
        else say(nclips ? "Choose a clip and press A" : "Put videos in Apps/RASTER/clips first");
        break;
    case B_Y:
        if (!nclips) break;
        if (is_cam(clip[brow_row])) {
            if (cam_a) { say("The camera is the main picture: choose a clip for B"); break; }
            close_b();
            vidb_failed = 0;
            if (b_is_cam()) { b_pick[0] = 0; pr[PR_KEY].on = 0; say("Clip B off"); break; }
            snprintf(b_pick, sizeof(b_pick), "%s", CAM_CLIP);
            pr[PR_KEY].v[KEY_ROW_FROM] = KEY_FROM_CLIPB;
            pr[PR_KEY].v[KEY_ROW_HOLD] = 0;
            pr[PR_KEY].on = 1;
            say("The camera is clip B: KEY mixes it in, live");
            break;
        }
        close_b();
        vidb_failed = 0;
        if (!strcmp(b_pick, clip[brow_row])) { b_pick[0] = 0; pr[PR_KEY].on = 0; say("Clip B off"); break; }
        snprintf(b_pick, sizeof(b_pick), "%s", clip[brow_row]);
        if ((int)pr[PR_KEY].v[KEY_ROW_FROM] != KEY_FROM_BOUNCE) pr[PR_KEY].v[KEY_ROW_FROM] = KEY_FROM_LOOP;
        pr[PR_KEY].v[KEY_ROW_HOLD] = 0;
        pr[PR_KEY].on = 1;
        say("Clip B chosen: KEY mixes in a loop of it");
        break;
    }
}

/* ---------- recording ---------- */

/* room left on the card, in MB (-1: can't tell) */
static long card_mb(void)
{
    struct statvfs v;
    if (statvfs(rec_dir, &v) != 0) return -1;
    return (long)((unsigned long long)v.f_bavail * v.f_frsize >> 20);
}

/* while recording, the screen shows only the picture (and a red dot): SELECT brings the rest up */
static int hud_before, clean_back;

static void rec_toggle(void)
{
    if (rec) {
        int frames = 0, dropped = rec_dropped(rec);
        int ok = rec_stop(rec, &frames);
        rec = NULL;
        hud_on |= hud_before;
        clean_back = 0;
        sync();                          /* make sure it's really on the card */
        nlog("recorded %s: %d frames, %d dropped, %s", rec_name, frames, dropped, ok ? "ok" : "PROBLEM");
        if (!frames) {                   /* stopped before anything was recorded: leave no empty file */
            char path[400]; snprintf(path, sizeof(path), "%s/%s", rec_dir, rec_name);
            remove(path);
            say(ok ? "Too short: nothing recorded" : "Card full or removed: nothing recorded");
        } else if (ok) say("Saved %s, %.1f s", rec_name, frames / (double)FPS);
        else say("Card full or removed: %s stops at %.1f s", rec_name, frames / (double)FPS);
        scan_clips();
        return;
    }
    mkdir(rec_dir, 0755);
    long mb = card_mb();
    if (mb >= 0 && mb < 40) { say("Can't record: only %ld MB left on the card", mb); nlog("can't record: %ld MB left", mb); return; }
    char path[400];
    if (!free_name(rec_name, sizeof(rec_name), path, sizeof(path))) { say("Can't record: the recordings folder is full"); return; }
    char why[200] = "";
    rec = rec_start(path, PW, PH, FPS, why, sizeof(why));
    if (!rec) { nlog("can't record: %s", why); say("Can't record: %s", why); return; }
    rec_t0 = clock_now();
    rec_owed = 0;
    nlog("recording %s", path);
    hud_before = hud_on;
    hud_on = menu_open = looks_open = clean_back = 0;
    toast[0] = 0;
}

/* ---------- the Brick's screen: click the left stick for brighter ---------- */

#define LCD_SET 0x102                    /* Allwinner's display driver: backlight, 0..255 */
#define LCD_GET 0x103
static int light, lcd_was = -1;          /* 0 normal, 1 bright, 2 brightest; the Brick's own backlight */

static int lcd(int cmd, int value)
{
    int fd = open("/dev/disp", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    unsigned long p[4] = { 0, (unsigned long)value, 0, 0 };
    int r = ioctl(fd, cmd, p);
    close(fd);
    return r;
}

static void put_number(const char *path, int n) { FILE *f = fopen(path, "w"); if (f) { fprintf(f, "%d\n", n); fclose(f); } }
static int get_number(const char *path) { int n = -1; FILE *f = fopen(path, "r"); if (f) { if (fscanf(f, "%d", &n) != 1) n = -1; fclose(f); } return n; }

static void light_apply(void)
{
    int known = lcd_was > 0 && lcd_was <= 255;
    if (known) lcd(LCD_SET, light ? 255 : lcd_was);
    /* when the backlight can't go up (or already was), the picture is lifted instead */
    engine_lift(light == 2 ? .75f : light == 1 && (!known || lcd_was > 230) ? .35f : 0);
}

static void light_start(void)
{
    int left = get_number(".light-was");             /* a run that didn't finish left it bright */
    lcd_was = left > 0 ? left : lcd(LCD_GET, 0);
    nlog("backlight: %d of 255", lcd_was);
    if (lcd_was > 0) put_number(".light-was", lcd_was);
    light = get_number("light.cfg");
    if (light < 0 || light > 2) light = 0;
    light_apply();
}

static void light_next(void)
{
    static const char *n[3] = { "Screen: normal", "Screen: bright", "Screen: brightest" };
    light = (light + 1) % 3;
    light_apply();
    put_number("light.cfg", light);
    say("%s", n[light]);
}

static void light_end(void)
{
    if (lcd_was > 0 && lcd_was <= 255) lcd(LCD_SET, lcd_was);
    remove(".light-was");
}

/* ---------- undo ---------- */

/* Every change is one step: a button press, or a stick or trigger moved and let go.
 * settled = the settings before the change being made now. */
#define UNDO_N 40
static Proc undo_buf[UNDO_N][PR_COUNT], settled[PR_COUNT];
static int undo_n;

static void undo_keep(void)
{
    if (!memcmp(settled, pr, sizeof(pr))) return;
    if (undo_n == UNDO_N) { memmove(undo_buf[0], undo_buf[1], sizeof(undo_buf[0]) * (UNDO_N - 1)); undo_n--; }
    memcpy(undo_buf[undo_n++], settled, sizeof(settled));
    memcpy(settled, pr, sizeof(pr));
}

static void undo(void)
{
    undo_keep();
    if (!undo_n) { say("Nothing left to undo"); return; }
    memcpy(pr, undo_buf[--undo_n], sizeof(pr));
    memcpy(settled, pr, sizeof(pr));
    hint[0] = 0;
    if (undo_n) say("Undone (%d more)", undo_n); else say("Undone (back to the start)");
}

/* ---------- MORPH: glide from where you are to a look ---------- */

/* In LOOKS, SELECT on a look starts it: A is the picture as it was, B is the look, and
 * the left stick slides from one to the other (and stays where you leave it, like a knob).
 * A process that's on in only one of them fades in or out by its AMT. */
static int morph_on;
static float morph_t;                         /* 0 = where you were, 1 = the look */
static Proc morph_a[PR_COUNT], morph_b[PR_COUNT];
static char morph_name[48];
static Proc line_was[PR_COUNT];               /* the clean recording screen's "what changed" (see change_line) */

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

static void morph_apply(void)
{
    float t = morph_t;
    for (int p = 0; p < PR_COUNT; p++) {
        const Proc *a = &morph_a[p], *b = &morph_b[p];
        const ProcDef *d = &PROC_DEF[p];
        Proc *o = &pr[p];
        if (a->on && b->on) {
            o->on = 1;
            o->x = lerpf(a->x, b->x, t);   o->y = lerpf(a->y, b->y, t);
            o->px = lerpf(a->px, b->px, t); o->py = lerpf(a->py, b->py, t);
            o->amt = lerpf(a->amt, b->amt, t);
            for (int r = 0; r < d->nrows; r++)
                o->v[r] = d->row[r].type == ROW_LEVEL ? lerpf(a->v[r], b->v[r], t) : (t < .5f ? a : b)->v[r];
        } else if (a->on || b->on) {        /* on in one only: fade it by its amount */
            const Proc *one = a->on ? a : b;
            float w = a->on ? 1 - t : t;
            *o = *one;
            o->amt = one->amt * w;
            o->on = w > .002f;
        } else *o = *(t < .5f ? a : b);
    }
}

static void morph_start(int look)
{
    Proc b[PR_COUNT];
    if (!looks_get(look, b)) { say("Empty: nothing to morph to"); return; }
    if (looks_is_factory(look) && !b[PR_CLIP].on) b[PR_CLIP] = pr[PR_CLIP];   /* as when a look is used: the clip keeps its speed */
    memcpy(morph_a, pr, sizeof(pr));
    memcpy(morph_b, b, sizeof(b));
    morph_t = 0;
    morph_on = 1;
    snprintf(morph_name, sizeof(morph_name), "%s", looks_name(look));
    looks_open = 0;
    hint[0] = 0;
    nlog("morph to: %s", morph_name);
    say("MORPH to %.24s: left stick slides. SELECT+B ends", morph_name);
}

static void morph_end(void)
{
    if (!morph_on) { say("No morph: hold X, pick a look, press SELECT"); return; }
    morph_on = 0;
    say("Morph ended at %.0f%% of %.24s", morph_t * 100, morph_name);
}

/* ---------- LOOP: learn your stick moves, then play them back ---------- */

/* SELECT+A: learn (every step, the sticks' settings are noted), SELECT+A: loop them,
 * SELECT+A: stop. Only what moved while learning is played back. The end glides back
 * into the start, so the loop has no jump. Grab a setting it's moving and it's yours again. */
static float beat;                       /* TAP: seconds a beat; 0: never tapped */
#define LOOP_MAX (20 * FPS)
#define LOOP_EASE .4
enum { KN_X, KN_Y, KN_PX, KN_PY, KN_AMT, KN_N };
enum { LOOP_OFF, LOOP_LEARN, LOOP_PLAY };
static float loop_k[LOOP_MAX][PR_COUNT][KN_N], loop_m[LOOP_MAX];
static unsigned char loop_mask[PR_COUNT][KN_N], loop_mask_m;
static int loop_state, loop_n;
static double loop_pos;

static float *knob(Proc *p, int k)
{
    switch (k) { case KN_X: return &p->x; case KN_Y: return &p->y; case KN_PX: return &p->px; case KN_PY: return &p->py; }
    return &p->amt;
}

static void loop_play(void)
{
    int moved = 0;
    memset(loop_mask, 0, sizeof(loop_mask));
    loop_mask_m = 0;
    if (loop_n >= FPS / 2) {
        for (int p = 0; p < PR_COUNT; p++)
            for (int k = 0; k < KN_N; k++) {
                float lo = 1e9f, hi = -1e9f;
                for (int i = 0; i < loop_n; i++) { float v = loop_k[i][p][k]; if (v < lo) lo = v; if (v > hi) hi = v; }
                if (hi - lo > .004f) { loop_mask[p][k] = 1; moved++; }
            }
        float lo = 1e9f, hi = -1e9f;
        for (int i = 0; i < loop_n; i++) { float v = loop_m[i]; if (v < lo) lo = v; if (v > hi) hi = v; }
        if (lo >= 0 && hi - lo > .004f) { loop_mask_m = 1; moved++; }
    }
    if (!moved) { loop_state = LOOP_OFF; say(loop_n < FPS / 2 ? "Too short: nothing to loop" : "Nothing moved: no loop"); return; }
    if (beat > 0) {                          /* tapped: whole beats, so it stays on the beat */
        int per = (int)(beat * FPS + .5f), beats = per > 0 ? loop_n / per : 0;
        if (beats >= 1) loop_n = beats * per;
    }
    loop_state = LOOP_PLAY;
    loop_pos = 0;
    nlog("loop: %.1f s, %d settings", loop_n / (double)FPS, moved);
    say("LOOP: %.1f s of your moves. SELECT+A stops", loop_n / (double)FPS);
}

static void loop_press(void)
{
    if (loop_state == LOOP_OFF) {
        loop_state = LOOP_LEARN;
        loop_n = 0;
        say("LEARNING: move the sticks. SELECT+A to loop (20 s max)");
    } else if (loop_state == LOOP_LEARN) loop_play();
    else { loop_state = LOOP_OFF; say("Loop stopped: everything stays where it is"); }
}

/* you moved a setting the loop was moving: it's yours again */
static void loop_take(int p, int k)
{
    if (loop_state != LOOP_PLAY) return;
    if (k < 0) loop_mask_m = 0; else loop_mask[p][k] = 0;
    int left = loop_mask_m;
    for (int q = 0; q < PR_COUNT; q++) for (int j = 0; j < KN_N; j++) left += loop_mask[q][j];
    if (!left) { loop_state = LOOP_OFF; say("Loop off: you took over every move"); }
}

/* once a step (1/30 s of the clip), so a loop plays the same in a recording as live */
static void loop_tick(double sdt)
{
    if (loop_state == LOOP_LEARN) {
        for (int p = 0; p < PR_COUNT; p++) for (int k = 0; k < KN_N; k++) loop_k[loop_n][p][k] = *knob(&pr[p], k);
        loop_m[loop_n] = morph_on ? morph_t : -1;
        if (++loop_n == LOOP_MAX) loop_play();
        return;
    }
    if (loop_state != LOOP_PLAY) return;
    double len = loop_n / (double)FPS, ease = len > 4 * LOOP_EASE ? LOOP_EASE : len / 4;
    loop_pos = fmod(loop_pos + sdt, len);
    double f = loop_pos * FPS;
    int i = (int)f;
    if (i >= loop_n) i = loop_n - 1;
    int j = (i + 1) % loop_n;
    float fr = (float)(f - i), w = 0;
    if (loop_pos > len - ease) { w = (float)((loop_pos - (len - ease)) / ease); w = w * w * (3 - 2 * w); }
    if (loop_mask_m && morph_on) {
        morph_t = clampf(lerpf(lerpf(loop_m[i], loop_m[j], fr), loop_m[0], w), 0, 1);
        morph_apply();
    }
    for (int p = 0; p < PR_COUNT; p++)
        for (int k = 0; k < KN_N; k++) {
            if (!loop_mask[p][k]) continue;
            float v = lerpf(lerpf(loop_k[i][p][k], loop_k[j][p][k], fr), loop_k[0][p][k], w);
            *knob(&pr[p], k) = v;
            if (!(loop_mask_m && morph_on)) { *knob(&settled[p], k) = v; *knob(&line_was[p], k) = v; }
        }
    /* the loop's moves aren't changes of yours: not for undo, not for the clean screen's line */
    if (loop_mask_m && morph_on) { memcpy(settled, pr, sizeof(pr)); memcpy(line_was, pr, sizeof(pr)); }
}

/* ---------- TAP: SELECT + R1, a beat. WOBBLE TAP follows it, and a LOOP learned
 * afterwards is cut to whole beats so it stays on the beat. ---------- */
static double tap_last, tap_gap[4];
static int tap_n;

static void tap(void)
{
    double now = clock_now(), g = now - tap_last;
    tap_last = now;
    if (g > 3 || g < .15) { tap_n = 0; engine_tap(0); say(beat > 0 ? "TAP: on the beat. Keep tapping for a new speed" : "TAP: tap again, in time"); return; }
    for (int i = 3; i > 0; i--) tap_gap[i] = tap_gap[i - 1];
    tap_gap[0] = g;
    if (tap_n < 4) tap_n++;
    double sum = 0;
    for (int i = 0; i < tap_n; i++) sum += tap_gap[i];
    beat = (float)(sum / tap_n);
    engine_tap(beat);
    say("TAP: %.0f a minute (WOBBLE: TAP follows it)", 60 / beat);
    nlog("tap: %.1f bpm", 60 / beat);
}

/* ---------- SNAPSHOT: the picture as a PNG ---------- */

/* R3 (click the right stick) or SELECT+X. Saved on a thread of its own, so the picture
 * (and a recording) never waits for the card. */
static int snap_want;
static struct { pthread_t th; int busy, ok; volatile int done; uint8_t *px; char path[600], name[64]; } snapjob;
static pthread_mutex_t snap_mu = PTHREAD_MUTEX_INITIALIZER;

static void *snap_run(void *arg)
{
    (void)arg;
    int ok = snap_png(snapjob.path, snapjob.px, PW, PH);
    pthread_mutex_lock(&snap_mu);
    snapjob.ok = ok;
    snapjob.done = 1;
    pthread_mutex_unlock(&snap_mu);
    return NULL;
}

static void snap_collect(int wait)
{
    if (!snapjob.busy) return;
    pthread_mutex_lock(&snap_mu);
    int done = snapjob.done;
    pthread_mutex_unlock(&snap_mu);
    if (!done && !wait) return;
    pthread_join(snapjob.th, NULL);
    snapjob.busy = 0;
    free(snapjob.px);
    snapjob.px = NULL;
    nlog("snapshot %s: %s", snapjob.path, snapjob.ok ? "ok" : "PROBLEM");
    if (snapjob.ok) say("Snapshot: %s/%s", snap_dir, snapjob.name);
    else say("Couldn't save the snapshot: card full or removed?");
}

static void snap_take(const uint8_t *rgba)
{
    snap_want = 0;
    if (snapjob.busy) { say("Still saving the last snapshot"); return; }
    mkdir(snap_dir, 0755);
    struct statvfs v;
    if (statvfs(snap_dir, &v) == 0 && ((unsigned long long)v.f_bavail * v.f_frsize >> 20) < 5) { say("Can't snapshot: the card is full"); return; }
    int n = 1;
    for (; n < 10000; n++) {
        snprintf(snapjob.name, sizeof(snapjob.name), "snap_%03d.png", n);
        snprintf(snapjob.path, sizeof(snapjob.path), "%s/%s", snap_dir, snapjob.name);
        if (access(snapjob.path, F_OK) != 0) break;
    }
    if (n == 10000) { say("Can't snapshot: the snapshots folder is full"); return; }
    if (!(snapjob.px = malloc((size_t)PW * PH * 4))) { say("Can't snapshot: not enough memory"); return; }
    memcpy(snapjob.px, rgba, (size_t)PW * PH * 4);
    snapjob.done = 0;
    if (pthread_create(&snapjob.th, NULL, snap_run, NULL)) { free(snapjob.px); snapjob.px = NULL; say("Couldn't save the snapshot"); return; }
    snapjob.busy = 1;
}

static void snap_press(void) { if (!browse) snap_want = 1; }

/* ---------- SURPRISE: a whole new set-up at once ---------- */

/* SELECT+Y. Two to four processes, random modes and settings, kept in ranges that leave
 * the picture visible (the flash limiter still applies). The clip's speed is left alone,
 * and KEY stays out (it needs clip B). Hold Y undoes it. During a MORPH it becomes the
 * look the left stick slides toward. */
static float frange(float a, float b) { return a + (b - a) * frand(); }

static void surprise_into(Proc out[PR_COUNT])
{
    static const int pick[] = { PR_TIME, PR_PAT, PR_GEO, PR_MIR, PR_BEND, PR_GLT, PR_FEED, PR_SCAN, PR_COLOR };
    const int np = (int)(sizeof(pick) / sizeof(pick[0]));
    int chosen[PR_COUNT] = { 0 }, want = 2 + rand() % 3;
    while (want > 0) { int q = pick[rand() % np]; if (!chosen[q]) { chosen[q] = 1; want--; } }
    for (int p = 0; p < PR_COUNT; p++) {
        if (p == PR_CLIP) continue;
        Proc *o = &out[p];
        proc_default(p, o);
        if (!chosen[p]) { o->on = 0; continue; }
        const ProcDef *d = &PROC_DEF[p];
        o->on = 1;
        o->x = frange(.15f, .85f); o->y = frange(.15f, .85f);
        o->px = frange(-.3f, .3f); o->py = frange(-.3f, .3f);
        o->amt = frange(.55f, p == PR_FEED ? .85f : 1);
        for (int r = 0; r < ROW_WOBBLE(d); r++) {
            if (d->row[r].type == ROW_LEVEL) { o->v[r] = frange(.2f, .8f); continue; }
            int c = rand() % d->row[r].n;
            if (p == PR_PAT && r == 1 && c == 2) c = 0;                         /* not MATTE ONLY: that shows nothing */
            if (p == PR_GEO && !strcmp(d->row[r].label, "EDGES") && c == 3) c = 0;   /* no black edges */
            o->v[r] = (float)c;
        }
        if (frand() < .4f) {             /* sometimes it moves by itself: slow or medium, smooth or drifting */
            o->v[ROW_WOBBLE(d)] = (float)(1 + rand() % 2);
            o->v[ROW_WSHAPE(d)] = rand() % 2 ? 3 : 0;
            o->v[ROW_WMOVES(d)] = (float)(rand() % 4);
            o->v[ROW_WFROM(d)] = (float)(rand() % 3);
        }
    }
}

static void surprise(void)
{
    undo_keep();
    if (morph_on) {
        surprise_into(morph_b);
        morph_b[PR_CLIP] = morph_a[PR_CLIP];
        snprintf(morph_name, sizeof(morph_name), "SURPRISE");
        morph_apply();
        say("Morphing toward a surprise: push the left stick");
        return;
    }
    if (loop_state == LOOP_PLAY) loop_state = LOOP_OFF;
    surprise_into(pr);
    hint[0] = 0;
    char b[96] = "Surprise:";
    for (int p = 0; p < PR_COUNT; p++)
        if (pr[p].on && p != PR_CLIP && strlen(b) + 5 < sizeof(b)) { strcat(b, " "); strcat(b, PROC_DEF[p].code); }
    nlog("%s", b);
    say("%s  (hold Y: undo, LOOKS Y: keep)", b);
}

/* ---------- the camera ---------- */

/* SELECT + left/right: mirror, SELECT + up/down: flip. Remembered for next time. */
static void cam_turn_by(int bit)
{
    cam_turned ^= bit;
    cam_turn(cam_turned);
    put_number("camera.cfg", cam_turned);
    say("Camera %s: %s%s", bit == CAM_MIRROR ? "mirror" : "flip", cam_turned & bit ? "on" : "off", frozen ? " (shows when you go live)" : "");
}

/* what's wrong with the camera, when RASTER is using it (NULL: nothing) */
static const char *cam_trouble(void)
{
    if (!(cam_a || camb) || cam.live) return NULL;
    if (!cam.found) return cam.drive ? "Camera shows its files: choose PC Camera on it" : "Camera unplugged: plug it in, choose PC Camera";
    return cam.failed ? "No picture from the camera: unplug it, try again" : "Camera starting...";
}

/* once a screen: what's plugged in, whether RASTER wants it, and its place in CLIPS */
static void cam_tick(double now)
{
    int had = cam.found, used = cam_a || camb;
    static int lost;
    cam_info(&cam);
    if (cam.found && !had && !used && !browse) say("Camera found: it's in CLIPS (hold START)");
    if (used && had && !cam.found) lost = 1;
    if (lost && (cam.live || !used)) { lost = 0; if (used) say("The camera is live again"); }
    int listed = nclips > 0 && is_cam(clip[0]);
    if (cam_listed() != listed) {                  /* it goes in at the top, or out: the rest moves along */
        int by = listed ? -1 : 1;
        if (listed) { free(clip[0]); memmove(clip, clip + 1, (size_t)(nclips - 1) * sizeof(*clip)); }
        else {
            char *c = strdup(CAM_CLIP);
            if (!c) return;
            memmove(clip + 1, clip, (size_t)nclips * sizeof(*clip));
            clip[0] = c;
        }
        if (cur_clip >= 0) cur_clip += by;
        if (nclips + by > 0 && nclips > 0) brow_row = brow_row + by < 0 ? 0 : brow_row + by;
        else brow_row = 0;
        nclips += by;
        if (browse) row_since = now;
    }
    int looking = browse && nclips && is_cam(clip[brow_row]) && now - row_since > .2;
    cam_want(cam_a || camb || looking, rec != NULL);
}

/* ---------- buttons ---------- */

/* CLIP's settings are for files: live video has one speed and one direction */
static int clip_is_live(void)
{
    if (!cam_a || sel != PR_CLIP) return 0;
    say("Live camera: no speed or reverse");
    return 1;
}

static void change_row(int dir)
{
    const ProcDef *d = &PROC_DEF[sel];
    const Row *r = &d->row[menu_row];
    float *v = &pr[sel].v[menu_row];
    if (r->type == ROW_LEVEL) *v = clampf(roundf((*v + dir * .05f) * 20) / 20, 0, 1);
    else *v = (float)((((int)*v + dir) % r->n + r->n) % r->n);
}

static void open_looks(void)
{
    looks_open = !looks_open; menu_open = 0; look_ask = -1;
    if (looks_open) { if (rec && !hud_on) clean_back = 1; hud_on = 1; }
}

static void open_menu(void)
{
    if (!menu_open && !looks_open && clip_is_live()) return;
    menu_open = !menu_open; looks_open = 0;
    if (menu_open) { if (rec && !hud_on) clean_back = 1; hud_on = 1; }           /* never a list you can't see */
    if (menu_row >= PROC_DEF[sel].nrows) menu_row = 0;
}

/* a small random change, never a wreck */
static void nudge(void)
{
    if (clip_is_live()) return;
    undo_keep();
    Proc *p = &pr[sel];
    touched = sel;
    p->x = clampf(p->x + (frand() - .5f) * .24f, 0, 1);
    p->y = clampf(p->y + (frand() - .5f) * .24f, 0, 1);
    p->px = clampf(p->px + (frand() - .5f) * .3f, -1, 1);
    p->py = clampf(p->py + (frand() - .5f) * .3f, -1, 1);
    p->on = 1;
    for (int k = KN_X; k <= KN_PY; k++) loop_take(sel, k);
}

static void press(int b)
{
    if (b < 0) return;
    held[b] = 1;
    held_since[b] = clock_now();
    undo_keep();
    if (browse) { browse_press(b); return; }
    if (held[B_SELECT] && b != B_SELECT) {        /* SELECT + a button */
        switch (b) {
        case B_A: select_used = 1; loop_press(); return;
        case B_B: select_used = 1; morph_end(); return;
        case B_X: select_used = x_used = 1; snap_press(); return;
        case B_Y: select_used = y_used = 1; surprise(); return;
        case B_R1: select_used = 1; tap(); return;
        }
        if (cam_a || camb) switch (b) {            /* the camera: mirror, flip */
        case B_LEFT: case B_RIGHT: select_used = 1; cam_turn_by(CAM_MIRROR); return;
        case B_UP: case B_DOWN: select_used = 1; cam_turn_by(CAM_FLIP); return;
        }
    }
    const ProcDef *d = &PROC_DEF[sel];
    if (looks_open) {
        int n = looks_count(), ask = look_ask;
        look_ask = -1;
        switch (b) {
        case B_UP: look_row = (look_row + n - 1) % n; return;
        case B_DOWN: look_row = (look_row + 1) % n; return;
        case B_LEFT: look_row = (look_row + n - 10) % n; return;
        case B_RIGHT: look_row = (look_row + 10) % n; return;
        case B_L1: look_row = 0; return;
        case B_R1: { int e = 0; while (e < n && looks_used(e)) e++; look_row = e < n ? e : n - 1; return; }   /* the first empty place */
        case B_A:
            if (looks_used(look_row)) {
                Proc clip_now = pr[PR_CLIP];
                int orig = looks_is_factory(look_row);
                looks_get(look_row, pr);
                morph_on = 0;
                if (loop_state == LOOP_PLAY) loop_state = LOOP_OFF;   /* it would pull the look's settings back */
                /* trying looks on a slow or backwards clip: it stays that way, unless the look has its own */
                if (orig && !pr[PR_CLIP].on) pr[PR_CLIP] = clip_now;
                say("%s", looks_name(look_row)); hint[0] = 0; nlog("look: %s", looks_name(look_row));
            }
            else say("Empty: press Y to save this look here");
            return;
        case B_Y:
            if (looks_used(look_row) && ask != look_row) { look_ask = look_row; say("Press Y again to replace look %d", look_row + 1); return; }
            if (looks_save(look_row, pr, LOOKS_FILE)) say("Saved as look %d", look_row + 1);
            else say("Couldn't write to the card");
            return;
        case B_START:
            start_used = 1;
            if (look_row >= LOOK_FACTORY) say("Only looks 1-%d have an original", LOOK_FACTORY);
            else if (looks_is_factory(look_row)) say("Look %d is already the original", look_row + 1);
            else if (ask != 1000 + look_row) { look_ask = 1000 + look_row; say("Press START again for the original of look %d", look_row + 1); }
            else if (looks_restore(look_row, LOOKS_FILE)) say("Look %d is the original again", look_row + 1);
            else say("Couldn't write to the card");
            return;
        case B_B: looks_open = 0; return;
        case B_X: looks_open = 0; x_used = 1; return;
        case B_SELECT:
            select_used = 1;
            if (looks_used(look_row)) { if (loop_state == LOOP_PLAY) loop_state = LOOP_OFF; morph_start(look_row); }
            else say("Empty: nothing to morph to");
            return;
        }
    }
    if (b == B_UP || b == B_DOWN || b == B_A || b == B_Y || (menu_open && (b == B_LEFT || b == B_RIGHT))) touched = sel;
    if (menu_open) {
        switch (b) {
        case B_UP: menu_row = (menu_row + d->nrows - 1) % d->nrows; return;
        case B_DOWN: menu_row = (menu_row + 1) % d->nrows; return;
        case B_LEFT: change_row(-1); return;
        case B_RIGHT: change_row(1); return;
        case B_B: menu_open = 0; return;
        }
    }
    if ((b == B_UP || b == B_DOWN || b == B_A || b == B_B) && clip_is_live()) return;
    switch (b) {
    case B_LEFT: sel = (sel + PR_COUNT - 1) % PR_COUNT; menu_row = 0; break;
    case B_RIGHT: sel = (sel + 1) % PR_COUNT; menu_row = 0; break;
    case B_UP: case B_DOWN: {        /* quick: change the process's main mode */
        const Row *r = &d->row[0];
        pr[sel].v[0] = (float)((((int)pr[sel].v[0] + (b == B_DOWN ? 1 : -1)) % r->n + r->n) % r->n);
        if (!pr[sel].on) pr[sel].on = 1;
        say("%s: %s", d->name, r->choice[(int)pr[sel].v[0]]);
    } break;
    case B_A: pr[sel].on = !pr[sel].on; break;
    case B_B: { int on = pr[sel].on; proc_default(sel, &pr[sel]); pr[sel].on = on; for (int k = 0; k < KN_N; k++) loop_take(sel, k); say("%s reset", d->name); } break;
    case B_X: x_used = 0; break;               /* tap: freeze; hold: looks (see hands) */
    case B_Y: y_used = 0; break;               /* tap: nudge; hold: undo (see hands) */
    case B_L1: if (nclips) open_clip(cur_clip - 1, -1); break;
    case B_R1: if (nclips) open_clip(cur_clip + 1, 1); break;
    case B_START: start_used = 0; break;       /* tap: record; hold: CLIPS (see hands) */
    case B_SELECT: select_used = 0; break;     /* tap: hide the text; hold: settings (see hands) */
    }
}

static void release(int b)
{
    if (b < 0) return;
    if (browse) {
        if ((b == B_L2 || b == B_R2) && quit_warned) { quit_warned = 0; toast[0] = 0; }
        held[b] = 0;
        return;
    }
    if (b == B_START && held[b] && !start_used) rec_toggle();
    if (b == B_MENU && held[b]) {
        if (clock_now() - held_since[b] < 1.2) open_menu();
    }
    if (b == B_Y && held[b] && !y_used) nudge();
    if (b == B_Y) y_used = 1;
    if (b == B_X && held[b] && !x_used) { frozen = !frozen; say(frozen ? "Frozen (the processes keep running)" : cam_a ? "Live" : "Playing"); }
    if (b == B_SELECT && held[b] && !select_used) { hud_on = !hud_on; clean_back = 0; if (!hud_on) menu_open = looks_open = 0; }
    if ((b == B_L2 || b == B_R2) && quit_warned) { quit_warned = 0; toast[0] = 0; }
    held[b] = 0;
}

static int swap_label(int b)
{
    if (!nintendo_labels) return b;
    switch (b) { case B_A: return B_B; case B_B: return B_A; case B_X: return B_Y; case B_Y: return B_X; }
    return b;
}

static int key_to_btn(SDL_Keycode k)
{
    switch (k) {
    case SDLK_UP: return B_UP;   case SDLK_DOWN: return B_DOWN;
    case SDLK_LEFT: return B_LEFT; case SDLK_RIGHT: return B_RIGHT;
    case SDLK_z: return B_A; case SDLK_x: return B_B; case SDLK_a: return B_X; case SDLK_s: return B_Y;
    case SDLK_q: return B_L1; case SDLK_w: return B_R1; case SDLK_1: return B_L2; case SDLK_2: return B_R2;
    case SDLK_RETURN: return B_START; case SDLK_BACKSPACE: return B_SELECT; case SDLK_m: return B_MENU;
    case SDLK_MENU: case SDLK_HOME: case SDLK_AC_HOME: return B_MENU;
    case SDLK_ESCAPE: running = 0; return -1;
    }
    return -1;
}

static int cbutton_to_btn(int cb)
{
    switch (cb) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return B_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return B_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return B_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return B_RIGHT;
    case SDL_CONTROLLER_BUTTON_A: return swap_label(B_A);
    case SDL_CONTROLLER_BUTTON_B: return swap_label(B_B);
    case SDL_CONTROLLER_BUTTON_X: return swap_label(B_X);
    case SDL_CONTROLLER_BUTTON_Y: return swap_label(B_Y);
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return B_L1;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return B_R1;
    case SDL_CONTROLLER_BUTTON_START: return B_START;
    case SDL_CONTROLLER_BUTTON_BACK: return B_SELECT;
    case SDL_CONTROLLER_BUTTON_GUIDE: return B_MENU;
    }
    return -1;
}


/* MENU through a mapped pad: if the mapping has no guide button, use joystick button
 * raw_menu instead, but only if the mapping doesn't already use that button for something */
static int pad_menu_unbound(SDL_GameController *pad)
{
    if (SDL_GameControllerGetBindForButton(pad, SDL_CONTROLLER_BUTTON_GUIDE).bindType != SDL_CONTROLLER_BINDTYPE_NONE) return 0;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; b++) {
        SDL_GameControllerButtonBind bb = SDL_GameControllerGetBindForButton(pad, (SDL_GameControllerButton)b);
        if (bb.bindType == SDL_CONTROLLER_BINDTYPE_BUTTON && bb.value.button == raw_btn[B_MENU]) return 0;
    }
    return 1;
}

static void trigger(int b, int value)
{
    if (value > 16000 && !held[b]) press(b);
    else if (value < 8000 && held[b]) release(b);
}

static void pad_raw_event(const SDL_Event *e)
{
    if ((e->type == SDL_JOYBUTTONDOWN || e->type == SDL_JOYBUTTONUP) && pmap[B_MENU].type == SRC_NONE
        && e->jbutton.button == raw_btn[B_MENU]) {
        if (e->type == SDL_JOYBUTTONDOWN) press(B_MENU); else release(B_MENU);
    }
    if (e->type == SDL_JOYBUTTONDOWN && pmap[P_R3].type == SRC_NONE && e->jbutton.button == raw_r3) {
        int taken = 0;                   /* pad.cfg has no right stick click: raw_r3, if nothing else uses it */
        for (int p = 0; p < P_COUNT; p++) if (pmap[p].type == SRC_BTN && pmap[p].idx == raw_r3) taken = 1;
        if (!taken) snap_press();
    }
    for (int p = 0; p < P_COUNT; p++) {
        const Src *m = &pmap[p];
        if (e->type == SDL_JOYBUTTONDOWN || e->type == SDL_JOYBUTTONUP) {
            if (m->type != SRC_BTN || m->idx != e->jbutton.button) continue;
            int down = e->type == SDL_JOYBUTTONDOWN;
            if (p < B_COUNT) { if (down) press(p); else release(p); }
            else if (p == P_L3 && down) light_next();
            else if (p == P_R3 && down) snap_press();
        } else if (e->type == SDL_JOYHATMOTION) {
            if (m->type != SRC_HAT || m->idx != e->jhat.hat || p >= B_COUNT) continue;
            int on = (e->jhat.value & m->val) != 0;
            if (on && !held[p]) press(p);
            else if (!on && held[p]) release(p);
        } else if (e->type == SDL_JOYAXISMOTION) {
            if (m->type != SRC_AXIS || m->idx != e->jaxis.axis) continue;
            float v = clampf((float)(e->jaxis.value - m->base) * (float)m->val / 32767.f, -1, 1);
            if (p == P_LX) stick_lx = v;
            else if (p == P_LY) stick_ly = v;
            else if (p == P_RX) stick_rx = v;
            else if (p == P_RY) stick_ry = v;
            else if (p < B_COUNT) {
                if (v > .5f && !held[p]) press(p);
                else if (v < .25f && held[p]) release(p);
            }
        }
    }
}

static float shape_stick(float v)
{
    const float dz = .16f;
    float a = fabsf(v);
    if (a < dz) return 0;
    float o = (a - dz) / (1 - dz);
    o = o > 1 ? 1 : o;
    return copysignf(o * o, v);   /* fine near the middle, fast at the edge */
}

/* the sticks and triggers move the selected process's settings: like turning knobs, they stay where you leave them */
static void hands(float dt)
{
    Proc *p = &pr[sel], behind = *p;
    float rx = shape_stick(stick_rx), ry = shape_stick(stick_ry), lx = shape_stick(stick_lx), ly = shape_stick(stick_ly);
    int morphed = 0;
    if (morph_on && !browse && (lx || ly)) {       /* MORPH: the left stick slides between the two */
        morphed = 1;
        if (lx) {
            morph_t = clampf(morph_t + lx * .35f * dt, 0, 1);
            morph_apply();
            loop_take(0, -1);
        }
        lx = ly = 0;
        touched = sel;
    }
    if (rx || ry || lx || ly) {
        p->x = clampf(p->x + rx * .45f * dt, 0, 1);
        p->y = clampf(p->y - ry * .45f * dt, 0, 1);
        p->px = clampf(p->px + lx * .6f * dt, -1, 1);
        p->py = clampf(p->py - ly * .6f * dt, -1, 1);
        if (!browse) {
            if (rx) loop_take(sel, KN_X);
            if (ry) loop_take(sel, KN_Y);
            if (lx) loop_take(sel, KN_PX);
            if (ly) loop_take(sel, KN_PY);
        }
    }
    if (rx || ry || lx || ly || held[B_L2] || held[B_R2]) touched = sel;
    if (held[B_L2]) p->amt = clampf(p->amt - .6f * dt, 0, 1);
    if (held[B_R2]) p->amt = clampf(p->amt + .6f * dt, 0, 1);
    if ((held[B_L2] || held[B_R2]) && !browse && !(held[B_L2] && held[B_R2])) loop_take(sel, KN_AMT);
    if (browse || (cam_a && sel == PR_CLIP)) *p = behind;             /* nothing moves behind the CLIPS screen */
    /* menu rows repeat when held */
    static double next_rep;
    double now = clock_now();
    int dirb = held[B_LEFT] ? B_LEFT : held[B_RIGHT] ? B_RIGHT : held[B_UP] ? B_UP : held[B_DOWN] ? B_DOWN : -1;
    if (menu_open && dirb >= 0 && now - held_since[dirb] > .4 && now > next_rep) {
        next_rep = now + .08;
        if (dirb == B_LEFT) change_row(-1);
        else if (dirb == B_RIGHT) change_row(1);
        else if (dirb == B_UP) menu_row = (menu_row + PROC_DEF[sel].nrows - 1) % PROC_DEF[sel].nrows;
        else menu_row = (menu_row + 1) % PROC_DEF[sel].nrows;
    }
    if (looks_open && (dirb == B_UP || dirb == B_DOWN) && now - held_since[dirb] > .4 && now > next_rep) {
        next_rep = now + .1;
        look_row = (look_row + looks_count() + (dirb == B_UP ? -1 : 1)) % looks_count();
    }
    static double undo_next;
    if (!browse && !looks_open && !held[B_SELECT] && held[B_Y] && now - held_since[B_Y] > .6 && (!y_used || now > undo_next)) {   /* hold Y: undo, and again */
        y_used = 1;
        undo_next = now + .7;
        undo();
    }
    /* a stick or trigger let go: that was one change */
    static double moved;
    if (rx || ry || lx || ly || morphed || held[B_L2] || held[B_R2]) moved = now;
    if (!browse && now - moved > .3) undo_keep();
    if (held[B_MENU] && now - held_since[B_MENU] > 1.6) running = 0;   /* hold MENU to leave */
    if (browse && (dirb == B_UP || dirb == B_DOWN) && now - held_since[dirb] > .4 && now > next_rep) {
        next_rep = now + .09;
        browse_move(dirb == B_UP ? -1 : 1);
    }
    if (!browse && held[B_START] && !start_used && now - held_since[B_START] > .6) {   /* hold START: CLIPS */
        start_used = 1;
        if (rec) say("Recording: tap START to stop first");
        else browse_open();
    }
    if (!browse && held[B_SELECT] && !select_used && now - held_since[B_SELECT] > 1.0) {   /* hold SELECT: settings */
        select_used = 1;
        open_menu();
    }
    if (!browse && held[B_X] && !x_used && now - held_since[B_X] > .6) { x_used = 1; open_looks(); }   /* hold X: looks */
    if (held[B_L2] && held[B_R2]) {                                     /* hold L2 + R2 to leave */
        double since = held_since[B_L2] > held_since[B_R2] ? held_since[B_L2] : held_since[B_R2];
        if (now - since > 1.5) running = 0;
        else if (now - since > .3 && !quit_warned) {
            quit_warned = 1;
            snprintf(toast, sizeof(toast), "Keep holding L2 + R2 to quit");
            toast_until = now + 2; toast_stays = 0;
        }
    }
}

/* ---------- black or stuck? say why ---------- */

static const Proc *blame(int *which)
{
    if (pr[touched].on && touched != PR_CLIP) { *which = touched; return &pr[touched]; }
    for (int p = PR_COUNT - 1; p > PR_CLIP; p--) if (pr[p].on) { *which = p; return &pr[p]; }
    return NULL;
}

/* looks at the picture now and then (a few points): nobody should have to guess why it went black */
static void check_picture(double now)
{
    static double next;
    static uint8_t src0[PROBE_N], out0[PROBE_N];
    static int black, stuck, dark;
    if (vid && video_failed(vid)) { snprintf(hint, sizeof(hint), "This clip is damaged. L1/R1: another clip"); return; }
    static int cam_said;
    static double starting;
    const char *ct = cam_trouble();
    if (!ct) starting = now;
    if (ct && (!cam.found || cam.failed || now - starting > 1)) { snprintf(hint, sizeof(hint), "%s", ct); cam_said = 1; return; }
    if (cam_said) cam_said = hint[0] = 0;
    if (now < next) return;
    next = now + .7;
    uint8_t src[PROBE_N], out[PROBE_N];
    engine_probe(src, out);
    int sl = 0, ol = 0, sd = 0, od = 0, smin = 255, smax = 0, omin = 255, omax = 0;
    for (int i = 0; i < PROBE_N; i++) { sl += src[i]; ol += out[i]; sd += abs(src[i] - src0[i]); od += abs(out[i] - out0[i]);
        if (src[i] < smin) smin = src[i];
        if (src[i] > smax) smax = src[i];
        if (out[i] < omin) omin = out[i];
        if (out[i] > omax) omax = out[i]; }
    memcpy(src0, src, sizeof(src)); memcpy(out0, out, sizeof(out));
    int src_dark = sl < 4 * PROBE_N, out_dark = ol < 3 * PROBE_N;
    dark = src_dark && out_dark ? dark + 1 : 0;
    int blank = !out_dark && omax - omin < 4 && smax - smin > 20;      /* one flat color */
    black = (out_dark && !src_dark) || blank ? black + 1 : 0;
    stuck = !frozen && !out_dark && sd > 3 * PROBE_N && od < PROBE_N / 4 ? stuck + 1 : 0;
    int p = 0;
    hint[0] = 0;
    if (black >= 2 && blame(&p)) snprintf(hint, sizeof(hint), "%s because of %s: choose %s, press B", blank ? "Blank" : "Black", PROC_DEF[p].name, PROC_DEF[p].code);
    else if (stuck >= 3 && blame(&p)) snprintf(hint, sizeof(hint), "%s hides the clip: choose %s, hold L2", PROC_DEF[p].name, PROC_DEF[p].code);
    else if (dark >= 4) snprintf(hint, sizeof(hint), cam_a ? "The camera's picture is black: is it covered?" : vid ? "The clip itself is black here" : "Nothing to show yet");
}

/* ---------- the screen ---------- */

/* the battery, looked at every 30 s: "84%", "84% +" while charging; batt_low under 15% */
static int batt_low;
static int batt_text(double now, char *b, int n)
{
    static double at = -100;
    static int pc = -1, ch;
    if (now - at > 30) { at = now; battery_read(&pc, &ch); }
    if (pc < 0) return 0;
    batt_low = pc < 15 && !ch;
    snprintf(b, n, ch ? "%d%% +" : "%d%%", pc);
    return 1;
}

/* shortens text to fit in w (in 768-high units), with .. at the end */
static void fit(char *b, float size, float w)
{
    int n = (int)(w / (hud_text_w(size * 10, "M") / 10));
    if (n < 3) n = 3;
    if ((int)strlen(b) > n) { b[n] = 0; b[n - 1] = b[n - 2] = '.'; }
}

static float txt(float k, float x, float y, float s, uint32_t c, const char *str) { return hud_text(x * k, y * k, s * k, c, str) / k; }

static void draw_browse(int sw, int sh, double now)
{
    float k = sh / 768.f, W = sw / k;
    char b[300];
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, sw, sh);
    glClearColor(.035f, .035f, .04f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    hud_begin(sw, sh);
#define R(x, y, w, h, c) hud_rect((x) * k, (y) * k, (w) * k, (h) * k, c)
#define T(x, y, s, c, str) txt(k, x, y, s, c, str)
    R(0, 0, W, 58, C_PANEL); R(0, 58, W, 1, C_LINE);
    T(24, 13, 30, C_AMBER, "CLIPS");
    float hx = W - 24;
    if (batt_text(now, b, sizeof(b))) { hx -= hud_text_w(20 * k, b) / k; T(hx, 19, 20, batt_low ? C_RED : C_DIM, b); hx -= 32; }
    if (nclips) { snprintf(b, sizeof(b), "%d of %d", brow_row + 1, nclips); T(hx - hud_text_w(20 * k, b) / k, 19, 20, C_DIM, b); }
    float lx = 24, lw = W - 24 - 420, sx = W - 24 - 360, sy = 84;
    if (!nclips) {
        T(lx, 100, 26, C_TEXT, "No videos yet");
        T(lx, 150, 20, C_DIM, "Copy MP4 or MOV files into Apps/RASTER/clips on the SD card.");
        T(lx, 182, 20, C_DIM, "720p or 1080p at 30 fps works best.");
    }
    /* lines: the camera, a heading before your videos and one before the recordings */
    int cm = nclips && is_cam(clip[0]);
    int first_rec = nclips;
    for (int i = nclips - 1; i >= 0; i--) if (is_rec(clip[i])) first_rec = i;
    int h1 = first_rec > cm, h2 = first_rec < nclips, lines = nclips + h1 + h2, vis = 15;
#define LINE_OF(i) ((i) < cm ? (i) : (i) + h1 + ((i) >= first_rec && h2 ? 1 : 0))
    if (!h1 && h2) lines = nclips + 1;
    int top = nclips ? LINE_OF(brow_row) - vis / 2 : 0;
    if (top > lines - vis) top = lines - vis;
    if (top < 0) top = 0;
    const float rh = 40;
#define AT(l) (74 + ((l) - top) * rh)
#define SEEN(l) ((l) >= top && (l) < top + vis)
    if (nclips && h1 && SEEN(cm)) T(lx, AT(cm) + 10, 16, C_DIM, "MY VIDEOS");
    if (nclips && h2 && SEEN(LINE_OF(first_rec) - 1)) T(lx, AT(LINE_OF(first_rec) - 1) + 10, 16, C_DIM, "RECORDINGS");
    for (int i = 0; i < nclips; i++) {
        int l = LINE_OF(i), s = i == brow_row;
        if (!SEEN(l)) continue;
        float y = AT(l);
        const Info *f = info_for(clip[i]);
        int bad = f && f->v.why[0];
        if (s) { R(lx - 8, y, lw + 16, rh - 2, 0xffb02e30u); R(lx - 8, y, 4, rh - 2, C_AMBER); }
        float room = lw - 16 - 90;
        int live = is_cam(clip[i]);
        int isa = (vid || cam_a) && i == cur_clip, isb = !strcmp(clip[i], b_pick);
        if (isa) { R(lx + 8, y + 7, 24, 24, C_TEAL); T(lx + 13.5f, y + 7, 22, 0x0b0b0cff, "A"); }
        if (isb) { float x = lx + 8 + (isa ? 28 : 0); R(x, y + 7, 24, 24, C_AMBER); T(x + 5.5f, y + 7, 22, 0x0b0b0cff, "B"); }
        float nx = lx + 8 + (isa ? 32 : 0) + (isb ? 32 : 0);
        snprintf(b, sizeof(b), "%s", nm(clip[i])); fit(b, 22, room - (nx - lx - 8));
        T(nx, y + 6, 22, bad ? C_DIM : s ? C_AMBER : C_TEXT, b);
        if (live) {
            const char *st = !cam.found ? "unplugged" : cam.live ? "live" : cam.failed ? "no picture" : "ready";
            T(lx + lw - 4 - hud_text_w(18 * k, st) / k, y + 9, 18, cam.found && !cam.failed ? C_TEAL : C_RED, st);
            continue;
        }
        if (bad) snprintf(b, sizeof(b), "can't play"); else if (f) snprintf(b, sizeof(b), "%d:%02d", (int)(f->v.dur + .5) / 60, (int)(f->v.dur + .5) % 60); else b[0] = 0;
        T(lx + lw - 4 - hud_text_w((bad ? 14 : 18) * k, b) / k, y + (bad ? 12 : 9), bad ? 14 : 18, bad ? C_RED : C_DIM, b);
    }
    if (lines > vis) { R(lx + lw + 14, 74, 4, vis * rh, 0x26262aff); R(lx + lw + 14, 74 + (float)top / lines * vis * rh, 4, (float)vis / lines * vis * rh, C_DIM); }
    int show = 0;
    if (nclips) {
        const Info *f = info_for(clip[brow_row]);
        int ready = !strcmp(still_name, clip[brow_row]);
        show = ready && still_ok;
        hud_frame((sx - 1) * k, (sy - 1) * k, 362 * k, 272 * k, k, C_LINE);
        if (!show) { const char *m = ready ? "no picture" : "..."; T(sx + 180 - hud_text_w(20 * k, m) / k / 2, sy + 122, 20, C_DIM, m); }
        float y = sy + 290;
        if (is_cam(clip[brow_row])) {
            snprintf(b, sizeof(b), "%s", cam.name); fit(b, 20, 360); T(sx, y, 20, C_TEXT, b); y += 30;
            if (cam.mode[0]) { snprintf(b, sizeof(b), "%s", cam.mode); fit(b, 18, 360); T(sx, y, 18, C_DIM, b); y += 30; }
            if (cam.failed) T(sx, y, 18, C_RED, "No picture from it yet");
        }
        if (f) {
            if (f->v.w) { snprintf(b, sizeof(b), "%d x %d", f->v.w, f->v.h); if (f->v.fps > 0) snprintf(b + strlen(b), sizeof(b) - strlen(b), ", %.0f fps", f->v.fps); T(sx, y, 20, C_TEXT, b); y += 30; }
            snprintf(b, sizeof(b), "%.1f MB", f->bytes / 1048576.0); T(sx, y, 20, C_DIM, b); y += 30;
            if (f->v.why[0]) T(sx, y, 18, C_RED, f->v.why);
        }
    }
    if (!cam.found) {                    /* no camera: how to get one here (small: most days you don't need it) */
        int see = cam.no_driver || cam.bad_format || cam.drive;
        T(sx, 608, 16, C_DIM, cam.no_driver ? "Camera seen, but the Brick has no" : cam.bad_format ? "Camera's format can't be used:" : cam.drive ? "USB drive found. If it's your camera:" : "No camera found");
        T(sx, 630, 16, see ? C_AMBER : C_DIM, cam.no_driver ? "driver for it: see raster-log.txt" : cam.bad_format ? "see raster-log.txt" : "Choose PC Camera on your camera");
    }
    R(0, 700, W, 68, C_PANEL); R(0, 700, W, 1, C_LINE);
    T(24, 722, 20, C_TEXT, !nclips ? "A test picture" : vid || cam_a ? "A open   B back   Y use as clip B   X delete" : "A open   Y use as clip B   X delete");
    T(W - 24 - hud_text_w(16 * k, "hold L2+R2 to quit") / k, 725, 16, C_DIM, "hold L2+R2 to quit");
    if (toast[0] && now < toast_until) {
        snprintf(b, sizeof(b), "%s", toast); fit(b, 22, W - 64);
        float w = hud_text_w(22 * k, b) / k + 40, x = W / 2 - w / 2;
        R(x, 640, w, 42, 0x09090af8u); hud_frame(x * k, 640 * k, w * k, 42 * k, k, C_AMBER);
        T(x + 20, 649, 22, C_WHITE, b);
    }
#undef R
#undef T
#undef AT
#undef SEEN
#undef LINE_OF
    hud_end();
    if (show) engine_blit_rect(still_tex, (int)(sx * k), (int)(sh - (sy + 270) * k), (int)(360 * k), (int)(270 * k));
}

/* on the clean screen: one line about what's being changed, for a second */
static const char *change_line(double now)
{
    Proc *was = line_was;
    static int was_sel = -1, was_rec;
    static char line[160];
    static double until;
    int clean = rec && !hud_on;
    if (clean && was_rec) {
        int p = -1;
        for (int i = 0; i < PR_COUNT; i++) if (memcmp(&was[i], &pr[i], sizeof(Proc))) p = p < 0 || i == sel ? i : p;
        if (p >= 0 || sel != was_sel) {
            if (p < 0) p = sel;
            const Proc *a = &was[p], *b = &pr[p];
            char t[48];
            int n = snprintf(line, sizeof(line), "%s", PROC_DEF[p].name);
#define ADD(...) do { if (n < (int)sizeof(line)) n += snprintf(line + n, sizeof(line) - n, __VA_ARGS__); } while (0)
            if (a->on != b->on || sel != was_sel) ADD("  %s", b->on ? "ON" : "OFF");
            if (a->v[0] != b->v[0]) { proc_rowtext(p, b, 0, t, sizeof(t)); ADD("  %s", t); }
            if (a->x != b->x) { proc_xtext(p, b, t, sizeof(t)); ADD("  %s %s", proc_xname(p, b), t); }
            if (a->y != b->y && strcmp(proc_yname(p, b), "-")) { proc_ytext(p, b, t, sizeof(t)); ADD("  %s %s", proc_yname(p, b), t); }
            if ((a->px != b->px || a->py != b->py) && strcmp(PROC_DEF[p].posname, "-")) ADD("  %s %+.1f %+.1f", PROC_DEF[p].posname, b->px, b->py);
            if (a->amt != b->amt) ADD("  AMT %.0f%%", b->amt * 100);
#undef ADD
            until = now + 1;
        }
    } else until = 0;
    memcpy(line_was, pr, sizeof(line_was));
    was_sel = sel; was_rec = clean;
    return clean && now < until ? line : NULL;
}

static void draw_hud(int sw, int sh, double now, float fps)
{
    float k = sh / 768.f, W = sw / k, rec_x = W - 12;
    char b[160], bx[48], by[48];
    hud_begin(sw, sh);
#define R(x, y, w, h, c) hud_rect((x) * k, (y) * k, (w) * k, (h) * k, c)
#define T(x, y, s, c, str) txt(k, x, y, s, c, str)
    if (hud_on) {
        /* top bar */
        R(0, 0, W, 46, C_PANEL);
        R(0, 46, W, 1, C_LINE);
        float x = 16;
        x += T(x, 10, 26, C_AMBER, "RASTER") + 20;
        if (nclips && cur_clip >= 0) {
            R(x, 11, 26, 26, C_TEAL);
            T(x + 6, 11, 24, 0x0b0b0cff, "A");
            x += 36;
            float room = W - x - 230 - (rec ? 180 : 0) - (frozen ? 124 : 0) - (morph_on ? 172 : 0) - (loop_state ? 104 : 0);
            int has_b = vidb || bl || camb;
            if (has_b) room = room / 2 - 40;
            snprintf(b, sizeof(b), "%.100s", nm(clip[cur_clip])); fit(b, 22, room);
            x += T(x, 11, 22, C_TEXT, b) + 24;
            if (has_b) {
                int hold = pr[PR_KEY].v[KEY_ROW_HOLD] >= 1;
                const char *tag = hold ? "HELD" : camb ? (cam.live ? "LIVE" : "WAITING") : !bloop_ready(bl) ? NULL
                                : (int)pr[PR_KEY].v[KEY_ROW_FROM] == KEY_FROM_BOUNCE ? "BOUNCE" : "LOOP";
                R(x, 11, 26, 26, C_AMBER);
                T(x + 6, 11, 24, 0x0b0b0cff, "B");
                snprintf(b, sizeof(b), "%.100s", clipb_name); fit(b, 22, room - (tag ? 14 * (int)strlen(tag) + 14 : 0));
                x += 36;
                x += T(x, 11, 22, C_TEXT, b);
                if (tag) T(x + 12, 11, 22, C_AMBER, tag);
            }
        } else T(x, 11, 22, C_DIM, "TEST PICTURE");
        float rx = W - 16;
        snprintf(b, sizeof(b), "%.0f FPS", fps);
        rx -= hud_text_w(22 * k, b) / k; T(rx, 11, 22, C_DIM, b);
        if (batt_text(now, b, sizeof(b))) { rx -= hud_text_w(22 * k, b) / k + 22; T(rx, 11, 22, batt_low ? C_RED : C_DIM, b); }
        if (flash_limit) { rx -= 30; R(rx, 18, 12, 12, C_TEAL); }
        if (frozen) { rx -= 120; R(rx, 9, 104, 30, C_AMBER); T(rx + 12, 11, 22, 0x0b0b0cff, "FREEZE"); }
        if (loop_state) {                /* LEARN (red, blinking) or LOOP (teal) */
            int learn = loop_state == LOOP_LEARN;
            const char *lt = learn ? "LEARN" : "LOOP";
            float w = hud_text_w(20 * k, lt) / k + 34;
            rx -= w + 16;
            R(rx, 9, w, 30, 0x121214ccu);
            hud_frame(rx * k, 9 * k, w * k, 30 * k, 1.5f * k, learn ? C_RED : C_TEAL);
            if (!learn || fmod(now, 1.0) < .6) R(rx + 10, 18, 10, 10, learn ? C_RED : C_TEAL);
            T(rx + 26, 13, 20, learn ? C_RED : C_TEAL, lt);
        }
        if (morph_on) {                  /* MORPH and how far: a bar that fills toward the look */
            float w = 152;
            rx -= w + 16;
            R(rx, 9, w, 30, 0x121214ccu);
            R(rx, 9, w * morph_t, 30, 0x3fd8c838u);
            hud_frame(rx * k, 9 * k, w * k, 30 * k, 1.5f * k, C_TEAL);
            snprintf(b, sizeof(b), "MORPH %3.0f%%", morph_t * 100);
            T(rx + 12, 13, 20, C_TEAL, b);
        }
        rec_x = rx - 12;
    }
    int clean = rec && !hud_on;
    const char *line = change_line(now);
    if (clean) {
        R(W - 30, 18, 12, 12, C_RED);
        if (loop_state == LOOP_PLAY || (loop_state == LOOP_LEARN && fmod(now, 1.0) < .6))
            hud_frame((W - 52) * k, 18 * k, 12 * k, 12 * k, 2 * k, loop_state == LOOP_LEARN ? C_RED : C_TEAL);
        if (!line && now < toast_until && toast[0]) line = toast;
        if (!line && hint[0]) line = hint;
        if (line) {
            snprintf(b, sizeof(b), "%s", line); fit(b, 16, W - 60);
            R(16, 768 - 44, hud_text_w(16 * k, b) / k + 20, 28, 0x09090ab0u);
            T(26, 768 - 40, 16, C_TEXT, b);
        }
    } else if (rec) {
        double s = now - rec_t0;
        snprintf(b, sizeof(b), "REC %02d:%02d", (int)s / 60, (int)s % 60);
        float w = hud_text_w(22 * k, b) / k + 44, x = rec_x - w;
        R(x, hud_on ? 8 : 10, w, 32, 0x000000c0);
        if (fmod(now, 1.0) < .6) R(x + 10, (hud_on ? 8 : 10) + 10, 12, 12, C_RED);
        T(x + 30, hud_on ? 12 : 14, 22, C_WHITE, b);
    }
    if (hud_on) {
        /* the process row: all ten, in chain order */
        float y0 = 768 - 176;
        R(0, y0, W, 176, C_PANEL);
        R(0, y0, W, 1, C_LINE);
        float gap = 6, tw = (W - 32 - gap * (PR_COUNT - 1)) / PR_COUNT;
        for (int i = 0; i < PR_COUNT; i++) {
            float x = 16 + i * (tw + gap), y = y0 + 10;
            int s = i == sel, on = pr[i].on;
            R(x, y, tw, 40, s ? 0xffb02e30u : 0x121214ccu);
            hud_frame(x * k, y * k, tw * k, 40 * k, (s ? 2 : 1) * k, s ? C_AMBER : C_LINE);
            if (on) R(x + tw - 16, y + 7, 9, 9, C_TEAL); else hud_frame((x + tw - 16) * k, (y + 7) * k, 9 * k, 9 * k, 1.5f * k, C_DIM);
            T(x + 10, y + 8, 21, s ? C_AMBER : on ? C_WHITE : C_DIM, PROC_DEF[i].code);
        }
        const ProcDef *d = &PROC_DEF[sel];
        const Proc *p = &pr[sel];
        if (cam_a && sel == PR_CLIP) {   /* the camera instead of CLIP's settings */
            float x = 16, y = y0 + 60;
            const char *st = !cam.live ? "WAITING" : frozen ? "FROZEN" : "LIVE";
            x += T(x, y, 28, C_AMBER, "CAMERA") + 14;
            float w = hud_text_w(18 * k, st) / k + 14;
            hud_frame(x * k, (y + 5) * k, w * k, 24 * k, 1.5f * k, cam.live ? C_TEAL : C_DIM);
            T(x + 7, y + 7, 18, cam.live ? C_TEAL : C_DIM, st);
            x += w + 16;
            snprintf(b, sizeof(b), "%s", cam.name); fit(b, 18, 300); x += T(x, y + 7, 18, C_TEXT, b) + 18;
            T(x, y + 7, 18, C_DIM, cam.mode);
            snprintf(b, sizeof(b), "MIRROR %s   FLIP %s", cam_turned & CAM_MIRROR ? "ON" : "OFF", cam_turned & CAM_FLIP ? "ON" : "OFF");
            x = 16 + T(16, y + 40, 18, C_TEXT, b) + 26;
            T(x, y + 41, 16, C_DIM, "SEL+left/right mirror   SEL+up/down flip   X freeze");
        } else {
        /* the selected process: name, on/off, mode */
        float x = 16, y = y0 + 60;
        x += T(x, y, 28, C_AMBER, d->name) + 14;
        R(x, y + 5, 46, 24, 0); hud_frame(x * k, (y + 5) * k, 46 * k, 24 * k, 1.5f * k, p->on ? C_TEAL : C_DIM);
        T(x + 7, y + 7, 18, p->on ? C_TEAL : C_DIM, p->on ? "ON" : "OFF");
        x += 62;
        snprintf(b, sizeof(b), "%s: ", d->row[0].label);
        x += T(x, y + 7, 18, C_DIM, b);
        proc_rowtext(sel, p, 0, b, sizeof(b));
        T(x, y + 7, 20, C_TEXT, b);
        /* its settings */
        y += 40; x = 16;
        T(x, y, 18, C_DIM, "AMT"); x += 44;
        R(x, y + 7, 110, 8, 0x26262aff); R(x, y + 7, 110 * p->amt, 8, C_AMBER); x += 120;
        snprintf(b, sizeof(b), "%3.0f%%", p->amt * 100); x += T(x, y, 18, C_TEXT, b) + 26;
        proc_xtext(sel, p, bx, sizeof(bx)); proc_ytext(sel, p, by, sizeof(by));
        snprintf(b, sizeof(b), "%s %s", proc_xname(sel, p), bx); x += T(x, y, 18, C_TEXT, b) + 22;
        if (strcmp(proc_yname(sel, p), "-")) { snprintf(b, sizeof(b), "%s %s", proc_yname(sel, p), by); x += T(x, y, 18, C_TEXT, b) + 22; }
        if (strcmp(d->posname, "-")) { snprintf(b, sizeof(b), "%s %+.1f %+.1f", d->posname, p->px, p->py); T(x, y, 18, C_DIM, b); }

        /* the right stick's two settings as a dot */
        float bxp = W - 90, byp = y0 + 58;
        R(bxp, byp, 74, 74, 0xffffff08u);
        hud_frame(bxp * k, byp * k, 74 * k, 74 * k, 1 * k, 0x3a3a3eff);
        R(bxp + 36.5f, byp, 1, 74, C_LINE); R(bxp, byp + 36.5f, 74, 1, C_LINE);
        if (loop_state == LOOP_LEARN || (loop_state == LOOP_PLAY && (loop_mask[sel][KN_X] || loop_mask[sel][KN_Y])))
            for (int i = 0; i < loop_n; i += 2)          /* the path the loop draws with this process's two settings */
                R(bxp + 5 + loop_k[i][sel][KN_X] * 64 - 1.5f, byp + 5 + (1 - loop_k[i][sel][KN_Y]) * 64 - 1.5f, 3, 3,
                  loop_state == LOOP_LEARN ? 0xff5a4e70u : 0x3fd8c870u);
        R(bxp + 5 + p->x * 64 - 5, byp + 5 + (1 - p->y) * 64 - 5, 10, 10, C_AMBER);
        }

        T(16, 768 - 30, 13, 0xa3a19aff, "A on  B reset  X freeze/LOOKS  Y nudge/UNDO  U/D mode  L1/R1 clip  START rec/CLIPS  SEL hide/SETTINGS  SEL+A loop  SEL+Y surprise  R3 snap");

        if (menu_open) {
            float mx = W - 470, my = 60, mw = 454, mh = y0 - 74;
            R(mx, my, mw, mh, 0x0a0a0bf2u);
            hud_frame(mx * k, my * k, mw * k, mh * k, 1 * k, C_LINE);
            T(mx + 20, my + 14, 30, C_AMBER, d->name);
            T(mx + mw - 170, my + 22, 15, 0xa3a19aff, "SETTINGS");
            for (int r = 0; r < d->nrows; r++) {
                float ry = my + 60 + r * 48;
                int s = r == menu_row;
                if (s) R(mx + 8, ry - 4, mw - 16, 44, 0xffb02e24u);
                if (r == ROW_WOBBLE(d)) R(mx + 20, ry - 6, mw - 40, 1, C_LINE);
                int used = proc_row_used(sel, p, r);         /* rows that do nothing in this mode are dim */
                T(mx + 20, ry, 20, !used ? C_DIM : s ? C_AMBER : C_TEXT, d->row[r].label);
                proc_rowtext(sel, p, r, b, sizeof(b));
                float vw = hud_text_w(20 * k, b) / k;
                T(mx + mw - 20 - vw, ry, 20, !used ? C_DIM : s ? C_AMBER : 0xb9b7aeff, b);
                if (d->row[r].type == ROW_LEVEL) { R(mx + 20, ry + 30, mw - 40, 5, 0x26262aff); R(mx + 20, ry + 30, (mw - 40) * p->v[r], 5, s ? C_AMBER : C_DIM); }
                else {
                    float seg = (mw - 40) / d->row[r].n;
                    for (int c = 0; c < d->row[r].n; c++)
                        R(mx + 20 + c * seg + 1, ry + 30, seg - 2, 5, c == (int)p->v[r] ? (s ? C_AMBER : C_TEAL) : 0x26262aff);
                }
            }
            static const char *from[3] = { "by itself", "pushed by the wobble before it", "with the picture's brightness" };
            int mv = (int)p->v[ROW_WMOVES(d)];
            snprintf(b, sizeof(b), "WOBBLE moves %s%s%s %s", mv == 3 ? "AMT" : mv == 1 ? proc_yname(sel, p) : proc_xname(sel, p),
                     mv == 2 ? "+" : "", mv == 2 ? proc_yname(sel, p) : "", from[(int)p->v[ROW_WFROM(d)] % 3]);
            T(mx + 20, my + mh - 58, 14, C_DIM, b);
            T(mx + 20, my + mh - 32, 15, 0xa3a19aff, "UP/DOWN choose  LEFT/RIGHT change  B close");
        }
        if (looks_open) {
            float mx = W - 470, my = 60, mw = 454, mh = y0 - 74;
            R(mx, my, mw, mh, 0x0a0a0bf2u);
            hud_frame(mx * k, my * k, mw * k, mh * k, 1 * k, C_LINE);
            T(mx + 20, my + 14, 30, C_AMBER, "LOOKS");
            int n = looks_count(), vis = (int)((mh - 144) / 36), top = look_row - vis / 2;
            if (vis < 4) vis = 4;
            if (top > n - vis) top = n - vis;
            if (top < 0) top = 0;
            snprintf(b, sizeof(b), "%d / %d", look_row + 1, n);
            T(mx + mw - 110, my + 22, 18, C_DIM, b);
            for (int i = 0; i < vis && top + i < n; i++) {
                int r = top + i, s = r == look_row;
                float ry = my + 62 + i * 36;
                if (s) R(mx + 8, ry - 5, mw - 24, 34, 0xffb02e24u);
                if (r == LOOK_FACTORY) R(mx + 20, ry - 6, mw - 48, 1, C_LINE);
                snprintf(b, sizeof(b), "%s", looks_name(r)); fit(b, 20, mw - 56);
                T(mx + 20, ry, 20, s ? C_AMBER : looks_used(r) ? C_TEXT : C_DIM, b);
            }
            R(mx + mw - 10, my + 58, 4, vis * 36, 0x26262aff);
            R(mx + mw - 10, my + 58 + (float)top / n * vis * 36, 4, (float)vis / n * vis * 36, C_DIM);
            T(mx + 20, my + mh - 80, 15, C_TEAL, "SELECT morph to it (left stick slides)");
            T(mx + 20, my + mh - 56, 15, 0xa3a19aff, "A use   Y save here   START original   B close");
            T(mx + 20, my + mh - 32, 15, 0xa3a19aff, "LEFT/RIGHT 10 steps   L1 first   R1 first empty");
        }
    }
    int toast_up = toast[0] && (toast_stays || now < toast_until), panel = menu_open || looks_open;
    for (int i = 0; i < 2 && !clean; i++) {        /* the message, and under it why the picture is black or stuck */
        if (i ? !hint[0] : !toast_up) continue;
        float space = panel ? W - 470 - 24 : W - 24;
        snprintf(b, sizeof(b), "%s", i ? hint : toast); fit(b, i ? 18 : 22, space - 40);
        float size = i ? 18 : 22, w = hud_text_w(size * k, b) / k + 40, x = panel ? 12 : W / 2 - w / 2, y = (hud_on ? 64 : 20) + (i && toast_up ? 50 : 0);
        R(x, y, w, 42, 0x09090ae6u);
        hud_frame(x * k, y * k, w * k, 42 * k, 1 * k, i ? C_RED : C_AMBER);
        T(x + 20, y + (i ? 11 : 9), size, C_WHITE, b);
    }
#undef R
#undef T
    hud_end();
}


#ifdef RASTER_TEST
/* a scripted run for the tests (make with -DRASTER_TEST): presses buttons and saves the screen */
static void test_shot(int sw, int sh, const char *name)
{
    static uint8_t px[2048 * 2048 * 4];
    if (sw * sh > 2048 * 2048) return;
    glReadPixels(0, 0, sw, sh, GL_RGBA, GL_UNSIGNED_BYTE, px);
    char p[300]; snprintf(p, sizeof(p), "shot_%s.ppm", name);
    FILE *f = fopen(p, "wb");
    fprintf(f, "P6 %d %d 255\n", sw, sh);
    for (int y = sh - 1; y >= 0; y--) for (int x = 0; x < sw; x++) fwrite(px + (y * sw + x) * 4, 1, 3, f);
    fclose(f);
    nlog("test: saved %s", p);
}
#ifdef CAM_FAKE
#include "test/fakecam_ctl.h"
/* 'c': the pretend camera. 0: out. 1: MJPEG. 2: YUYV. 3: no pictures. 4: the kind only a newer RASTER could read */
static void test_cam(int how)
{
    static const FakeCam k[] = {
        { .name = "Keychain Cam", .mode = { { V4L2_PIX_FMT_MJPEG, 640, 480, 30 }, { V4L2_PIX_FMT_MJPEG, 320, 240, 30 } }, .nmodes = 2, .bad_every = 9 },
        { .name = "YUYV Cam", .mode = { { V4L2_PIX_FMT_YUYV, 320, 240, 30 } }, .nmodes = 1 },
        { .name = "Dead Cam", .mode = { { V4L2_PIX_FMT_MJPEG, 640, 480, 30 } }, .nmodes = 1, .stall = 1 },
        { .name = "H264 Cam", .mode = { { V4L2_PIX_FMT_H264, 640, 480, 30 } }, .nmodes = 1 } };
    if (how) fake_plug(how & 1, &k[how - 1]); else { fake_unplug(0); fake_unplug(1); }
}
#endif
/* RASTER_SCRIPT: a file of "frame action number name" lines instead of the run below */
static int test_script(int frame, int sw, int sh)
{
    static struct { int f; char act; int arg; char name[40]; } L[500];
    static int n = -1;
    if (n < 0) {
        FILE *f = getenv("RASTER_SCRIPT") ? fopen(getenv("RASTER_SCRIPT"), "r") : NULL;
        for (n = 0; f && n < 500 && fscanf(f, "%d %c %d %39s", &L[n].f, &L[n].act, &L[n].arg, L[n].name) == 4; ) n++;
        if (f) fclose(f);
    }
    for (int i = 0; i < n; i++) {
        if (L[i].f != frame) continue;
        switch (L[i].act) {
        case 's': test_shot(sw, sh, L[i].name); break;
        case 'p': press(L[i].arg); break;
        case 'r': release(L[i].arg); break;
        case 'x': stick_rx = (float)L[i].arg; break;
        case 'l': stick_lx = (float)L[i].arg; break;
        case 'z': usleep((useconds_t)L[i].arg * 1000); break;      /* the whole app stands still: a slow card */
        case 'n': snap_press(); break;
        case 'q': running = 0; break;
#ifdef CAM_FAKE
        case 'c': test_cam(L[i].arg); break;
#endif
        }
    }
    return n;
}
static void test_tick(int frame, int sw, int sh)
{
    if (test_script(frame, sw, sh)) return;
    static const struct { int f; char act; int arg; const char *name; } S[] = {
        { 20, 'p', B_A, 0 }, { 21, 'r', B_A, 0 },      /* CLIPS: open the first one */
        { 30, 's', 0, "01_start" },
        { 32, 'p', B_RIGHT, 0 }, { 33, 'r', B_RIGHT, 0 }, { 34, 'p', B_A, 0 }, { 35, 'r', B_A, 0 },
        { 36, 'y', -1, 0 }, { 60, 'y', 0, 0 }, { 61, 'x', 1, 0 }, { 75, 'x', 0, 0 },
        { 80, 's', 0, "02_color" },
        { 82, 'p', B_MENU, 0 }, { 83, 'r', B_MENU, 0 }, { 84, 'p', B_DOWN, 0 }, { 85, 'r', B_DOWN, 0 },
        { 86, 'p', B_RIGHT, 0 }, { 87, 'r', B_RIGHT, 0 },
        { 90, 's', 0, "03_menu" },
        { 92, 'p', B_B, 0 }, { 93, 'r', B_B, 0 },
        { 94, 'p', B_LEFT, 0 }, { 95, 'r', B_LEFT, 0 }, { 96, 'p', B_LEFT, 0 }, { 97, 'r', B_LEFT, 0 },
        { 98, 'p', B_A, 0 }, { 99, 'r', B_A, 0 }, { 100, 'x', 1, 0 }, { 110, 'x', 0, 0 },
        { 112, 's', 0, "04_bend" },
        { 114, 'p', B_START, 0 }, { 115, 'r', B_START, 0 },
        { 140, 's', 0, "05_recording" },
        { 190, 'p', B_START, 0 }, { 191, 'r', B_START, 0 },
        { 195, 's', 0, "06_saved" },
        { 200, 'p', B_R1, 0 }, { 201, 'r', B_R1, 0 },
        { 240, 's', 0, "07_next_clip" },
        { 242, 'p', B_SELECT, 0 }, { 243, 'r', B_SELECT, 0 },
        { 260, 's', 0, "08_hidden" },
        { 262, 'q', 0, 0 },
    };
    for (size_t i = 0; i < sizeof(S) / sizeof(S[0]); i++) {
        if (S[i].f != frame) continue;
        switch (S[i].act) {
        case 's': test_shot(sw, sh, S[i].name); break;
        case 'p': press(S[i].arg); break;
        case 'r': release(S[i].arg); break;
        case 'x': stick_rx = (float)S[i].arg; break;
        case 'y': stick_ry = (float)S[i].arg; break;
        case 'q': running = 0; break;
        }
    }
}
#endif

/* the first time an effect is used in each mode, the log says so BEFORE it's drawn: if the
 * Brick's graphics stop there, the last line names the one that did it */
static void note_effects(void)
{
    static unsigned seen[PR_COUNT];
    int wrote = 0;
    for (int p = 0; p < PR_COUNT; p++) {
        unsigned bit = 1u << ((int)pr[p].v[0] & 31);
        if (!pr[p].on || (seen[p] & bit)) continue;
        seen[p] |= bit;
        char t[48];
        proc_rowtext(p, &pr[p], 0, t, sizeof(t));
        nlog("about to use: %s, %s", PROC_DEF[p].name, t);
        wrote = 1;
    }
    if (wrote) nlog_safe();
}

/* ---------- where you left off: session.cfg, written on quit and every 20 s if it changed ---------- */

#define SESSION_FILE "session.cfg"

/* a name from the clip list, for the file ("rec:", "clip:", "camera") and back */
static void name_out(const char *n, char *out, int size)
{
    if (!n || !n[0]) out[0] = 0;
    else if (is_cam(n)) snprintf(out, size, "camera");
    else snprintf(out, size, "%s%s", is_rec(n) ? "rec:" : "clip:", nm(n));
}

static int name_in(const char *s)            /* its place in the list, or -1 */
{
    for (int i = 0; s[0] && i < nclips; i++) {
        char b[300];
        name_out(clip[i], b, sizeof(b));
        if (!strcmp(b, s)) return i;
    }
    return -1;
}

static Proc kept_pr[PR_COUNT];
static char kept_clip[300], kept_b[300];
static double kept_at;

static void session_keep(double now, int force)
{
    if (!force && (now - kept_at < 20 || rec)) return;      /* not while recording: the card is busy enough */
    kept_at = now;
    char c[300], bn[300];
    if ((vid || cam_a) && cur_clip >= 0 && cur_clip < nclips) name_out(clip[cur_clip], c, sizeof(c));
    else snprintf(c, sizeof(c), "%s", kept_clip);          /* nothing open yet: the one from last time */
    name_out(b_pick, bn, sizeof(bn));
    if (!memcmp(kept_pr, pr, sizeof(pr)) && !strcmp(c, kept_clip) && !strcmp(bn, kept_b)) return;
    if (!session_save(SESSION_FILE, pr, c, bn)) { nlog("session: couldn't write %s", SESSION_FILE); return; }
    memcpy(kept_pr, pr, sizeof(pr));
    snprintf(kept_clip, sizeof(kept_clip), "%s", c);
    snprintf(kept_b, sizeof(kept_b), "%s", bn);
}

/* ---------- main ---------- */

static void *gl_getproc(const char *n) { return SDL_GL_GetProcAddress(n); }

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    setvbuf(stdout, NULL, _IOLBF, 0);
    nlog_open("raster-log.txt");
    nlog("RASTER %s", VERSION);
    srand((unsigned)time(NULL) ^ (unsigned)getpid());
    load_config();
    looks_load(LOOKS_FILE);
    for (int i = 0; i < PR_COUNT; i++) proc_default(i, &pr[i]);
    int resumed = session_load(SESSION_FILE, pr, kept_clip, sizeof(kept_clip), kept_b, sizeof(kept_b));
    memcpy(kept_pr, pr, sizeof(pr));
    nlog("session: %s%s%s", resumed ? "back where it was, clip " : "none kept", resumed ? kept_clip : "", resumed && kept_b[0] ? ", clip B too" : "");
    memcpy(settled, pr, sizeof(pr));

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_JOYSTICK) != 0) {
        nlog("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    perf0 = SDL_GetPerformanceCounter();
    SDL_GameControllerAddMappingsFromFile("gamecontrollerdb.txt");
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_Window *win = SDL_CreateWindow("RASTER", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, 1024, 768,
                                       SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (!win) win = SDL_CreateWindow("RASTER", 0, 0, 1024, 768, SDL_WINDOW_OPENGL);
    if (!win) { nlog("window failed: %s", SDL_GetError()); return 1; }
    SDL_ShowCursor(SDL_DISABLE);
    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    if (!ctx) { nlog("no OpenGL ES 2 on this system: %s", SDL_GetError()); return 1; }
    const char *miss = gl_load(gl_getproc);
    if (miss) { nlog("graphics: missing %s", miss); return 1; }
    int vs = SDL_GL_SetSwapInterval(1);
    int sw, sh;
    SDL_GL_GetDrawableSize(win, &sw, &sh);
    GLint maxt = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxt);
    nlog("video driver %s, screen %dx%d, vsync %s", SDL_GetCurrentVideoDriver(), sw, sh, vs == 0 ? "on" : "off");
    nlog("GL: %s | %s | %s | %s | max texture %d", glGetString(GL_VENDOR), glGetString(GL_RENDERER),
         glGetString(GL_VERSION), glGetString(GL_SHADING_LANGUAGE_VERSION), maxt);
    if (!engine_init(PW, PH, 150)) { nlog("engine failed: %s", engine_error()); return 1; }
    if (!hud_init()) { nlog("hud failed"); return 1; }
    nlog("engine %dx%d, history %d frames (%.1f s)", PW, PH, engine_history(), engine_history() / (double)FPS);

    SDL_GameController *pad = NULL;
    SDL_Joystick *joy = NULL;
    load_pad();
    nlog("joysticks: %d%s", SDL_NumJoysticks(), pad_learned ? " (using pad.cfg)" : "");
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        nlog("  %d: %s (mapped: %s)", i, SDL_JoystickNameForIndex(i), SDL_IsGameController(i) ? "yes" : "no");
        if (!pad && !joy) {
            if (!pad_learned && SDL_IsGameController(i)) pad = SDL_GameControllerOpen(i);
            else joy = SDL_JoystickOpen(i);
        }
    }
    if (pad) {
        menu_unbound = pad_menu_unbound(pad);
        char *m = SDL_GameControllerMapping(pad);
        nlog("pad mapping: %s", m ? m : "(none)");
        if (m) SDL_free(m);
        nlog("MENU: %s", menu_unbound ? "not in the pad's mapping, using joystick button raw_menu" : "the pad's guide button");
    } else nlog("MENU: %s", pad_learned && pmap[B_MENU].type != SRC_NONE ? "from pad.cfg" : "joystick button raw_menu");
    nlog("raw_menu = %d (change it in controls.cfg if MENU does nothing)", raw_btn[B_MENU]);
    if (!pad_learned) {   /* no setup: the sticks on their usual axes */
        pmap[P_LX] = (Src){ SRC_AXIS, raw_lx, 1, 0 }; pmap[P_LY] = (Src){ SRC_AXIS, raw_ly, 1, 0 };
        pmap[P_RX] = (Src){ SRC_AXIS, raw_rx, 1, 0 }; pmap[P_RY] = (Src){ SRC_AXIS, raw_ry, 1, 0 };
    }

    scan_clips();
    nlog("clips in %s and %s: %d", clips_dir, rec_dir, nclips);
    glGenTextures(1, &still_tex);
    glBindTexture(GL_TEXTURE_2D, still_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TW, TH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    light_start();
    cam_turned = get_number("camera.cfg");
    if (cam_turned < 0 || cam_turned > 3) cam_turned = 0;
    cam_turn(cam_turned);
    cam_start(PW, PH);                   /* looks for a camera all the time, on a thread of its own */
    /* back where you left off: the same clip and clip B. Otherwise (or the camera last
     * time: it may not be plugged in) CLIPS, and nothing plays until a clip is chosen. */
    int kb = name_in(kept_b);
    if (kb >= 0) snprintf(b_pick, sizeof(b_pick), "%s", clip[kb]);
    else if (!strcmp(kept_b, "camera")) snprintf(b_pick, sizeof(b_pick), "%s", CAM_CLIP);
    int kc = name_in(kept_clip);
    if (kc >= 0 && !is_cam(clip[kc]) && load_clip(kc)) say("Back where you left off. Hold START for CLIPS");
    else browse_open();

    static uint8_t frame_px[PW * PH * 4];
    double last = clock_now(), step_at = last, last_step = last, stat_at = last + 10, stat_from = last;
    int frames = 0, steps = 0;
    double worst = 0;
    float fps = FPS;

    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_KEYDOWN:
                if (!e.key.repeat) {
                    input_log("key %d (%s) -> %s", (int)e.key.keysym.sym, SDL_GetKeyName(e.key.keysym.sym),
                              key_to_btn(e.key.keysym.sym) >= 0 ? BNAME[key_to_btn(e.key.keysym.sym)] : "nothing");
                    if (e.key.keysym.sym == SDLK_p) snap_press();
                    press(key_to_btn(e.key.keysym.sym));
                }
                break;
            case SDL_KEYUP: release(key_to_btn(e.key.keysym.sym)); break;
            case SDL_CONTROLLERBUTTONDOWN:
                input_log("pad button %d (%s) -> %s", e.cbutton.button,
                          SDL_GameControllerGetStringForButton((SDL_GameControllerButton)e.cbutton.button),
                          cbutton_to_btn(e.cbutton.button) >= 0 ? BNAME[cbutton_to_btn(e.cbutton.button)] : "nothing");
                if (e.cbutton.button == SDL_CONTROLLER_BUTTON_LEFTSTICK) light_next();
                if (e.cbutton.button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) snap_press();
                press(cbutton_to_btn(e.cbutton.button));
                break;
            case SDL_CONTROLLERBUTTONUP: release(cbutton_to_btn(e.cbutton.button)); break;
            case SDL_CONTROLLERAXISMOTION:
                {   /* log an axis only when it swings past half way */
                    static int far_c[8];
                    int a = e.caxis.axis & 7, f = e.caxis.value > 16000 ? 1 : e.caxis.value < -16000 ? -1 : 0;
                    if (f != far_c[a]) { far_c[a] = f; if (f) input_log("pad axis %d (%s) %s", e.caxis.axis,
                        SDL_GameControllerGetStringForAxis((SDL_GameControllerAxis)e.caxis.axis), f > 0 ? "+" : "-"); }
                }
                if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT) trigger(B_L2, e.caxis.value);
                if (e.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) trigger(B_R2, e.caxis.value);
                if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) stick_lx = e.caxis.value / 32767.f;
                if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) stick_ly = e.caxis.value / 32767.f;
                if (e.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTX) stick_rx = e.caxis.value / 32767.f;
                if (e.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTY) stick_ry = e.caxis.value / 32767.f;
                break;
            case SDL_JOYBUTTONDOWN:
            case SDL_JOYBUTTONUP:
                if (e.type == SDL_JOYBUTTONDOWN) input_log("joystick button %d", e.jbutton.button);
                if (pad) {
                    /* the pad's mapping has no MENU (guide) button: take it from the plain button number */
                    if (menu_unbound && e.jbutton.button == raw_btn[B_MENU]) {
                        if (e.type == SDL_JOYBUTTONDOWN) press(B_MENU); else release(B_MENU);
                    }
                    break;
                }
                if (pad_learned) { pad_raw_event(&e); break; }
                if (e.type == SDL_JOYBUTTONDOWN && e.jbutton.button == 9) light_next();      /* the usual place for a left stick click */
                if (e.type == SDL_JOYBUTTONDOWN && e.jbutton.button == raw_r3) snap_press();  /* ... and the right one */
                for (int b = 0; b < B_COUNT; b++)
                    if (raw_btn[b] == e.jbutton.button) { if (e.type == SDL_JOYBUTTONDOWN) press(b); else release(b); }
                break;
            case SDL_JOYHATMOTION:
                input_log("joystick hat %d = %d", e.jhat.hat, e.jhat.value);
                if (pad) break;
                if (pad_learned) { pad_raw_event(&e); break; }
                {
                    Uint8 v = e.jhat.value;
                    int want[4] = { !!(v & SDL_HAT_UP), !!(v & SDL_HAT_DOWN), !!(v & SDL_HAT_LEFT), !!(v & SDL_HAT_RIGHT) };
                    for (int i = 0; i < 4; i++) {
                        if (want[i] && !held[B_UP + i]) press(B_UP + i);
                        if (!want[i] && held[B_UP + i]) release(B_UP + i);
                    }
                }
                break;
            case SDL_JOYAXISMOTION:
                {
                    static int far_j[16];
                    int a = e.jaxis.axis & 15, f = e.jaxis.value > 16000 ? 1 : e.jaxis.value < -16000 ? -1 : 0;
                    if (f != far_j[a]) { far_j[a] = f; if (f) input_log("joystick axis %d %s", e.jaxis.axis, f > 0 ? "+" : "-"); }
                }
                if (pad) break;
                if (!pad_learned) {
                    if (e.jaxis.axis == raw_l2_axis) trigger(B_L2, e.jaxis.value);
                    if (e.jaxis.axis == raw_r2_axis) trigger(B_R2, e.jaxis.value);
                }
                pad_raw_event(&e);
                break;
            case SDL_JOYDEVICEADDED: if (!pad && !joy) joy = SDL_JoystickOpen(e.jdevice.which); break;
            case SDL_CONTROLLERDEVICEADDED:
                if (!pad && !pad_learned) { pad = SDL_GameControllerOpen(e.cdevice.which); if (pad && joy) { SDL_JoystickClose(joy); joy = NULL; } }
                if (pad) menu_unbound = pad_menu_unbound(pad);
                break;
            }
        }
        double now = clock_now();
        float dt = (float)(now - last);
        last = now;
        if (dt > .1f) dt = .1f;
        cam_tick(now);
        hands(dt);
        session_keep(now, 0);
        if (clean_back && !menu_open && !looks_open) hud_on = clean_back = 0;

        /* One step of the processes, at most 30 a second. Recording: exactly 1/30 s of clip
         * per step, waiting for every frame, so a recording never skips even if the Brick
         * falls behind (then the recording is smoother than what you saw). Live: keeps up
         * with real time.
         * The camera can't wait: with it in the picture a recording follows the real clock
         * too, and a late step is written twice (below) so the film keeps the right speed. */
        int step = now >= step_at && !browse;
        if (step) {
            int cam_used = cam_a || camb, every = rec && !cam_used;      /* every: no frame may be skipped */
            double since = now - last_step;
            double sdt = every ? 1.0 / FPS : since;
            if (sdt > .1) sdt = .1;
            if (sdt <= 0) sdt = 1.0 / FPS;
            if (now - last_step > .002) fps += ((float)(1.0 / (now - last_step)) - fps) * .08f;
            last_step = now;
            step_at = (now - step_at > .1 ? now : step_at) + 1.0 / FPS;
            /* CLIP: how fast, and which way */
            const Proc *cp = engine_now(PR_CLIP);
            double speed = pr[PR_CLIP].on ? clip_speed(cp) : 1;
            if (vid) video_play(vid, pr[PR_CLIP].on ? (int)pr[PR_CLIP].v[0] : 0, speed);
            if (!frozen) clip_t += sdt * speed;
            if (vid) {
                const uint8_t *px;
                if (video_frame(vid, clip_t, every ? 2500 : 0, &px) && px) engine_source_rgba(px);
                /* too heavy for the Brick? Then the clip's clock waits for the picture: while
                 * recording always (no skips), live once it's clearly behind (it plays slower) */
                double lag = video_lag(vid, clip_t);
                if (lag > (every ? .01 : .4)) {
                    clip_t -= lag;
                    if (!rec && clip_t > .5 && !slow_told) { slow_told = 1; say("Heavy clip: plays slow here, records at full speed"); nlog("heavy clip: can't decode it in real time"); }
                }
            } else if (cam_a) {          /* the newest picture, or the last one: FREEZE, or unplugged */
                const uint8_t *px;
                if ((!frozen || !cam_a_got) && cam_frame(&px)) { engine_source_rgba(px); cam_a_got = 1; }
            } else engine_source_pattern((float)now);
            /* clip B, only while KEY is using it: live (CLIP B), or its first seconds played
             * round from memory (B LOOP, B BOUNCE), so only one video is decoded at a time.
             * The loop fills while clip B plays live the first time through. */
            int bfrom = (int)pr[PR_KEY].v[KEY_ROW_FROM], hold_b = (int)pr[PR_KEY].v[KEY_ROW_HOLD];
            int want_loop = pr[PR_KEY].on && (bfrom == KEY_FROM_LOOP || bfrom == KEY_FROM_BOUNCE);
            int want_b = want_loop || (pr[PR_KEY].on && bfrom == KEY_FROM_CLIPB);
            if (!want_b && (vidb || bl || camb)) close_b();
            if (want_b && b_is_cam()) {                            /* B is the camera: always live, never a loop */
                want_b = want_loop = 0;
                if (!camb) { close_b(); camb = 1; vidb_got = 0; snprintf(clipb_name, sizeof(clipb_name), "%s", nm(CAM_CLIP)); nlog("clip B: the camera, %s", cam.name); }
                const uint8_t *px;
                if (((!frozen && !hold_b) || !vidb_got) && cam_frame(&px)) { engine_source_b_rgba(px); vidb_got = 1; }
            }
            if (!want_loop && bl) close_b();                       /* back to CLIP B: live, from the start */
            if (want_b && !vidb && !bloop_ready(bl)) open_b();
            if (want_loop && vidb && !bl && !bl_failed) {
                bl = bloop_new(PW, PH, BLOOP_SECONDS, BLOOP_MAX_FRAMES);
                bl_t = 0;
                if (!bl) { bl_failed = 1; nlog("clip B loop: no memory, playing it live"); say("No room for B LOOP: clip B plays live"); }
            }
            if (vidb && (!hold_b || !vidb_got)) {   /* (HOLD needs one picture first) */
                const uint8_t *px;
                if (!frozen) clipb_t += sdt;
                if (video_frame(vidb, clipb_t, every ? 1000 : 0, &px) && px) {
                    engine_source_b_rgba(px); vidb_got = 1;
                    if (bl && bloop_add(bl, px, video_pos(vidb))) {
                        video_close(vidb);                         /* the loop is whole: no more decoding for B */
                        vidb = NULL;
                        bl_t = bloop_length(bl);                   /* carry on from where live B was: the start again */
                        nlog("clip B loop: %d pictures, %.2f s", bloop_frames(bl), bloop_length(bl));
                    }
                }
                if (vidb) {
                    double lag = video_lag(vidb, clipb_t);
                    if (lag > (every ? .01 : .4)) clipb_t -= lag;
                    if (video_failed(vidb)) { close_b(); vidb_failed = 1; say("Clip B is damaged: using an echo instead"); }
                }
            }
            if (!vidb && bloop_ready(bl)) {
                int ch = 0;
                if (!frozen && !hold_b) bl_t += sdt;
                const uint8_t *h = bloop_frame(bl, bl_t, bfrom == KEY_FROM_BOUNCE, &ch);
                if (h && ch && !engine_source_b_half(h)) engine_source_b_rgba(bloop_full(bl, h));
            }
            loop_tick(sdt);
            note_effects();
            engine_step(pr, (float)now, (float)sdt, flash_limit, frozen);
            steps++;
            if (rec || snap_want) engine_read(frame_px);
            if (snap_want) snap_take(frame_px);
            if (rec) {
                int copies = 1;
                if (cam_used) {                                    /* real time: one step late is written twice, one early not at all */
                    rec_owed += (since > 2 ? 2 : since) * FPS - 1;
                    if (rec_owed >= 1) { copies += (int)rec_owed; rec_owed -= (int)rec_owed; }
                    else if (rec_owed <= -1) { copies = 0; rec_owed += 1; }
                }
                if (copies > 0) rec_push(rec, frame_px, 2000);
                /* doubles only while there's room (waiting would make it later still); the rest next time */
                while (--copies > 0) { if (rec_room(rec) > 1) rec_push(rec, frame_px, 0); else { rec_owed += copies; break; } }
                if (rec_owed > 2 * FPS) rec_owed = 2 * FPS;
                static int look; int low = 0;
                if (++look % FPS == 0) { long mb = card_mb(); low = mb >= 0 && mb < 12; }
                if (low || rec_failed(rec)) {
                    rec_toggle();
                    char was[128]; snprintf(was, sizeof(was), "%s", toast);
                    if (low) say("Card nearly full, stopped. %s", was);
                    toast_until = clock_now() + 8;
                }
            }
        }

        snap_collect(0);
        if (browse) {
            browse_tick(now);
            draw_browse(sw, sh, now);
        } else {
            check_picture(now);
            engine_blit(engine_output(), sw, sh);
            draw_hud(sw, sh, now, fps);
        }
#ifdef RASTER_TEST
        { static int tf; test_tick(++tf, sw, sh); }
#endif
        SDL_GL_SwapWindow(win);
        if (vs != 0) { double spent = clock_now() - now; if (spent < 1.0 / 60) SDL_Delay((Uint32)((1.0 / 60 - spent) * 1000)); }

        double spent = clock_now() - now;
        if (spent > worst) worst = spent;
        frames++;
        if (now > stat_at) {
            double span = now - stat_from;
            char vs_txt[400] = "no clip";
            if (vid) video_stats(vid, vs_txt, sizeof(vs_txt));
            if (cam_a) cam_stats(vs_txt, sizeof(vs_txt));
            else if (camb) { size_t l = strlen(vs_txt); if (l + 20 < sizeof(vs_txt)) { strcat(vs_txt, " | B: "); cam_stats(vs_txt + l + 6, (int)(sizeof(vs_txt) - l - 6)); } }
            char chain[60] = ""; int cn = 0;
            for (int p = 0; p < PR_COUNT; p++) if (pr[p].on) cn += snprintf(chain + cn, sizeof(chain) - cn, " %s", PROC_DEF[p].code);
            nlog("steps %.1f/s, screen %.1f/s, slowest %.0f ms | %s%s |%s", steps / span, frames / span, worst * 1000, vs_txt,
                 rec ? " | recording" : "", chain);
            stat_from = now; stat_at = now + (now < 60 ? 10 : 30); frames = steps = 0; worst = 0;
        }
    }

    if (rec) rec_toggle();
    session_keep(clock_now(), 1);
    snap_collect(1);
    job.quit = 1;
    job_collect(1);
    cam_stop();
    for (int i = 0; i < ninfos; i++) free(infos[i]);
    video_close(vidb);
    video_close(vid);
    if (pad) SDL_GameControllerClose(pad);
    if (joy) SDL_JoystickClose(joy);
    SDL_GL_DeleteContext(ctx);
    SDL_Quit();
    light_end();
    nlog("bye");
    nlog_close();
    return 0;
}
