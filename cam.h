/* RASTER - live video from a USB camera (Linux V4L2: MJPEG and YUYV).
 *
 * One thread does everything that can take time: it looks for a camera (all the time, so
 * one can be plugged in or switched to PC Camera while RASTER runs), starts it, and makes
 * each picture the engine's size. RASTER always gets the newest whole picture and never
 * waits for the camera. Unplugging only means no new pictures until it's back. */
#ifndef RASTER_CAM_H
#define RASTER_CAM_H
#include <stdint.h>

typedef struct {
    int found;               /* a camera is plugged in and offers live video */
    int live;                /* pictures are coming in */
    int failed;              /* it's there, but no way of asking gives a picture */
    int no_driver;           /* USB says it's a camera, but the system made no video device for it */
    int bad_format;          /* it's there, but only in formats RASTER can't read */
    int drive;               /* a USB drive is plugged in: maybe the camera, showing its saved files */
    char name[64], mode[64]; /* mode: "640 x 480, 30 fps, MJPEG", "" until it's chosen */
} CamInfo;

enum { CAM_MIRROR = 1, CAM_FLIP = 2 };

int cam_start(int w, int h);                /* starts looking; 0 if it can't (RASTER works without) */
void cam_want(int on, int steady);          /* on: RASTER is showing it. steady: recording, don't try other sizes now */
void cam_turn(int bits);                    /* CAM_MIRROR, CAM_FLIP */
void cam_info(CamInfo *o);
int cam_frame(const uint8_t **rgba);        /* 1 and the newest picture (w x h RGBA, good until the next call), or 0: nothing new */
void cam_stats(char *buf, int n);           /* since the last call */
void cam_stop(void);

#endif
