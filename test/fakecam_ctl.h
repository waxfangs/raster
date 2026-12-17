/* The pretend camera's controls, for the tests (see fakecam.h) */
#ifndef FAKECAM_CTL_H
#define FAKECAM_CTL_H
#include <stdint.h>
#include <linux/videodev2.h>
#define FK_NODES 8
typedef struct { uint32_t fmt; int w, h, fps; } FakeMode;
typedef struct {
    FakeMode mode[12]; int nmodes;
    const char *name, *driver;       /* driver: not a USB camera */
    int meta;                        /* the empty second device cameras have */
    int busy_opens;                  /* the first few tries to open it fail */
    int bad_every, bad_kind;         /* every Nth picture is broken (kind 0: each kind in turn) */
    int all_short, no_end, stall, no_sizes, max_start_area;
    double real_fps;                 /* slower than it claims */
    /* filled in */
    int plugged, gen, opens, starts, count, now_w, now_h; uint32_t now_fmt;
} FakeCam;
extern FakeCam fakecam[FK_NODES];
extern char fake_root[100];          /* a pretend /sys for the USB list */
extern int fake_opens, fake_leaks;
void fake_plug(int node, const FakeCam *how);
void fake_unplug(int node);
#endif
