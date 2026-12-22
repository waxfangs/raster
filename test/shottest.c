/* TEST ONLY: never part of the Brick Pro build. Linked with the real app (make shottest)
 * to make a scripted run repeatable. The app's own files aren't changed: the linker sends
 * a few of its calls here instead (-Wl,--wrap in the Makefile).
 *   - the clock moves exactly one 30th of a second per picture, however slow the computer is
 *   - SURPRISE and nudge pick the same "random" things every time
 *   - live playback waits for each frame of the clip, as recording already does
 * So this shows how things look, not how fast they run on the Brick. */
#include <stdint.h>
#include <unistd.h>
#include <SDL.h>
#include "../video.h"

static volatile Uint64 ticks = 1;

Uint64 __wrap_SDL_GetPerformanceFrequency(void) { return 1000000000u; }
Uint64 __wrap_SDL_GetPerformanceCounter(void) { return ticks; }

void __real_SDL_GL_SwapWindow(SDL_Window *w);
void __wrap_SDL_GL_SwapWindow(SDL_Window *w)
{
    __real_SDL_GL_SwapWindow(w);
    ticks += 33333334u;
    usleep(8000);              /* a breath for the threads that read clips and pictures for CLIPS */
}

void __real_srand(unsigned s);
void __wrap_srand(unsigned s) { (void)s; __real_srand(12); }

int __real_video_frame(Video *v, double t, int wait_ms, const uint8_t **rgba);
int __wrap_video_frame(Video *v, double t, int wait_ms, const uint8_t **rgba)
{
    if (t > 1e6) return __real_video_frame(v, t, wait_ms, rgba);     /* CLIPS' previews: "anything you have" */
    return __real_video_frame(v, t, wait_ms < 2500 ? 2500 : wait_ms, rgba);
}
