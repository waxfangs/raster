/* Checks cam.c with a pretend camera (fakecam.h): finding it, MJPEG and YUYV, odd sizes,
 * broken pictures, unplugging and plugging back in, slow ones, and no camera at all.
 *   make camtest && ./camtest */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "../cam.h"
#include "../log.h"
#include "fakecam_ctl.h"

#define W 640
#define H 480
#define MJ V4L2_PIX_FMT_MJPEG
#define YU V4L2_PIX_FMT_YUYV
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static double cpu_s(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static const uint8_t *px;
static int torn;

/* the number of the picture is the brightness top left; every part of that square must agree, or it's torn */
static int at(int x, int y, int c) { return px[(y * W + x) * 4 + c]; }
static int odd_size;                                             /* the square top left is partly cut off then */
static void whole(void)
{
    int a = at(20, 20, 1);
    if (!odd_size) for (int y = 20; y < 100; y += 16) for (int x = 20; x < 130; x += 10) if (abs(at(x, y, 1) - a) > 3) { torn++; return; }
    /* the ramp at the bottom left to right, and the gray level */
    int l = at(30, 470, 1), r = at(600, 470, 1);
    if (r - l < 60 && at(30, 470, 0) < l + 60) { torn++; }       /* (much redder: the moving bar is just passing there) */
}

/* watches for a while; returns how many new pictures came */
static int watch(double secs, int stop_at_first)
{
    double until = now_s() + secs;
    int n = 0;
    while (now_s() < until) {
        const uint8_t *p;
        if (cam_frame(&p)) { px = p; n++; whole(); if (stop_at_first) return n; }
        usleep(5000);
    }
    return n;
}
static CamInfo info(void) { CamInfo i; cam_info(&i); return i; }
static int wait_found(int want, double s) { double u = now_s() + s; while (now_s() < u) { if (info().found == want) return 1; usleep(20000); } return 0; }
static void away(int node) { fake_unplug(node); cam_want(0, 0); wait_found(0, 4); usleep(100000); }

int main(void)
{
    nlog_open("camtest-log.txt");
    nlog("(all of this is about pretend cameras)");
    CHECK(cam_start(W, H), "cam_start");
    const uint8_t *p = NULL;

    /* no camera */
    double c0 = cpu_s();
    cam_want(1, 0);
    CHECK(watch(2, 0) == 0, "no camera: no pictures");
    CHECK(!info().found && !info().live && !info().drive, "no camera: nothing found");
    printf("looking for a camera costs %.2f%% of one processor\n", (cpu_s() - c0) / 2 * 100);
    cam_want(0, 0);

    /* MJPEG, behind a device that isn't a camera and next to an empty one; found while running */
    FakeCam chip = { .driver = "sunxi-vin", .mode = { { YU, 640, 480, 30 } }, .nmodes = 1 };
    FakeCam empty = { .meta = 1 };
    FakeCam mj = { .name = "Keychain\x01 Cam ", .mode = { { MJ, 1280, 720, 30 }, { MJ, 640, 480, 30 }, { MJ, 320, 240, 30 }, { YU, 640, 480, 15 }, { V4L2_PIX_FMT_H264, 640, 480, 30 } }, .nmodes = 5, .busy_opens = 2 };
    fake_plug(0, &chip); fake_plug(2, &empty); fake_plug(1, &mj);
    CHECK(wait_found(1, 5), "found (after two tries that failed)");
    CHECK(fakecam[0].starts == 0, "the Brick's own chip isn't started");
    CHECK(!strcmp(info().name, "Keychain Cam"), "name cleaned up: \"%s\"", info().name);
    CHECK(fakecam[1].starts == 0, "not started before it's wanted");
    cam_want(1, 0);
    int n = watch(3, 0);
    CHECK(n > 65, "about 30 a second, got %d in 3 s", n);
    CHECK(fakecam[1].now_w == 640 && fakecam[1].now_fmt == MJ, "chose 640x480 MJPEG, got %dx%d", fakecam[1].now_w, fakecam[1].now_h);
    CHECK(!strcmp(info().mode, "640 x 480, 30 fps, MJPEG") || info().mode[0], "mode text: %s", info().mode);
    printf("mode: %s\n", info().mode);
    CHECK(!torn, "no torn pictures (%d)", torn);
    CHECK(at(600, 40, 0) > at(600, 40, 1) + 60 && at(600, 40, 0) > at(600, 40, 2) + 60, "red is red, top right (%d %d %d)", at(600, 40, 0), at(600, 40, 1), at(600, 40, 2));

    /* a slow screen gets the newest picture, not a queue of old ones */
    int count0 = 0;
    for (int i = 0; i < 5; i++) { usleep(400000); if (cam_frame(&p)) px = p; count0 = fakecam[1].count % 100; }
    int shown = (at(40, 40, 1) - 16 + 1) / 2;                 /* JPEG: full range */
    int late = (count0 - shown + 100) % 100;
    CHECK(late <= 3, "after a wait the picture is the newest (%d behind: %d of %d)", late, shown, count0);

    /* mirror and flip */
    cam_turn(CAM_MIRROR); usleep(200000); watch(.3, 0); torn = 0;
    CHECK(at(40, 40, 0) > at(40, 40, 1) + 60, "mirror: red on the left");
    cam_turn(CAM_FLIP); usleep(200000); cam_frame(&p); watch(.2, 0);
    CHECK(at(600, 440, 0) > at(600, 440, 1) + 60, "flip: red at the bottom");
    cam_turn(CAM_MIRROR | CAM_FLIP); usleep(200000); cam_frame(&p); watch(.2, 0);
    CHECK(at(40, 440, 0) > at(40, 440, 1) + 60, "both: red bottom left");
    cam_turn(0); usleep(200000); cam_frame(&p); watch(.2, 0); torn = 0;

    /* unplug while it runs: last picture stays, then back again, as another number */
    uint8_t keep[4]; memcpy(keep, px + 4 * (W * 40 + 40), 4);
    fake_unplug(1);
    CHECK(wait_found(0, 3), "unplugged: noticed");
    watch(.5, 0);
    CHECK(!info().live, "unplugged: not live");
    memcpy(keep, px + 4 * (W * 40 + 40), 4);
    usleep(300000);
    CHECK(!memcmp(keep, px + 4 * (W * 40 + 40), 4), "the last picture stays");
    for (int i = 0; i < 6; i++) { fake_plug(3, &mj); usleep(150000); fake_unplug(3); usleep(120000); }   /* choosing PC Camera: comes and goes */
    fake_plug(3, &mj);
    CHECK(watch(6, 1), "plugged back in: pictures again by itself");
    CHECK(info().live, "live again");
    away(3);

    /* the same number again at once */
    cam_want(1, 0);
    fake_plug(1, &mj); watch(4, 1); fake_unplug(1); fake_plug(1, &mj);
    usleep(300000);
    CHECK(watch(6, 0) > 60, "out and in again at once: carries on");
    away(1);

    /* YUYV only, with a 320x240 that's faster */
    FakeCam yu = { .name = "YUYV Cam", .mode = { { YU, 640, 480, 10 }, { YU, 320, 240, 30 }, { YU, 160, 120, 30 } }, .nmodes = 3 };
    fake_plug(1, &yu); cam_want(1, 0); torn = 0;
    n = watch(4, 0);
    CHECK(n > 60 && !torn, "YUYV: %d pictures, %d torn", n, torn);
    CHECK(fakecam[1].now_w == 320, "YUYV: the faster 320x240, got %d", fakecam[1].now_w);
    CHECK(at(600, 40, 0) > at(600, 40, 1) + 60, "YUYV: red is red");
    away(1);

    /* odd sizes, one at a time */
    static const FakeMode odd[] = { { MJ, 322, 242, 25 }, { MJ, 176, 144, 30 }, { MJ, 1600, 1200, 15 }, { MJ, 1280, 720, 30 }, { MJ, 333, 251, 30 }, { MJ, 240, 320, 30 },
                                    { YU, 352, 288, 30 }, { YU, 162, 122, 30 }, { YU, 1280, 720, 10 } };
    odd_size = 1;
    for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); i++) {
        FakeCam o = { .name = "Odd Cam", .mode = { odd[i] }, .nmodes = 1 };
        fake_plug(1, &o); cam_want(1, 0); torn = 0;
        CHECK(watch(5, 1) && !torn, "odd size %dx%d %s%s", odd[i].w, odd[i].h, odd[i].fmt == MJ ? "MJPEG" : "YUYV", torn ? ": torn" : "");
        away(1);
    }
    odd_size = 0;

    /* broken pictures of every kind among good ones, both formats */
    for (int k = 0; k < 2; k++) {
        FakeCam b = { .name = "Broken Cam", .mode = { { k ? YU : MJ, 640, 480, 30 } }, .nmodes = 1, .bad_every = 2 };
        fake_plug(1, &b); cam_want(1, 0); torn = 0;
        n = watch(5, 0);
        char t[200]; cam_stats(t, sizeof(t));
        printf("broken, %s: %d shown, %d torn | %s\n", k ? "YUYV" : "MJPEG", n, torn, t);
        CHECK(n > 40, "broken pictures skipped, good ones shown (%d)", n);
        CHECK(torn == 0, "no broken picture shown (%d)", torn);
        CHECK(fakecam[1].starts == 1, "broken pictures don't restart it (%d)", fakecam[1].starts);
        away(1);
    }

    /* a camera that never sends end marks */
    FakeCam ne = { .name = "No End Cam", .mode = { { MJ, 320, 240, 30 } }, .nmodes = 1, .no_end = 1 };
    fake_plug(1, &ne); cam_want(1, 0); torn = 0;
    CHECK(watch(3, 0) > 30 && !torn, "no end marks: shown anyway");
    away(1);

    /* the first choice won't start (not enough USB room): the next one */
    FakeCam nospc = mj; nospc.max_start_area = 320 * 240; nospc.busy_opens = 0;
    fake_plug(1, &nospc); cam_want(1, 0);
    CHECK(watch(5, 1) && fakecam[1].now_w == 320, "can't start 640x480: uses 320x240");
    away(1);

    /* it doesn't list its sizes */
    FakeCam ns = { .name = "Silent Cam", .mode = { { YU, 320, 240, 30 } }, .nmodes = 1, .no_sizes = 1 };
    fake_plug(1, &ns); cam_want(1, 0);
    CHECK(watch(4, 1), "no list of sizes: works");
    away(1);

    /* slower than it says: tries the small size, finds it no better, goes back; not while recording */
    FakeCam slow = { .name = "Dark Room Cam", .mode = { { MJ, 640, 480, 30 }, { MJ, 320, 240, 30 } }, .nmodes = 2, .real_fps = 12 };
    fake_plug(1, &slow); cam_want(1, 1);
    watch(7, 0);
    CHECK(fakecam[1].starts == 1, "slow, recording: left alone");
    away(1);
    fake_plug(1, &slow); cam_want(1, 0);
    watch(15, 0);
    CHECK(fakecam[1].starts == 3 && fakecam[1].now_w == 640, "slow: tried small, went back (%d starts, %d)", fakecam[1].starts, fakecam[1].now_w);
    away(1);

    /* it stops sending, then carries on */
    FakeCam st = { .name = "Sleepy Cam", .mode = { { MJ, 640, 480, 30 } }, .nmodes = 1 };
    fake_plug(1, &st); cam_want(1, 0); watch(2, 0);
    fakecam[1].stall = 1; watch(5, 0);
    CHECK(!info().live || fakecam[1].starts > 1, "stopped sending: noticed");
    fakecam[1].stall = 0;
    CHECK(watch(6, 1), "and back when it sends again");
    away(1);

    /* quiet for a long time after running well: the same size again, and still no broken pictures */
    FakeCam qu = { .name = "Quiet Cam", .mode = { { MJ, 640, 480, 30 }, { MJ, 320, 240, 30 }, { MJ, 160, 120, 30 } }, .nmodes = 3, .bad_every = 2, .bad_kind = 2 };
    fake_plug(1, &qu); cam_want(1, 0); watch(7, 0);
    fakecam[1].stall = 1; watch(32, 0);
    CHECK(info().failed && !info().live, "quiet for long: said so");
    fakecam[1].stall = 0; torn = 0;
    CHECK(watch(6, 1), "quiet for long: back by itself");
    n = watch(3, 0);
    CHECK(fakecam[1].now_w == 640, "quiet for long: the same size again, got %d", fakecam[1].now_w);
    CHECK(n > 25 && n < 60, "quiet for long: broken pictures still left out (%d shown)", n);
    CHECK(!info().failed, "quiet for long: no complaint any more");
    away(1);

    /* slow to wake up at the very start: broken pictures are still left out afterwards */
    FakeCam wa = { .name = "Waking Cam", .mode = { { MJ, 640, 480, 30 } }, .nmodes = 1, .bad_every = 2, .bad_kind = 2, .stall = 1 };
    fake_plug(1, &wa); cam_want(1, 0); watch(18, 0);
    fakecam[1].stall = 0; watch(6, 1);
    n = watch(3, 0);
    CHECK(n > 25 && n < 60, "slow to wake up: broken pictures left out (%d shown)", n);
    /* closed for a while, then opened: not an old picture first */
    cam_want(0, 0); sleep(6);
    fakecam[1].stall = 1; cam_want(1, 0);
    CHECK(watch(1, 1) == 0, "opened again: no old picture first");
    away(1);

    fake_plug(1, &st); cam_want(1, 0); watch(2, 1);
    /* not wanted any more: it's stopped, after a little while */
    cam_want(0, 0); sleep(5);
    CHECK(fake_opens == 0, "not wanted: closed");
    cam_want(1, 0);
    CHECK(watch(2, 1), "wanted again: starts again");
    away(1);

    /* only half pictures, always: nothing at first, then better than nothing */
    FakeCam half = { .name = "Half Cam", .mode = { { YU, 640, 480, 30 } }, .nmodes = 1, .all_short = 1 };
    fake_plug(1, &half); cam_want(1, 0);
    CHECK(watch(13, 1), "only half pictures: shown in the end");
    away(1);

    /* formats RASTER can't read */
    FakeCam h264 = { .name = "H264 Cam", .mode = { { V4L2_PIX_FMT_H264, 640, 480, 30 } }, .nmodes = 1 };
    fake_plug(1, &h264); usleep(1500000);
    CHECK(!info().found && info().bad_format, "H.264 only: said so");
    fake_unplug(1);

    /* the USB list: the camera as a drive, then as a camera with no driver */
    char t[1600];
    snprintf(fake_root, sizeof(fake_root), "/tmp/fakeroot-%d", (int)getpid());
    snprintf(t, sizeof(t), "mkdir -p %s/sys/bus/usb/devices/1-1 %s/sys/bus/usb/devices/1-1:1.0 && cd %s/sys/bus/usb/devices && echo 1234 > 1-1/idVendor && echo 5678 > 1-1/idProduct && echo 480 > 1-1/speed && echo Mini DV > 1-1/product && echo 08 > 1-1:1.0/bInterfaceClass", fake_root, fake_root, fake_root);
    CHECK(system(t) == 0, "pretend /sys");
    sleep(2);
    CHECK(info().drive, "camera showing its files: seen as a drive");
    snprintf(t, sizeof(t), "echo 0e > %s/sys/bus/usb/devices/1-1:1.0/bInterfaceClass", fake_root);
    CHECK(system(t) == 0, "pretend /sys 2");
    sleep(5);
    CHECK(!info().drive && info().no_driver, "a camera with no driver: said so");
    snprintf(t, sizeof(t), "rm -rf %s", fake_root);
    CHECK(system(t) == 0, "clean up");

    /* out and in, over and over, at random moments */
    srand(5);
    for (int i = 0; i < 40; i++) { cam_want(i % 5 != 0, 0); fake_plug(1 + i % 3, i % 2 ? &mj : &yu); watch((rand() % 500) / 1000.0, 0); fake_unplug(1 + i % 3); usleep(rand() % 60000); }
    cam_want(1, 0);
    fake_plug(1, &mj);
    CHECK(watch(6, 1), "still works after 40 times out and in");

    double t0 = now_s();
    cam_stop();
    CHECK(now_s() - t0 < 1, "stops quickly (%.2f s)", now_s() - t0);
    CHECK(fake_opens == 0 && fake_leaks == 0, "everything closed (%d open, %d left mapped)", fake_opens, fake_leaks);
    nlog_close();
    if (fails) printf("%d of %d FAILED\n", fails, checks); else printf("camera: all %d checks passed\n", checks);
    return fails != 0;
}
