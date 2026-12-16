/* RASTER - a video processor for the TrimUI Brick Pro.
 * Play clips from the SD card through a chain of ten processes, steer them with the
 * sticks, and RESAMPLE: record the result as a new clip that can be processed again.
 * KEY can bring in a second clip (B). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <signal.h>
#include <time.h>
#include <dirent.h>
#include <strings.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <SDL.h>
#include "glmini.h"
#include "engine.h"
#include "hud.h"
#include "video.h"
#include "rec.h"
#include "log.h"
#include "looks.h"

#define VERSION "0.3.0"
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
static int raw_l2_axis = 2, raw_r2_axis = 5, raw_lx = 0, raw_ly = 1, raw_rx = 3, raw_ry = 4;
static float stick_lx, stick_ly, stick_rx, stick_ry;
static char clips_dir[256] = "clips";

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
static int looks_open, look_row = MY_LOOKS, look_ask = -1, x_used;
#define LOOKS_FILE "looks.cfg"
static char hint[128];                        /* why the picture is black or stuck */
static char toast[128];
static double toast_until;
static int toast_stays;

#define MAX_CLIPS 200
static char *clip[MAX_CLIPS];
static int nclips, cur_clip = -1;
static Video *vid;
static double clip_t;
static char clip_desc[200];

static Rec *rec;
static char rec_name[64];
static double rec_t0;

/* clip B, for KEY: the next clip in the folder (or the same clip, half-way through) */
static Video *vidb;
static double clipb_t;
static int vidb_failed, vidb_got;
static char clipb_name[256];
static int slow_told;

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

static int cmp_str(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

static void scan_clips(void)
{
    char keep[300] = "";
    if (cur_clip >= 0 && cur_clip < nclips) snprintf(keep, sizeof(keep), "%s", clip[cur_clip]);
    for (int i = 0; i < nclips; i++) free(clip[i]);
    nclips = 0;
    DIR *d = opendir(clips_dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && nclips < MAX_CLIPS)
            if (is_video(e->d_name)) clip[nclips++] = strdup(e->d_name);
        closedir(d);
    }
    qsort(clip, nclips, sizeof(char *), cmp_str);
    cur_clip = -1;
    for (int i = 0; i < nclips; i++) if (!strcmp(clip[i], keep)) cur_clip = i;
}

static void close_b(void)
{
    video_close(vidb);
    vidb = NULL;
    engine_source_b_none();
}

/* KEY wants clip B: open the clip after the current one (or this one again, half-way in) */
static void open_b(void)
{
    if (vidb || vidb_failed || !nclips || cur_clip < 0) return;
    int k = (cur_clip + 1) % nclips;
    char path[600], why[200] = "";
    vidb_got = 0;
    snprintf(path, sizeof(path), "%s/%s", clips_dir, clip[k]);
    vidb = video_open(path, PW, PH, k == cur_clip, why, sizeof(why));
    if (!vidb) { vidb_failed = 1; nlog("clip B %s: can't play: %s", clip[k], why); say("Clip B can't play: %s", why); return; }
    snprintf(clipb_name, sizeof(clipb_name), "%s", clip[k]);
    clipb_t = k == cur_clip ? video_duration(vidb) / 2 : 0;
    nlog("clip B: %s", clip[k]);
}

static void open_clip(int i, int dir)
{
    if (!nclips) return;
    close_b();
    vidb_failed = 0;
    slow_told = 0;
    hint[0] = 0;
    for (int tries = 0; tries < nclips; tries++, i += dir) {
        int k = ((i % nclips) + nclips) % nclips;
        video_close(vid);
        vid = NULL;
        char path[600], why[200] = "";
        snprintf(path, sizeof(path), "%s/%s", clips_dir, clip[k]);
        double t0 = clock_now();
        vid = video_open(path, PW, PH, 0, why, sizeof(why));
        cur_clip = k;
        if (vid) {
            video_describe(vid, clip_desc, sizeof(clip_desc));
            nlog("clip %s: %s (opened in %.0f ms)", clip[k], clip_desc, (clock_now() - t0) * 1000);
            clip_t = 0;
            return;
        }
        nlog("clip %s: can't play: %s", clip[k], why);
        say("%.24s: %s", clip[k], why);
    }
    cur_clip = -1;                       /* none of them play: the test picture, and the reason stays up */
    toast_stays = 1;
}

/* ---------- recording ---------- */

/* room left on the card, in MB (-1: can't tell) */
static long card_mb(void)
{
    struct statvfs v;
    if (statvfs(clips_dir, &v) != 0) return -1;
    return (long)((unsigned long long)v.f_bavail * v.f_frsize >> 20);
}

static void rec_toggle(void)
{
    if (rec) {
        int frames = 0, dropped = rec_dropped(rec);
        int ok = rec_stop(rec, &frames);
        rec = NULL;
        sync();                          /* make sure it's really on the card */
        nlog("recorded %s: %d frames, %d dropped, %s", rec_name, frames, dropped, ok ? "ok" : "PROBLEM");
        if (ok) say("Saved %s, %.1f s", rec_name, frames / (double)FPS);
        else say("Card full or removed: %s stops at %.1f s", rec_name, frames / (double)FPS);
        scan_clips();
        return;
    }
    mkdir(clips_dir, 0755);
    long mb = card_mb();
    if (mb >= 0 && mb < 40) { say("Can't record: only %ld MB left on the card", mb); nlog("can't record: %ld MB left", mb); return; }
    char path[400];
    int n;
    for (n = 1; n < 10000; n++) {
        snprintf(rec_name, sizeof(rec_name), "rs_%03d.mp4", n);
        snprintf(path, sizeof(path), "%s/%s", clips_dir, rec_name);
        if (access(path, F_OK) != 0) break;
    }
    if (n == 10000) { say("Can't record: too many recordings in clips"); return; }
    char why[200] = "";
    rec = rec_start(path, PW, PH, FPS, why, sizeof(why));
    if (!rec) { nlog("can't record: %s", why); say("Can't record: %s", why); return; }
    rec_t0 = clock_now();
    nlog("recording %s", path);
    say("Recording %s", rec_name);
}

/* ---------- buttons ---------- */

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
    if (looks_open) hud_on = 1;
}

static void open_menu(void)
{
    menu_open = !menu_open; looks_open = 0;
    if (menu_open) hud_on = 1;           /* never a list you can't see */
    if (menu_row >= PROC_DEF[sel].nrows) menu_row = 0;
}

static void press(int b)
{
    if (b < 0) return;
    held[b] = 1;
    held_since[b] = clock_now();
    const ProcDef *d = &PROC_DEF[sel];
    if (looks_open) {
        int n = looks_count(), ask = look_ask;
        look_ask = -1;
        switch (b) {
        case B_UP: look_row = (look_row + n - 1) % n; return;
        case B_DOWN: look_row = (look_row + 1) % n; return;
        case B_LEFT: look_row = 0; return;
        case B_RIGHT: look_row = MY_LOOKS; return;
        case B_A:
            if (looks_get(look_row, pr)) { say("%s", looks_name(look_row)); hint[0] = 0; nlog("look: %s", looks_name(look_row)); }
            else say("Empty: press Y to save this look here");
            return;
        case B_Y:
            if (look_row >= MY_LOOKS) { say("Save in one of the MINE places (LEFT)"); return; }
            if (looks_used(look_row) && ask != look_row) { look_ask = look_row; say("Press Y again to replace MINE %d", look_row + 1); return; }
            if (looks_save(look_row, pr, LOOKS_FILE)) say("Saved as MINE %d", look_row + 1);
            else say("Couldn't write to the card");
            return;
        case B_B: looks_open = 0; return;
        case B_X: looks_open = 0; x_used = 1; return;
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
    case B_B: { int on = pr[sel].on; proc_default(sel, &pr[sel]); pr[sel].on = on; say("%s reset", d->name); } break;
    case B_X: x_used = 0; break;               /* tap: freeze; hold: looks (see hands) */
    case B_Y: {                       /* a gentle nudge, never a wreck */
        Proc *p = &pr[sel];
        p->x = clampf(p->x + (frand() - .5f) * .24f, 0, 1);
        p->y = clampf(p->y + (frand() - .5f) * .24f, 0, 1);
        p->px = clampf(p->px + (frand() - .5f) * .3f, -1, 1);
        p->py = clampf(p->py + (frand() - .5f) * .3f, -1, 1);
        if (!p->on) p->on = 1;
    } break;
    case B_L1: if (nclips) open_clip(cur_clip - 1, -1); break;
    case B_R1: if (nclips) open_clip(cur_clip + 1, 1); break;
    case B_START: rec_toggle(); break;
    case B_SELECT: select_used = 0; break;     /* tap: hide the text; hold: settings (see hands) */
    }
}

static void release(int b)
{
    if (b < 0) return;
    if (b == B_MENU && held[b]) {
        if (clock_now() - held_since[b] < 1.2) open_menu();
    }
    if (b == B_X && held[b] && !x_used) { frozen = !frozen; say(frozen ? "Frozen (the processes keep running)" : "Playing"); }
    if (b == B_SELECT && held[b] && !select_used) { hud_on = !hud_on; if (!hud_on) menu_open = looks_open = 0; }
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
    for (int p = 0; p < P_COUNT; p++) {
        const Src *m = &pmap[p];
        if (e->type == SDL_JOYBUTTONDOWN || e->type == SDL_JOYBUTTONUP) {
            if (m->type != SRC_BTN || m->idx != e->jbutton.button) continue;
            int down = e->type == SDL_JOYBUTTONDOWN;
            if (p < B_COUNT) { if (down) press(p); else release(p); }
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
    Proc *p = &pr[sel];
    float rx = shape_stick(stick_rx), ry = shape_stick(stick_ry), lx = shape_stick(stick_lx), ly = shape_stick(stick_ly);
    if (rx || ry || lx || ly) {
        p->x = clampf(p->x + rx * .45f * dt, 0, 1);
        p->y = clampf(p->y - ry * .45f * dt, 0, 1);
        p->px = clampf(p->px + lx * .6f * dt, -1, 1);
        p->py = clampf(p->py - ly * .6f * dt, -1, 1);
    }
    if (rx || ry || lx || ly || held[B_L2] || held[B_R2]) touched = sel;
    if (held[B_L2]) p->amt = clampf(p->amt - .6f * dt, 0, 1);
    if (held[B_R2]) p->amt = clampf(p->amt + .6f * dt, 0, 1);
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
    if (held[B_MENU] && now - held_since[B_MENU] > 1.6) running = 0;   /* hold MENU to leave */
    if (held[B_SELECT] && !select_used && now - held_since[B_SELECT] > 1.0) {   /* hold SELECT: settings */
        select_used = 1;
        open_menu();
    }
    if (held[B_X] && !x_used && now - held_since[B_X] > .6) { x_used = 1; open_looks(); }   /* hold X: looks */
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
    if (pr[touched].on) { *which = touched; return &pr[touched]; }
    for (int p = PR_COUNT - 1; p >= 0; p--) if (pr[p].on) { *which = p; return &pr[p]; }
    return NULL;
}

/* looks at the picture now and then (a few points): nobody should have to guess why it went black */
static void check_picture(double now)
{
    static double next;
    static uint8_t src0[PROBE_N], out0[PROBE_N];
    static int black, stuck, dark;
    if (vid && video_failed(vid)) { snprintf(hint, sizeof(hint), "This clip is damaged. L1/R1: another clip"); return; }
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
    else if (dark >= 4) snprintf(hint, sizeof(hint), vid ? "The clip itself is black here" : "Nothing to show yet");
}

/* ---------- the screen ---------- */

/* shortens text to fit in w (in 768-high units), with .. at the end */
static void fit(char *b, float size, float w)
{
    int n = (int)(w / (hud_text_w(size * 10, "M") / 10));
    if (n < 3) n = 3;
    if ((int)strlen(b) > n) { b[n] = 0; b[n - 1] = b[n - 2] = '.'; }
}

static float txt(float k, float x, float y, float s, uint32_t c, const char *str) { return hud_text(x * k, y * k, s * k, c, str) / k; }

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
            float room = W - x - 150 - (rec ? 180 : 0) - (frozen ? 124 : 0);
            if (vidb) room = room / 2 - 40;
            snprintf(b, sizeof(b), "%.100s", clip[cur_clip]); fit(b, 22, room);
            x += T(x, 11, 22, C_TEXT, b) + 24;
            if (vidb) {
                int hold = pr[PR_KEY].v[KEY_ROW_HOLD] >= 1;
                R(x, 11, 26, 26, C_AMBER);
                T(x + 6, 11, 24, 0x0b0b0cff, "B");
                snprintf(b, sizeof(b), "%.100s", clipb_name); fit(b, 22, room - (hold ? 70 : 0));
                x += 36;
                x += T(x, 11, 22, C_TEXT, b);
                if (hold) T(x + 12, 11, 22, C_AMBER, "HELD");
            }
        } else T(x, 11, 22, C_DIM, "TEST PICTURE");
        float rx = W - 16;
        snprintf(b, sizeof(b), "%.0f FPS", fps);
        rx -= hud_text_w(22 * k, b) / k; T(rx, 11, 22, C_DIM, b);
        if (flash_limit) { rx -= 30; R(rx, 18, 12, 12, C_TEAL); }
        if (frozen) { rx -= 120; R(rx, 9, 104, 30, C_AMBER); T(rx + 12, 11, 22, 0x0b0b0cff, "FREEZE"); }
        rec_x = rx - 12;
    }
    if (rec) {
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
        snprintf(b, sizeof(b), "%s %s", proc_yname(sel, p), by); x += T(x, y, 18, C_TEXT, b) + 22;
        if (strcmp(d->posname, "-")) { snprintf(b, sizeof(b), "%s %+.1f %+.1f", d->posname, p->px, p->py); T(x, y, 18, C_DIM, b); }

        /* the right stick's two settings as a dot */
        float bxp = W - 90, byp = y0 + 58;
        R(bxp, byp, 74, 74, 0xffffff08u);
        hud_frame(bxp * k, byp * k, 74 * k, 74 * k, 1 * k, 0x3a3a3eff);
        R(bxp + 36.5f, byp, 1, 74, C_LINE); R(bxp, byp + 36.5f, 74, 1, C_LINE);
        R(bxp + 5 + p->x * 64 - 5, byp + 5 + (1 - p->y) * 64 - 5, 10, 10, C_AMBER);

        T(16, 768 - 30, 14, 0xa3a19aff, "A on/off  B reset  X freeze (hold: LOOKS)  Y nudge  UP/DN mode  L1/R1 clip  START rec  SELECT hide (hold: settings)  L2+R2 quit");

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
                T(mx + 20, ry, 20, s ? C_AMBER : C_TEXT, d->row[r].label);
                proc_rowtext(sel, p, r, b, sizeof(b));
                float vw = hud_text_w(20 * k, b) / k;
                T(mx + mw - 20 - vw, ry, 20, s ? C_AMBER : 0xb9b7aeff, b);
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
            int n = looks_count(), vis = 11, top = look_row - vis / 2;
            if (top > n - vis) top = n - vis;
            if (top < 0) top = 0;
            for (int i = 0; i < vis && top + i < n; i++) {
                int r = top + i, s = r == look_row;
                float ry = my + 62 + i * 36;
                if (s) R(mx + 8, ry - 5, mw - 24, 34, 0xffb02e24u);
                if (r == MY_LOOKS) R(mx + 20, ry - 6, mw - 48, 1, C_LINE);
                snprintf(b, sizeof(b), "%s", looks_name(r)); fit(b, 20, mw - 56);
                T(mx + 20, ry, 20, s ? C_AMBER : looks_used(r) ? C_TEXT : C_DIM, b);
            }
            R(mx + mw - 10, my + 58, 4, vis * 36, 0x26262aff);
            R(mx + mw - 10, my + 58 + (float)top / n * vis * 36, 4, (float)vis / n * vis * 36, C_DIM);
            T(mx + 20, my + mh - 32, 15, 0xa3a19aff, "A use it   Y save here (MINE)   B close");
        }
    }
    int toast_up = toast[0] && (toast_stays || now < toast_until), panel = menu_open || looks_open;
    for (int i = 0; i < 2; i++) {        /* the message, and under it why the picture is black or stuck */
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
static void test_tick(int frame, int sw, int sh)
{
    static const struct { int f; char act; int arg; const char *name; } S[] = {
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
    nlog("clips in %s: %d", clips_dir, nclips);
    if (nclips) open_clip(0, 1);
    else { snprintf(toast, sizeof(toast), "No clips yet: put videos in Apps/RASTER/clips"); toast_stays = 1; }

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
                    press(key_to_btn(e.key.keysym.sym));
                }
                break;
            case SDL_KEYUP: release(key_to_btn(e.key.keysym.sym)); break;
            case SDL_CONTROLLERBUTTONDOWN:
                input_log("pad button %d (%s) -> %s", e.cbutton.button,
                          SDL_GameControllerGetStringForButton((SDL_GameControllerButton)e.cbutton.button),
                          cbutton_to_btn(e.cbutton.button) >= 0 ? BNAME[cbutton_to_btn(e.cbutton.button)] : "nothing");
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
        hands(dt);

        /* One step of the processes, at most 30 a second. Recording: exactly 1/30 s of clip
         * per step, waiting for every frame, so a recording never skips even if the Brick
         * falls behind (then the recording is smoother than what you saw). Live: keeps up
         * with real time. */
        int step = now >= step_at;
        if (step) {
            double sdt = rec ? 1.0 / FPS : now - last_step;
            if (sdt > .1) sdt = .1;
            if (sdt <= 0) sdt = 1.0 / FPS;
            if (now - last_step > .002) fps += ((float)(1.0 / (now - last_step)) - fps) * .08f;
            last_step = now;
            step_at = (now - step_at > .1 ? now : step_at) + 1.0 / FPS;
            if (!frozen) clip_t += sdt;
            if (vid) {
                const uint8_t *px;
                if (video_frame(vid, clip_t, rec ? 1000 : 0, &px) && px) engine_source_rgba(px);
                /* too heavy for the Brick? Then the clip's clock waits for the picture: while
                 * recording always (no skips), live once it's clearly behind (it plays slower) */
                double lag = video_lag(vid, clip_t);
                if (lag > (rec ? .01 : .4)) {
                    clip_t -= lag;
                    if (!rec && clip_t > .5 && !slow_told) { slow_told = 1; say("Heavy clip: plays slow here, records at full speed"); nlog("heavy clip: can't decode it in real time"); }
                }
            } else engine_source_pattern((float)now);
            /* clip B, only while KEY is using it */
            int want_b = pr[PR_KEY].on && (int)pr[PR_KEY].v[KEY_ROW_FROM] == KEY_FROM_CLIPB;
            if (want_b && !vidb) open_b();
            if (!want_b && vidb) close_b();
            if (vidb && (!(int)pr[PR_KEY].v[KEY_ROW_HOLD] || !vidb_got)) {   /* (HOLD needs one picture first) */
                const uint8_t *px;
                if (!frozen) clipb_t += sdt;
                if (video_frame(vidb, clipb_t, rec ? 1000 : 0, &px) && px) { engine_source_b_rgba(px); vidb_got = 1; }
                double lag = video_lag(vidb, clipb_t);
                if (lag > (rec ? .01 : .4)) clipb_t -= lag;
                if (video_failed(vidb)) { close_b(); vidb_failed = 1; say("Clip B is damaged: using an echo instead"); }
            }
            engine_step(pr, (float)now, (float)sdt, flash_limit, frozen);
            steps++;
            if (rec) {
                engine_read(frame_px);
                rec_push(rec, frame_px, 2000);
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

        check_picture(now);
        engine_blit(engine_output(), sw, sh);
        draw_hud(sw, sh, now, fps);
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
            char vs_txt[200] = "no clip";
            if (vid) video_stats(vid, vs_txt, sizeof(vs_txt));
            char chain[60] = ""; int cn = 0;
            for (int p = 0; p < PR_COUNT; p++) if (pr[p].on) cn += snprintf(chain + cn, sizeof(chain) - cn, " %s", PROC_DEF[p].code);
            nlog("steps %.1f/s, screen %.1f/s, slowest %.0f ms | %s%s |%s", steps / span, frames / span, worst * 1000, vs_txt,
                 rec ? " | recording" : "", chain);
            stat_from = now; stat_at = now + (now < 60 ? 10 : 30); frames = steps = 0; worst = 0;
        }
    }

    if (rec) rec_toggle();
    video_close(vidb);
    video_close(vid);
    if (pad) SDL_GameControllerClose(pad);
    if (joy) SDL_JoystickClose(joy);
    SDL_GL_DeleteContext(ctx);
    SDL_Quit();
    nlog("bye");
    nlog_close();
    return 0;
}
