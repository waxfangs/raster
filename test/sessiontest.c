/* RASTER - where you left off: session.cfg written and read back, and a broken one ignored */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "../looks.h"

static int bad;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); bad = 1; } } while (0)

int main(void)
{
    const char *f = "/tmp/raster-session-test.cfg";
    Proc a[PR_COUNT], b[PR_COUNT];
    for (int p = 0; p < PR_COUNT; p++) { proc_default(p, &a[p]); a[p].on = p % 2; a[p].x = .25f; a[p].amt = .5f; }
    a[PR_FEED].v[ROW_WOBBLE(&PROC_DEF[PR_FEED])] = 4;                 /* WOBBLE TAP */
    CHECK(session_save(f, a, "rec:rs_003.mp4", "camera"), "save");
    char c[300], bn[300];
    CHECK(session_load(f, b, c, sizeof(c), bn, sizeof(bn)), "load");
    CHECK(!strcmp(c, "rec:rs_003.mp4"), "clip name");
    CHECK(!strcmp(bn, "camera"), "clip B name");
    for (int p = 0; p < PR_COUNT; p++) {
        CHECK(b[p].on == a[p].on && b[p].x == a[p].x && b[p].amt == a[p].amt, PROC_DEF[p].name);
        for (int r = 0; r < MAX_ROWS; r++) CHECK(b[p].v[r] == a[p].v[r], "settings rows");
    }
    CHECK(session_save(f, a, "clip:a name with spaces.mov", ""), "save 2");
    session_load(f, b, c, sizeof(c), bn, sizeof(bn));
    CHECK(!strcmp(c, "clip:a name with spaces.mov") && !bn[0], "spaces, no clip B");
    FILE *w = fopen(f, "w"); fputs("garbage\n1 FBK 1 2 3\n", w); fclose(w);
    memcpy(b, a, sizeof(a));
    CHECK(!session_load(f, b, c, sizeof(c), bn, sizeof(bn)), "a broken file is ignored");
    CHECK(!memcmp(b, a, sizeof(a)), "and changes nothing");
    unlink(f);
    CHECK(!session_load(f, b, c, sizeof(c), bn, sizeof(bn)), "no file");
    puts(bad ? "session: FAILED" : "session: all good");
    return bad;
}
