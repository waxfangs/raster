.RECIPEPREFIX = >
CC     ?= gcc
CFLAGS ?= -O2
CFLAGS += -Wall -Wextra -std=gnu99
ifeq ($(shell uname -m),aarch64)
CFLAGS += -mcpu=cortex-a53
endif
FF  ?= third/ffmpeg-arm64
SRC  = main.c engine.c looks.c gl.c hud.c video.c rec.c snap.c log.c bloop.c cam.c
FFLIBS = $(FF)/lib/libavformat.a $(FF)/lib/libavcodec.a $(FF)/lib/libswscale.a $(FF)/lib/libavutil.a

raster: $(SRC) $(wildcard *.h)
> $(CC) $(CFLAGS) $(shell sdl2-config --cflags) -I$(FF)/include -o $@ $(SRC) $(FFLIBS) $(shell sdl2-config --libs) -ldl -lpthread -lm

# the Brick Pro's own system: copy the Apps folder onto the SD card
trimui: raster
> rm -rf dist && mkdir -p dist/Apps/RASTER/clips dist/Apps/RASTER/recordings dist/Apps/RASTER/snapshots
> cp -r raster README.txt licenses trimui/launch.sh trimui/config.json trimui/icon.png trimui/controls.cfg dist/Apps/RASTER/
> cp trimui/clips-readme.txt dist/Apps/RASTER/clips/README.txt
> cp trimui/recordings-readme.txt dist/Apps/RASTER/recordings/README.txt
> cp trimui/snapshots-readme.txt dist/Apps/RASTER/snapshots/README.txt
> chmod +x dist/Apps/RASTER/raster dist/Apps/RASTER/launch.sh

# every look, through the real shaders, without a screen (needs Mesa EGL)
enginetest: test/enginetest.c engine.c looks.c gl.c engine.h glmini.h
> $(CC) -O2 -Wall -o $@ test/enginetest.c engine.c looks.c gl.c -ldl -lm

# KEY's B LOOP on its own: filling, wrapping, bounce, memory
blooptest: test/blooptest.c bloop.c bloop.h
> $(CC) -O2 -Wall -Wextra -std=gnu99 -o $@ test/blooptest.c bloop.c -lm

# the camera with a pretend one: both formats, odd sizes, broken pictures, unplugging
camtest: test/camtest.c test/fakecam.h test/fakecam_ctl.h cam.c cam.h video.c video.h log.c
> $(CC) -O2 -g -Wall -Wextra -std=gnu99 -DCAM_FAKE $(CAMTEST_FLAGS) -I. -I$(FF)/include -o $@ test/camtest.c cam.c video.c log.c $(FFLIBS) -lpthread -lm

# the screenshot test: the whole app without a screen, driven by test/shots.txt, pictures in
# shots/ (needs Mesa, SDL 2, Python with Pillow, and FF pointing at an FFmpeg for this computer).
# test/shottest.c stands in for the clock and the dice, so every run gives the same pictures.
WRAP = -Wl,--wrap=SDL_GetPerformanceCounter,--wrap=SDL_GetPerformanceFrequency,--wrap=SDL_GL_SwapWindow,--wrap=srand,--wrap=video_frame
shottest: $(SRC) test/shottest.c $(wildcard *.h)
> $(CC) $(CFLAGS) -DRASTER_TEST $(shell sdl2-config --cflags) -I$(FF)/include -o $@ $(SRC) test/shottest.c $(WRAP) $(FFLIBS) $(shell sdl2-config --libs) -ldl -lpthread -lm

shotclips: test/shotclips.c rec.c rec.h video.c video.h log.c
> $(CC) -O2 -Wall -Wextra -std=gnu99 -I$(FF)/include -o $@ test/shotclips.c rec.c video.c log.c $(FFLIBS) -lpthread -lm

shots: shottest shotclips
> python3 test/shots.py --out shots

clean:
> rm -rf raster dist enginetest blooptest camtest shottest shotclips shots

.PHONY: trimui clean shots
