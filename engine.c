/* RASTER - the picture engine (see engine.h) */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "engine.h"

/* ---------- the processes and their settings ---------- */

#define WOBBLE_ROWS \
    { "WOBBLE", ROW_CHOICE, 5, { "OFF", "SLOW", "MEDIUM", "FAST", "TAP" } }, \
    { "WOBBLE SHAPE", ROW_CHOICE, 4, { "SINE", "SQUARE", "SAW", "NOISE" } }, \
    { "WOBBLE MOVES", ROW_CHOICE, 4, { "MAIN", "SECOND", "BOTH", "AMOUNT" } }, \
    { "WOBBLE FROM", ROW_CHOICE, 3, { "CLOCK", "CHAIN", "PICTURE" } }
#define SPIN_ROW { "SPIN", ROW_CHOICE, 4, { "STILL", "SLOW", "MEDIUM", "FAST" } }

const ProcDef PROC_DEF[PR_COUNT] = {
    { "CLP", "CLIP", "SPEED", "-", "-", 5, {
        { "PLAY", ROW_CHOICE, 3, { "FORWARD", "REVERSE", "BOUNCE" } },
        WOBBLE_ROWS } },
    { "TIM", "TIME", "SPAN", "BANDS", "OFFSET", 6, {
        { "SHAPE", ROW_CHOICE, 6, { "SWEEP X", "SWEEP Y", "RADIAL", "BRIGHT", "DARK", "WAVES" } },
        { "BLEND", ROW_CHOICE, 2, { "SMOOTH", "STEPPED" } },
        WOBBLE_ROWS } },
    { "PAT", "PATTERN", "SCALE", "EDGE", "TURN/PHASE", 8, {
        { "SHAPE", ROW_CHOICE, 7, { "WAVES", "RINGS", "SPIRAL", "CHECKER", "DOTS", "NOISE", "PLASMA" } },
        { "USE", ROW_CHOICE, 3, { "MIX IN", "BEND", "MATTE ONLY" } },
        { "BLEND", ROW_CHOICE, 5, { "ADD", "MULTIPLY", "SCREEN", "DIFFERENCE", "OVER" } },
        { "MOTION", ROW_CHOICE, 4, { "STILL", "SLOW", "MEDIUM", "FAST" } },
        WOBBLE_ROWS } },
    { "GEO", "GEO", "TURN", "ZOOM", "PAN", 8, {
        { "TILE", ROW_CHOICE, 6, { "1", "2 x 2", "3 x 3", "4 x 4", "6 x 6", "8 x 8" } },
        { "PIXELATE", ROW_CHOICE, 6, { "OFF", "2", "4", "8", "16", "32" } },
        { "EDGES", ROW_CHOICE, 4, { "WRAP", "MIRROR", "STRETCH", "BLACK" } },
        SPIN_ROW,
        WOBBLE_ROWS } },
    { "MIR", "MIRROR", "ANGLE", "ZOOM", "CENTER", 7, {
        { "MODE", ROW_CHOICE, 6, { "LEFT > RIGHT", "RIGHT > LEFT", "TOP > BOTTOM", "BOTTOM > TOP", "QUARTERS", "KALEIDOSCOPE" } },
        { "SLICES", ROW_CHOICE, 8, { "2", "3", "4", "5", "6", "8", "12", "16" } },
        SPIN_ROW,
        WOBBLE_ROWS } },
    { "BND", "BEND", "STRENGTH", "SCALE", "DIRECTION", 7, {
        { "BENT BY", ROW_CHOICE, 5, { "EDGES", "BRIGHTNESS", "WAVES", "NOISE", "COLOR" } },
        { "EDGES", ROW_CHOICE, 3, { "WRAP", "MIRROR", "STRETCH" } },
        { "MOTION", ROW_CHOICE, 4, { "STILL", "SLOW", "MEDIUM", "FAST" } },
        WOBBLE_ROWS } },
    { "KEY", "KEY", "LEVEL", "SOFT", "B POSITION", 8, {
        { "B FROM", ROW_CHOICE, 5, { "CLIP B", "ECHO", "PATTERN", "B LOOP", "B BOUNCE" } },
        { "KEY BY", ROW_CHOICE, 5, { "B LIGHT", "B DARK", "B COLOR", "PATTERN", "NONE" } },
        { "BLEND", ROW_CHOICE, 6, { "NORMAL", "ADD", "MULTIPLY", "SCREEN", "DIFFERENCE", "OVERLAY" } },
        { "HOLD B", ROW_CHOICE, 2, { "OFF", "ON" } },
        WOBBLE_ROWS } },
    { "GLT", "GLITCH", "AMOUNT", "RATE", "-", 8, {
        { "MODE", ROW_CHOICE, 5, { "PIXEL SORT", "BLOCK SHIFT", "MOSH SMEAR", "DITHER", "TAPE" } },
        { "DIRECTION", ROW_CHOICE, 4, { "RIGHT", "LEFT", "DOWN", "UP" } },
        { "SIZE", ROW_CHOICE, 3, { "FINE", "MEDIUM", "CHUNKY" } },
        { "DITHER COLOR", ROW_CHOICE, 3, { "RGB", "MONO", "DUOTONE" } },
        WOBBLE_ROWS } },
    { "FBK", "FEEDBACK", "ROTATE", "ZOOM", "DRIFT", 8, {
        { "MIX", ROW_CHOICE, 5, { "BLEND", "KEY LIGHT", "KEY DARK", "ADD", "DIFFERENCE" } },
        { "KEY LEVEL", ROW_LEVEL, 0, { 0 } },
        { "HUE DRIFT", ROW_CHOICE, 5, { "OFF", "+1", "+4", "+12", "-4" } },
        { "EDGES", ROW_CHOICE, 4, { "WRAP", "MIRROR", "STRETCH", "BLACK" } },
        WOBBLE_ROWS } },
    { "SCN", "SCAN", "HEIGHT", "LINES", "TILT", 8, {
        { "MODE", ROW_CHOICE, 4, { "HORIZONTAL", "VERTICAL", "GRID", "RINGS" } },
        { "LINE COLOR", ROW_CHOICE, 4, { "PICTURE", "WHITE", "GREEN", "AMBER" } },
        { "LINE", ROW_CHOICE, 3, { "THIN", "MEDIUM", "THICK" } },
        { "BEHIND", ROW_CHOICE, 3, { "BLACK", "DIM PICTURE", "PICTURE" } },
        WOBBLE_ROWS } },
    { "COL", "COLOR", "HUE", "DEPTH", "SHIFT", 6, {
        { "MODE", ROW_CHOICE, 5, { "HUE + SAT", "PALETTE", "POSTERIZE", "SOLARIZE", "RGB SPLIT" } },
        { "CYCLE", ROW_CHOICE, 3, { "OFF", "SLOW", "FAST" } },
        WOBBLE_ROWS } },
};

void proc_default(int p, Proc *o)
{
    memset(o, 0, sizeof(*o));
    o->amt = 1.f;
    switch (p) {
    case PR_CLIP:  o->x = .5f;  o->y = .5f;  break;
    case PR_TIME:  o->x = .5f;  o->y = 0.f;  break;
    case PR_PAT:   o->x = .3f;  o->y = .2f;  o->amt = .5f; o->v[3] = 1; break;
    case PR_GEO:   o->x = .5f;  o->y = .5f;  break;
    case PR_MIR:   o->x = 0.f;  o->y = .5f;  o->v[0] = 5; o->v[1] = 4; break;
    case PR_BEND:  o->x = .25f; o->y = .3f; o->v[2] = 1; break;
    case PR_KEY:   o->x = .5f;  o->y = .2f;  o->v[KEY_ROW_FROM] = KEY_FROM_ECHO; break;
    case PR_GLT:   o->x = .4f;  o->y = .5f;  o->v[2] = 1; break;
    case PR_FEED:  o->x = .58f; o->y = .75f; o->amt = .9f; o->v[0] = 1; o->v[1] = .45f; o->v[2] = 2; o->v[3] = 3; o->on = 1; break;
    case PR_SCAN:  o->x = .35f; o->y = .4f;  o->v[1] = 1; o->v[2] = 1; break;
    case PR_COLOR: o->x = 0.f;  o->y = .5f;  break;
    }
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

/* what the sticks turn into */
static int   time_bands(const Proc *p) { return 1 + (int)(p->y * 7.99f); }
static float feed_rot(float x) { float r = (x - .5f) * 2.f; return r * fabsf(r) * .08f; }         /* radians a frame */
static float feed_zoom(float y) { float z = (y - .5f) * 2.f; return powf(2.f, z * fabsf(z) * .12f); }
static float geo_rot(float x) { return (x - .5f) * 6.2832f; }
static float geo_zoom(float y) { return powf(4.f, (y - .5f) * 2.f); }                              /* 0.25x .. 4x */
static float mir_zoom(float y) { return powf(2.f, (y - .5f) * 2.f); }
static int   scan_lines(float y) { return 16 + (int)(y * 80.f); }
static int   dither_levels(float x) { return 2 + (int)(x * 6.99f); }
static int   dither_pixel(float y) { return 1 + (int)(y * 7.99f); }
static float glt_rate(float y) { return 1.f + y * y * 29.f; }                                      /* new blocks a second */

/* the middle is normal speed; left goes down to an eighth, right up to double */
float clip_speed(const Proc *p)
{
    float x = (p->x - .5f) * 2.f;
    if (fabsf(x) < .04f) x = 0;
    return powf(x < 0 ? 8.f : 2.f, x * p->amt);
}

const char *proc_xname(int p, const Proc *pr)
{
    if (p == PR_GLT) {
        static const char *n[5] = { "THRESHOLD", "AMOUNT", "SMEAR", "LEVELS", "AMOUNT" };
        return n[(int)pr->v[0] % 5];
    }
    return PROC_DEF[p].xname;
}

const char *proc_yname(int p, const Proc *pr)
{
    if (p == PR_GLT) {
        static const char *n[5] = { "LENGTH", "RATE", "MOTION", "PIXEL", "TRACKING" };
        return n[(int)pr->v[0] % 5];
    }
    return PROC_DEF[p].yname;
}

void proc_xtext(int p, const Proc *pr, char *b, int n)
{
    switch (p) {
    case PR_CLIP:  snprintf(b, n, "%.2fx", clip_speed(pr)); break;
    case PR_FEED:  snprintf(b, n, "%+.2f deg", feed_rot(pr->x) * 57.2958f); break;
    case PR_GEO:   snprintf(b, n, "%+.0f deg", geo_rot(pr->x) * pr->amt * 57.2958f); break;
    case PR_KEY:
        if ((int)pr->v[KEY_ROW_BY] == 2) snprintf(b, n, "%.0f deg", pr->x * 360);   /* B COLOR: LEVEL picks a hue */
        else snprintf(b, n, "%.0f%%", pr->x * 100);
        break;
    case PR_MIR:   snprintf(b, n, "%.0f deg", pr->x * 180); break;
    case PR_COLOR: snprintf(b, n, "%.0f deg", pr->x * 360); break;
    case PR_GLT:
        if ((int)pr->v[0] == 3) snprintf(b, n, "%d", dither_levels(pr->x));
        else snprintf(b, n, "%.0f%%", pr->x * 100);
        break;
    default:       snprintf(b, n, "%.0f%%", pr->x * 100); break;
    }
}

void proc_ytext(int p, const Proc *pr, char *b, int n)
{
    switch (p) {
    case PR_TIME:  snprintf(b, n, "%d", time_bands(pr)); break;
    case PR_FEED:  snprintf(b, n, "%.3fx", feed_zoom(pr->y)); break;
    case PR_GEO:   snprintf(b, n, "%.2fx", powf(geo_zoom(pr->y), pr->amt)); break;
    case PR_MIR:   snprintf(b, n, "%.2fx", mir_zoom(pr->y)); break;
    case PR_SCAN:  snprintf(b, n, "%d", scan_lines(pr->y)); break;
    case PR_GLT:
        if ((int)pr->v[0] == 3) snprintf(b, n, "%d px", dither_pixel(pr->y));
        else if ((int)pr->v[0] == 1) snprintf(b, n, "%.0f/s", glt_rate(pr->y));
        else snprintf(b, n, "%.0f%%", pr->y * 100);
        break;
    default:       snprintf(b, n, "%.0f%%", pr->y * 100); break;
    }
}

void proc_rowtext(int p, const Proc *pr, int r, char *b, int n)
{
    const Row *row = &PROC_DEF[p].row[r];
    if (row->type == ROW_LEVEL) snprintf(b, n, "%.0f%%", pr->v[r] * 100);
    else snprintf(b, n, "%s", row->choice[(int)pr->v[r] % row->n]);
}

/* does this settings row change anything right now? (rows that don't are shown dim) */
int proc_row_used(int p, const Proc *pr, int r)
{
    const ProcDef *d = &PROC_DEF[p];
    int w = (int)pr->v[ROW_WOBBLE(d)], m = (int)pr->v[0];
    if (r == ROW_WSHAPE(d)) return w && (int)pr->v[ROW_WFROM(d)] != 2;   /* PICTURE has no shape */
    if (r == ROW_WMOVES(d) || r == ROW_WFROM(d)) return w != 0;
    switch (p) {
    case PR_PAT:  return r != 2 || (int)pr->v[1] == 0;                    /* BLEND: only MIX IN */
    case PR_MIR:  return r != 1 || m == 5;                                /* SLICES: only KALEIDOSCOPE */
    case PR_KEY:  return r != KEY_ROW_HOLD || (int)pr->v[KEY_ROW_FROM] != KEY_FROM_PATTERN;
    case PR_GLT:  if (r == 1) return m < 2;                               /* DIRECTION: sort, block */
                  if (r == 2) return m < 3 || m == 4;                     /* SIZE: not dither */
                  if (r == 3) return m == 3;                              /* DITHER COLOR */
                  return 1;
    case PR_FEED: return r != 1 || m == 1 || m == 2;                      /* KEY LEVEL: the KEY mixes */
    }
    return 1;
}

/* ---------- shaders ---------- */

static const char *VS =
    "attribute vec2 a_pos;\n"
    "uniform vec4 u_xf;\n"                  /* uv = a_pos * xf.xy + xf.zw */
    "varying vec2 v_uv;\n"
    "void main(){ v_uv = a_pos * u_xf.xy + u_xf.zw; gl_Position = vec4(a_pos * 2.0 - 1.0, 0.0, 1.0); }\n";

static const char *FS_HEAD =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
    "varying vec2 v_uv;\n"
    "uniform float u_t;\n"
    "float luma(vec3 c){ return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
    "vec3 hue(vec3 c, float a){\n"
    "  vec3 q = mat3(0.299,0.596,0.211, 0.587,-0.274,-0.523, 0.114,-0.322,0.312) * c;\n"
    "  float ca = cos(a), sa = sin(a);\n"
    "  q.yz = vec2(q.y*ca - q.z*sa, q.y*sa + q.z*ca);\n"
    "  return mat3(1.0,1.0,1.0, 0.956,-0.272,-1.106, 0.621,-0.647,1.703) * q;\n"
    "}\n"
    "vec2 edge(vec2 uv, float m){\n"
    "  if (m < 0.5) return fract(uv);\n"
    "  if (m < 1.5) return 1.0 - abs(mod(uv, 2.0) - 1.0);\n"
    "  return clamp(uv, 0.0, 1.0);\n"
    "}\n"
    "float hash(vec2 p){ return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float vnoise(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);\n"
    "  return mix(mix(hash(i), hash(i+vec2(1.0,0.0)), f.x), mix(hash(i+vec2(0.0,1.0)), hash(i+vec2(1.0,1.0)), f.x), f.y); }\n";

static const char *FS_COPY =
    "uniform sampler2D u_in;\n"
    "void main(){ gl_FragColor = vec4(texture2D(u_in, v_uv).rgb, 1.0); }\n";

/* the same, with the dark parts lifted (only for the Brick's screen, never for recordings) */
static const char *FS_LIFT =
    "uniform sampler2D u_in;\n"
    "uniform float u_k;\n"
    "void main(){ vec3 c = texture2D(u_in, v_uv).rgb; gl_FragColor = vec4(mix(c, sqrt(c), u_k), 1.0); }\n";

/* a test picture for when there are no clips: bars, a ring and moving stripes */
static const char *FS_PATTERN =
    "void main(){\n"
    "  vec2 p = v_uv;\n"
    "  vec3 bars = vec3(step(0.5, fract(p.x*4.0)), step(0.5, fract(p.x*2.0)), step(0.5, fract(p.x*1.0)));\n"
    "  float ring = smoothstep(0.02, 0.0, abs(length((p-0.5)*vec2(1.333,1.0)) - 0.3 - 0.05*sin(u_t)));\n"
    "  float stripes = step(0.5, fract(p.y*12.0 + u_t*0.4));\n"
    "  vec3 c = mix(bars*0.8, vec3(stripes)*0.6, step(0.66, p.y));\n"
    "  c = mix(c, vec3(1.0, 0.69, 0.18), ring);\n"
    "  gl_FragColor = vec4(c, 1.0);\n"
    "}\n";

/* TIME: each pixel picks how far back to look, then reads that frame from the history atlas */
static const char *FS_TIME =
    "uniform sampler2D u_cur, u_atlas;\n"
    "uniform vec2 u_grid, u_inset, u_pos;\n"
    "uniform float u_cap, u_head, u_count, u_span, u_bands, u_amt, u_shape, u_smooth;\n"
    "vec3 frameAt(float i, vec2 uv){\n"
    "  i = mod(i, u_cap);\n"
    "  float col = mod(i, u_grid.x);\n"
    "  float row = floor(i / u_grid.x + 0.001);\n"
    "  return texture2D(u_atlas, (vec2(col, row) + clamp(uv, u_inset, 1.0 - u_inset)) / u_grid).rgb;\n"
    "}\n"
    "void main(){\n"
    "  vec3 cur = texture2D(u_cur, v_uv).rgb;\n"
    "  vec2 c = (v_uv - 0.5 - u_pos * 0.5) * vec2(1.333, 1.0);\n"
    "  float d;\n"
    "  if (u_shape < 0.5) d = fract(v_uv.x - u_pos.x * 0.5);\n"
    "  else if (u_shape < 1.5) d = fract(v_uv.y - u_pos.y * 0.5);\n"
    "  else if (u_shape < 2.5) d = clamp(length(c) * 1.6, 0.0, 1.0);\n"
    "  else if (u_shape < 3.5) d = luma(cur);\n"
    "  else if (u_shape < 4.5) d = 1.0 - luma(cur);\n"
    "  else d = 0.5 + 0.5 * sin(c.x * 9.0 + sin(c.y * 7.0 + u_t * 0.6) * 2.0 + u_t * 0.8);\n"
    "  if (u_bands > 1.5) d = 1.0 - abs(fract(d * u_bands * 0.5) * 2.0 - 1.0);\n"
    "  float delay = d * min(u_span, u_count - 1.0);\n"
    "  float fi = u_head - delay;\n"
    "  vec3 tc;\n"
    "  if (u_smooth > 0.5) { float i0 = floor(fi); tc = mix(frameAt(i0, v_uv), frameAt(i0 + 1.0, v_uv), fi - i0); }\n"
    "  else tc = frameAt(floor(fi + 0.5), v_uv);\n"
    "  gl_FragColor = vec4(mix(cur, tc, u_amt), 1.0);\n"
    "}\n";

/* BEND: move where each pixel reads from */
static const char *FS_BEND =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_px, u_pos;\n"
    "uniform float u_str, u_scale, u_src, u_edge, u_tm;\n"
    "void main(){\n"
    "  vec2 uv = v_uv, d;\n"
    "  float ang = u_pos.x * 3.14159;\n"
    "  vec2 dir = vec2(cos(ang), sin(ang));\n"
    "  mat2 rot = mat2(dir.x, dir.y, -dir.y, dir.x);\n"
    "  float f = mix(1.0, 16.0, u_scale * u_scale);\n"
    "  if (u_src < 0.5) {\n"
    "    vec2 r = u_px * mix(1.5, 24.0, u_scale);\n"
    "    float gx = luma(texture2D(u_in, uv + vec2(r.x, 0.0)).rgb) - luma(texture2D(u_in, uv - vec2(r.x, 0.0)).rgb);\n"
    "    float gy = luma(texture2D(u_in, uv + vec2(0.0, r.y)).rgb) - luma(texture2D(u_in, uv - vec2(0.0, r.y)).rgb);\n"
    "    d = rot * vec2(gx, gy) * 2.5;\n"
    "  } else if (u_src < 1.5) {\n"
    "    float l = luma(texture2D(u_in, uv).rgb);\n"
    "    d = dir * (l - 0.5) * 2.0 * (0.5 + u_scale);\n"
    "  } else if (u_src < 2.5) {\n"
    "    d = rot * vec2(sin((uv.y + u_pos.y) * f * 6.2832 + u_tm), sin((uv.x - u_pos.y) * f * 4.4 + u_tm * 1.3));\n"
    "  } else if (u_src < 3.5) {\n"
    "    vec2 q = uv * vec2(1.333, 1.0) * f + u_pos.y * 3.0;\n"
    "    d = rot * (vec2(vnoise(q + vec2(0.0, u_tm * 0.3)), vnoise(q + vec2(17.3, -u_tm * 0.3))) * 2.0 - 1.0);\n"
    "  } else {\n"
    "    d = rot * (texture2D(u_in, uv).rg - 0.5) * 2.0;\n"
    "  }\n"
    "  uv += d * u_str * 0.4;\n"
    "  gl_FragColor = vec4(texture2D(u_in, edge(uv, u_edge)).rgb, 1.0);\n"
    "}\n";

/* FEEDBACK: the last output, moved, turned, zoomed and hue-shifted, comes back in */
static const char *FS_FEED =
    "uniform sampler2D u_in, u_prev;\n"
    "uniform vec2 u_drift;\n"
    "uniform float u_rot, u_zoom, u_amt, u_mix, u_key, u_hue, u_edge;\n"
    "void main(){\n"
    "  vec3 inc = texture2D(u_in, v_uv).rgb;\n"
    "  vec2 p = (v_uv - 0.5) * vec2(1.333, 1.0) - u_drift * 0.012;\n"
    "  float c = cos(u_rot), s = sin(u_rot);\n"
    "  p = mat2(c, s, -s, c) * p / u_zoom;\n"
    "  vec2 fuv = p / vec2(1.333, 1.0) + 0.5;\n"
    "  vec3 fb = texture2D(u_prev, edge(fuv, u_edge)).rgb;\n"
    "  if (u_edge > 2.5 && (fuv.x < 0.0 || fuv.y < 0.0 || fuv.x > 1.0 || fuv.y > 1.0)) fb = vec3(0.0);\n"
    "  fb = clamp(hue(fb, u_hue), 0.0, 1.0);\n"
    "  float k = smoothstep(u_key - 0.06, u_key + 0.06, luma(inc));\n"
    "  vec3 o;\n"
    "  if (u_mix < 0.5) o = mix(inc, fb, u_amt * 0.94);\n"
    "  else if (u_mix < 1.5) o = mix(fb * u_amt, inc, k);\n"
    "  else if (u_mix < 2.5) o = mix(fb * u_amt, inc, 1.0 - k);\n"
    "  else if (u_mix < 3.5) o = inc * (1.0 - 0.6 * u_amt) + fb * u_amt * 0.9;\n"
    "  else o = abs(inc - fb * u_amt);\n"
    "  gl_FragColor = vec4(clamp(o, 0.0, 1.0), 1.0);\n"
    "}\n";

static const char *FS_COLOR =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_pos;\n"
    "uniform float u_h, u_y, u_mode, u_amt;\n"
    "void main(){\n"
    "  vec3 c = texture2D(u_in, v_uv).rgb, o;\n"
    "  float h = u_h * 6.2832;\n"
    "  if (u_mode < 0.5) { o = hue(c, h); o = mix(vec3(luma(o)), o, u_y * 2.0); }\n"
    "  else if (u_mode < 1.5) { float t = luma(c); o = 0.5 + 0.5 * cos(6.2832 * (t * mix(0.4, 3.0, u_y) + vec3(0.0, 0.33, 0.67) + u_h + u_pos.x * 0.5)); }\n"
    "  else if (u_mode < 2.5) { float n = floor(mix(2.0, 10.0, u_y)); o = hue(floor(c * n + 0.5) / n, h); }\n"
    "  else if (u_mode < 3.5) { vec3 m = step(vec3(u_y), c); o = hue(mix(c, 1.0 - c, m), h); }\n"
    "  else { vec2 off = (vec2(cos(h), sin(h)) * u_y * 0.04) + u_pos * 0.02;\n"
    "         o = vec3(texture2D(u_in, v_uv + off).r, c.g, texture2D(u_in, v_uv - off).b); }\n"
    "  gl_FragColor = vec4(mix(c, clamp(o, 0.0, 1.0), u_amt), 1.0);\n"
    "}\n";

/* flash limiter: no pixel may change by more than u_k in one frame, so feedback can't strobe */
static const char *FS_LIMIT =
    "uniform sampler2D u_in, u_prev;\n"
    "uniform float u_k;\n"
    "void main(){ vec3 a = texture2D(u_prev, v_uv).rgb, b = texture2D(u_in, v_uv).rgb;\n"
    "  gl_FragColor = vec4(a + clamp(b - a, -u_k, u_k), 1.0); }\n";


/* ---------- the new processes' shaders ---------- */

/* a plain mix of two pictures (pixel sort's memory, glitch's AMT) */
static const char *FS_MIX =
    "uniform sampler2D u_a, u_b;\n"
    "uniform float u_k;\n"
    "void main(){ gl_FragColor = vec4(mix(texture2D(u_a, v_uv).rgb, texture2D(u_b, v_uv).rgb, u_k), 1.0); }\n";

/* one frame out of the history, full size (KEY's ECHO) */
static const char *FS_TILE =
    "uniform sampler2D u_atlas;\n"
    "uniform vec2 u_grid, u_cell, u_inset;\n"
    "void main(){ gl_FragColor = vec4(texture2D(u_atlas, (u_cell + clamp(v_uv, u_inset, 1.0 - u_inset)) / u_grid).rgb, 1.0); }\n";

/* PATTERN: waves, shapes and noise, grey, soft to hard-edged */
static const char *FS_PAT =
    "uniform float u_scale, u_edge, u_shape, u_tm, u_rot, u_off;\n"
    "void main(){\n"
    "  vec2 q = (v_uv - 0.5) * vec2(1.333, 1.0);\n"
    "  float c = cos(u_rot), s = sin(u_rot);\n"
    "  q = mat2(c, s, -s, c) * q;\n"
    "  float f = mix(1.0, 40.0, u_scale * u_scale);\n"
    "  float ph = u_tm + u_off * 3.1416;\n"
    "  float v;\n"
    "  if (u_shape < 0.5) v = 0.5 + 0.5 * sin(q.x * f * 3.1416 + ph * 2.0);\n"
    "  else if (u_shape < 1.5) v = 0.5 + 0.5 * sin(length(q) * f * 6.2832 - ph * 2.0);\n"
    "  else if (u_shape < 2.5) v = 0.5 + 0.5 * sin(atan(q.y, q.x) * 3.0 + length(q) * f * 6.2832 - ph * 2.0);\n"
    "  else if (u_shape < 3.5) v = 0.5 + 0.5 * sin(q.x * f * 3.1416 + ph) * sin(q.y * f * 3.1416 - ph);\n"
    "  else if (u_shape < 4.5) { vec2 g = fract(q * f * 0.5 + vec2(ph * 0.1, 0.0)) - 0.5; v = clamp(1.0 - length(g) * 2.0, 0.0, 1.0); }\n"
    "  else if (u_shape < 5.5) { vec2 n = q * f * 0.5;\n"
    "    v = vnoise(n + vec2(ph * 0.3, -ph * 0.2)) * 0.55 + vnoise(n * 2.1 - vec2(ph * 0.4, 0.0)) * 0.3 + vnoise(n * 4.3 + ph * 0.2) * 0.15; }\n"
    "  else v = 0.5 + (sin(q.x * f * 2.0 + ph * 2.0) + sin(q.y * f * 1.7 - ph * 1.3) + sin((q.x + q.y) * f * 1.3 + ph)\n"
    "             + sin(length(q) * f * 2.5 - ph * 1.7)) * 0.125;\n"
    "  float w = mix(0.5, 0.004, u_edge);\n"
    "  v = smoothstep(0.5 - w, 0.5 + w, v);\n"
    "  gl_FragColor = vec4(vec3(v), 1.0);\n"
    "}\n";

/* PATTERN used on the picture: mixed in with a blend mode, or bending it */
static const char *FS_PATUSE =
    "uniform sampler2D u_in, u_pat;\n"
    "uniform vec2 u_px;\n"
    "uniform float u_use, u_blend, u_amt, u_ang;\n"
    "void main(){\n"
    "  if (u_use > 0.5) {\n"
    "    vec2 r = u_px * 2.0;\n"
    "    float v = texture2D(u_pat, v_uv).r;\n"
    "    float gx = texture2D(u_pat, v_uv + vec2(r.x, 0.0)).r - texture2D(u_pat, v_uv - vec2(r.x, 0.0)).r;\n"
    "    float gy = texture2D(u_pat, v_uv + vec2(0.0, r.y)).r - texture2D(u_pat, v_uv - vec2(0.0, r.y)).r;\n"
    "    vec2 d = vec2(gx, gy) * 6.0 + (v - 0.5) * vec2(cos(u_ang), sin(u_ang));\n"
    "    gl_FragColor = vec4(texture2D(u_in, edge(v_uv + d * u_amt * 0.08, 1.0)).rgb, 1.0);\n"
    "    return;\n"
    "  }\n"
    "  vec3 a = texture2D(u_in, v_uv).rgb, p = texture2D(u_pat, v_uv).rgb, o;\n"
    "  if (u_blend < 0.5) o = a + p;\n"
    "  else if (u_blend < 1.5) o = a * p;\n"
    "  else if (u_blend < 2.5) o = 1.0 - (1.0 - a) * (1.0 - p);\n"
    "  else if (u_blend < 3.5) o = abs(a - p);\n"
    "  else o = p;\n"
    "  gl_FragColor = vec4(mix(a, clamp(o, 0.0, 1.0), u_amt), 1.0);\n"
    "}\n";

/* GEO: pixelate, turn, zoom, pan, tile */
static const char *FS_GEO =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_pan, u_res;\n"
    "uniform float u_rot, u_zoom, u_tile, u_pix, u_edge;\n"
    "void main(){\n"
    "  vec2 uv = v_uv;\n"
    "  if (u_pix > 1.5) uv = (floor(uv * u_res / u_pix) + 0.5) * u_pix / u_res;\n"
    "  vec2 p = (uv - 0.5) * vec2(1.333, 1.0);\n"
    "  float c = cos(u_rot), s = sin(u_rot);\n"
    "  p = mat2(c, s, -s, c) * p / u_zoom - u_pan * vec2(0.667, 0.5);\n"
    "  vec2 w = p / vec2(1.333, 1.0) + 0.5, t = (w - 0.5) * u_tile + 0.5;\n"
    "  vec3 o = texture2D(u_in, edge(t, u_edge > 2.5 ? (u_tile > 1.5 ? 0.0 : 2.0) : u_edge)).rgb;\n"
    "  if (u_edge > 2.5 && (w.x < 0.0 || w.y < 0.0 || w.x > 1.0 || w.y > 1.0)) o = vec3(0.0);\n"
    "  gl_FragColor = vec4(o, 1.0);\n"
    "}\n";

/* MIRROR: halves, quarters, or a kaleidoscope, around a center that can move */
static const char *FS_MIR =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_ctr;\n"
    "uniform float u_ang, u_zoom, u_mode, u_n, u_amt;\n"
    "void main(){\n"
    "  vec2 ctr = 0.5 + u_ctr * 0.5;\n"
    "  vec2 p = (v_uv - ctr) * vec2(1.333, 1.0);\n"
    "  float c = cos(u_ang), s = sin(u_ang);\n"
    "  p = mat2(c, -s, s, c) * p;\n"
    "  if (u_mode < 0.5) p.x = -abs(p.x);\n"
    "  else if (u_mode < 1.5) p.x = abs(p.x);\n"
    "  else if (u_mode < 2.5) p.y = -abs(p.y);\n"
    "  else if (u_mode < 3.5) p.y = abs(p.y);\n"
    "  else if (u_mode < 4.5) p = -abs(p);\n"
    "  else { float r = length(p), a = atan(p.y, p.x), seg = 6.2832 / u_n;\n"
    "         a = mod(a, seg); a = abs(a - seg * 0.5); p = r * vec2(cos(a), sin(a)); }\n"
    "  p = mat2(c, s, -s, c) * p / u_zoom;\n"
    "  vec3 m = texture2D(u_in, edge(p / vec2(1.333, 1.0) + ctr, 1.0)).rgb;\n"
    "  gl_FragColor = vec4(mix(texture2D(u_in, v_uv).rgb, m, u_amt), 1.0);\n"
    "}\n";

/* KEY: clip B (or an echo, or the pattern) keyed into the picture */
static const char *FS_KEY =
    "uniform sampler2D u_in, u_b, u_pat;\n"
    "uniform vec2 u_boff;\n"
    "uniform float u_th, u_soft, u_by, u_blend, u_amt;\n"
    "void main(){\n"
    "  vec3 a = texture2D(u_in, v_uv).rgb;\n"
    "  vec3 b = texture2D(u_b, fract(v_uv - u_boff * 0.5)).rgb;\n"
    "  float s = max(0.01, u_soft * 0.5), m;\n"
    "  if (u_by < 0.5) m = smoothstep(u_th - s, u_th + s, luma(b));\n"
    "  else if (u_by < 1.5) m = 1.0 - smoothstep(u_th - s, u_th + s, luma(b));\n"
    "  else if (u_by < 2.5) {\n"     /* take out B's pixels near one hue (LEVEL picks the hue) */
    "    vec2 iq = vec2(dot(b, vec3(0.596, -0.274, -0.322)), dot(b, vec3(0.211, -0.523, 0.312)));\n"
    "    float h = fract(atan(iq.y, iq.x) / 6.2832);\n"
    "    float dh = abs(fract(h - u_th + 0.5) - 0.5) * 2.0;\n"
    "    m = 1.0 - (1.0 - smoothstep(s * 0.6, s * 0.6 + 0.1, dh)) * smoothstep(0.03, 0.1, length(iq));\n"
    "  }\n"
    "  else if (u_by < 3.5) m = smoothstep(u_th - s, u_th + s, texture2D(u_pat, v_uv).r);\n"
    "  else m = 1.0;\n"
    "  vec3 o;\n"
    "  if (u_blend < 0.5) o = b;\n"
    "  else if (u_blend < 1.5) o = a + b;\n"
    "  else if (u_blend < 2.5) o = a * b;\n"
    "  else if (u_blend < 3.5) o = 1.0 - (1.0 - a) * (1.0 - b);\n"
    "  else if (u_blend < 4.5) o = abs(a - b);\n"
    "  else o = mix(2.0 * a * b, 1.0 - 2.0 * (1.0 - a) * (1.0 - b), step(0.5, a));\n"
    "  gl_FragColor = vec4(mix(a, clamp(o, 0.0, 1.0), m * u_amt), 1.0);\n"
    "}\n";

/* GLITCH, pixel sort: one step of sorting neighbor pairs by brightness. Run a few times a
 * frame, with its result kept and fed back, bright runs creep into sorted streaks. */
static const char *FS_SORT =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_axis, u_step;\n"
    "uniform float u_n, u_par, u_th, u_asc;\n"
    "void main(){\n"
    "  float pos = floor(dot(v_uv, u_axis) * u_n);\n"
    "  bool first = mod(pos + u_par, 2.0) < 0.5;\n"
    "  vec2 puv = v_uv + (first ? u_step : -u_step);\n"
    "  vec3 me = texture2D(u_in, v_uv).rgb, ot = texture2D(u_in, puv).rgb, o = me;\n"
    "  float pp = dot(puv, u_axis);\n"
    "  float lm = luma(me), lo = luma(ot);\n"
    "  if (pp > 0.0 && pp < 1.0 && lm > u_th && lo > u_th) {\n"
    "    if (first && lo * u_asc < lm * u_asc) o = ot;\n"
    "    if (!first && lo * u_asc > lm * u_asc) o = ot;\n"
    "  }\n"
    "  gl_FragColor = vec4(o, 1.0);\n"
    "}\n";

/* GLITCH, block shift: bands and blocks jump sideways, with a little color fringe */
static const char *FS_BLOCK =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_res, u_axis;\n"
    "uniform float u_bs, u_x, u_seed, u_sign;\n"
    "void main(){\n"
    "  vec2 cell = floor(v_uv * u_res / u_bs);\n"
    "  float band = dot(cell, vec2(1.0) - u_axis);\n"
    "  float sh = 0.0;\n"
    "  if (hash(vec2(band, u_seed)) < u_x * 0.7) sh += hash(vec2(band, u_seed + 7.0)) * u_x * 0.4;\n"
    "  if (hash(cell + u_seed * 1.31) < u_x * 0.25) sh += hash(cell + u_seed + 3.1) * 0.25;\n"
    "  vec2 d = u_axis * sh * u_sign;\n"
    "  vec2 f = u_axis * (sh > 0.0 ? 0.006 : 0.0);\n"
    "  vec2 uv = fract(v_uv - d);\n"
    "  gl_FragColor = vec4(texture2D(u_in, fract(uv + f)).r, texture2D(u_in, uv).g, texture2D(u_in, fract(uv - f)).b, 1.0);\n"
    "}\n";

/* GLITCH, mosh smear, part 1: which way each 8x8 block moved since the last frame (0.5 =
 * still). Done as five light passes over quarter-size pictures, each trying five places and
 * keeping the best so far (x, y, and how far off it was): the one big loop this used to be
 * was too much for the Brick's graphics chip. No loops or arrays here, on purpose. */
static const char *FS_MOTION =
    "uniform sampler2D u_cur, u_prev, u_best;\n"
    "uniform vec2 u_px;\n"
    "uniform float u_stepd, u_row;\n"
    "float off(vec4 c, vec2 d){\n"
    "  vec2 p = v_uv + d * u_px, r = u_px * 2.0;\n"
    "  vec4 o = vec4(luma(texture2D(u_prev, p + vec2(-r.x, -r.y)).rgb), luma(texture2D(u_prev, p + vec2(r.x, -r.y)).rgb),\n"
    "                luma(texture2D(u_prev, p + vec2(-r.x, r.y)).rgb), luma(texture2D(u_prev, p + r).rgb));\n"
    "  return dot(abs(c - o), vec4(0.25)) + length(d) * 0.0025;\n"
    "}\n"
    "void main(){\n"
    "  vec2 r = u_px * 2.0;\n"
    "  vec4 c = vec4(luma(texture2D(u_cur, v_uv + vec2(-r.x, -r.y)).rgb), luma(texture2D(u_cur, v_uv + vec2(r.x, -r.y)).rgb),\n"
    "                luma(texture2D(u_cur, v_uv + vec2(-r.x, r.y)).rgb), luma(texture2D(u_cur, v_uv + r).rgb));\n"
    "  vec3 b = texture2D(u_best, v_uv).rgb;\n"
    "  float y = u_row * u_stepd, s;\n"
    "  vec2 d;\n"
    "  d = vec2(0.0, y);              s = off(c, d); if (s < b.z) b = vec3(d / 40.0 + 0.5, s);\n"
    "  d = vec2(-u_stepd, y);         s = off(c, d); if (s < b.z) b = vec3(d / 40.0 + 0.5, s);\n"
    "  d = vec2(u_stepd, y);          s = off(c, d); if (s < b.z) b = vec3(d / 40.0 + 0.5, s);\n"
    "  d = vec2(-2.0 * u_stepd, y);   s = off(c, d); if (s < b.z) b = vec3(d / 40.0 + 0.5, s);\n"
    "  d = vec2(2.0 * u_stepd, y);    s = off(c, d); if (s < b.z) b = vec3(d / 40.0 + 0.5, s);\n"
    "  gl_FragColor = vec4(clamp(b, 0.0, 1.0), 1.0);\n"
    "}\n";

/* GLITCH, mosh smear, part 2: the old picture is dragged along that motion, and the
 * new picture only leaks in slowly, like a video file missing its key frames */
static const char *FS_MOSH =
    "uniform sampler2D u_in, u_stale, u_mv;\n"
    "uniform vec2 u_px;\n"
    "uniform float u_gain, u_refresh;\n"
    "void main(){\n"
    "  vec2 d = (texture2D(u_mv, v_uv).xy - 0.5) * 40.0;\n"
    "  vec3 old = texture2D(u_stale, clamp(v_uv + d * u_px * u_gain, 0.0, 1.0)).rgb;\n"
    "  gl_FragColor = vec4(mix(old, texture2D(u_in, v_uv).rgb, u_refresh), 1.0);\n"
    "}\n";

/* GLITCH, dither: fewer colors, with an ordered (Bayer) dot pattern, in big or small pixels */
static const char *FS_DITHER =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_res;\n"
    "uniform float u_levels, u_pix, u_tone;\n"
    "float b2(vec2 a){ a = floor(a); return fract(dot(a, vec2(0.5, a.y * 0.75))); }\n"
    "float b4(vec2 a){ return b2(0.5 * a) * 0.25 + b2(a); }\n"
    "float b8(vec2 a){ return b4(0.5 * a) * 0.25 + b2(a); }\n"
    "void main(){\n"
    "  vec2 px = floor(v_uv * u_res / u_pix);\n"
    "  vec3 c = texture2D(u_in, (px + 0.5) * u_pix / u_res).rgb, o;\n"
    "  float b = b8(px), n = u_levels - 1.0;\n"
    "  if (u_tone < 0.5) o = floor(c * n + b) / n;\n"
    "  else { float l = floor(luma(c) * n + b) / n;\n"
    "    o = u_tone < 1.5 ? vec3(l) : mix(vec3(0.05, 0.07, 0.16), vec3(1.0, 0.86, 0.62), l); }\n"
    "  gl_FragColor = vec4(clamp(o, 0.0, 1.0), 1.0);\n"
    "}\n";

/* GLITCH, tape: worn VHS. Each line wobbles sideways, a couple of tracking bands roll down
 * and tear the picture (with a little snow), the bottom edge flutters, and the color
 * smears to the right of where it belongs while the brightness stays sharp. */
static const char *FS_TAPE =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_res;\n"
    "uniform float u_x, u_y, u_tm, u_lh;\n"
    "void main(){\n"
    "  float line = floor(v_uv.y * u_res.y / u_lh);\n"
    "  float fr = floor(u_tm * 20.0);\n"
    "  float jit = hash(vec2(line, fr)) - 0.5;\n"
    "  float sh = (jit * 0.010 + sin(v_uv.y * 23.0 + u_tm * 2.1) * 0.004) * u_x;\n"
    "  float w1 = 0.03 + 0.07 * u_y;\n"
    "  float b1 = smoothstep(w1, 0.0, abs(v_uv.y - fract(u_tm * 0.07)));\n"
    "  float b2 = smoothstep(w1, 0.0, abs(v_uv.y - fract(u_tm * 0.043 + 0.5))) * step(0.35, u_y);\n"
    "  float band = max(b1, b2);\n"
    "  sh += band * (0.015 + 0.07 * u_x) * (jit * 2.0 + 0.5);\n"
    "  float edge = smoothstep(0.05, 0.0, v_uv.y);\n"
    "  sh += edge * jit * 0.06 * u_x;\n"
    "  float snow = hash(vec2(floor(v_uv.x * u_res.x * 0.5), line + fr * 3.0));\n"
    "  float spk = (band + edge) * step(0.93 - 0.1 * u_y, snow) * 0.6 * u_x;\n"
    "  vec2 uv = vec2(clamp(v_uv.x - sh, 0.0, 1.0), v_uv.y);\n"
    "  float b = 0.004 + 0.014 * u_x;\n"
    "  vec3 c0 = texture2D(u_in, uv).rgb;\n"
    "  vec3 c1 = texture2D(u_in, vec2(max(uv.x - b, 0.0), uv.y)).rgb;\n"
    "  vec3 c2 = texture2D(u_in, vec2(max(uv.x - 2.0 * b, 0.0), uv.y)).rgb;\n"
    "  float l = luma(c0);\n"
    "  vec3 ch = ((c0 - l) + (c1 - luma(c1)) + (c2 - luma(c2))) / 3.0;\n"
    "  vec3 o = vec3(l) + ch * (1.1 - 0.3 * u_x) + (hash(vec2(v_uv.x * u_res.x, line + fr)) - 0.5) * 0.05 * u_x + spk;\n"
    "  gl_FragColor = vec4(clamp(o, 0.0, 1.0), 1.0);\n"
    "}\n";

/* SCAN (after the Rutt-Etra scan processor): the picture redrawn as lines, each line
 * pushed up by the brightness under it. Each pixel looks at the few lines that could
 * reach it, so no lines need drawing. */
static const char *FS_SCAN =
    "uniform sampler2D u_in;\n"
    "uniform vec2 u_res, u_tilt;\n"
    "uniform float u_n, u_h, u_mode, u_thick, u_col, u_back, u_amt;\n"
    "vec3 lcol(vec3 src, float l){\n"
    "  float br = 0.25 + 0.75 * l;\n"
    "  if (u_col < 0.5) return src * 1.25;\n"
    "  if (u_col < 1.5) return vec3(br);\n"
    "  if (u_col < 2.5) return vec3(0.3, 1.0, 0.5) * br;\n"
    "  return vec3(1.0, 0.69, 0.18) * br;\n"
    "}\n"
    /* m: 0 lines across, 1 lines down, 2 rings */
    "vec3 scan(vec2 uv, float m){\n"
    "  vec2 ctr = 0.5 + u_tilt * 0.3;\n"
    "  float s, t, sg = -1.0, across, ds;\n"
    "  vec2 q = (uv - ctr) * vec2(1.333, 1.0);\n"
    "  if (m < 0.5) { s = uv.x; t = uv.y + (uv.x - 0.5) * u_tilt.x * 0.4 + u_tilt.y * 0.2; across = u_res.y; ds = 1.0 / u_res.x; }\n"
    "  else if (m < 1.5) { s = uv.y; t = uv.x + (uv.y - 0.5) * u_tilt.y * 0.4 + u_tilt.x * 0.2; across = u_res.x; ds = 1.0 / u_res.y; }\n"
    "  else { s = atan(q.y, q.x) / 6.2832; t = length(q) / 0.85; sg = 1.0; across = u_res.y * 0.85;\n"
    "         ds = 1.5 / (across * max(t, 0.05) * 6.2832); }\n"
    "  float lo = t - u_h * 0.5, hi = t + u_h * 0.5;\n"
    "  float k0 = ceil(lo * u_n - 0.5), k1 = floor(hi * u_n - 0.5);\n"
    "  vec3 acc = vec3(0.0);\n"
    "  for (int i = 0; i < 36; i++) {\n"
    "    float k = k0 + float(i);\n"
    "    if (k > k1) break;\n"
    "    float tk = (k + 0.5) / u_n;\n"
    "    vec2 a, b;\n"
    "    if (m < 0.5) { a = vec2(s, tk); b = vec2(s + ds, tk); }\n"
    "    else if (m < 1.5) { a = vec2(tk, s); b = vec2(tk, s + ds); }\n"
    "    else { float r = tk * 0.85, an = s * 6.2832;\n"
    "           a = ctr + vec2(cos(an), sin(an)) * r / vec2(1.333, 1.0);\n"
    "           b = ctr + vec2(cos(an + ds * 6.2832), sin(an + ds * 6.2832)) * r / vec2(1.333, 1.0); }\n"
    "    if (a.x < 0.0 || a.y < 0.0 || a.x > 1.0 || a.y > 1.0) continue;\n"
    "    vec3 src = texture2D(u_in, a).rgb;\n"
    "    float l0 = luma(src), l1 = luma(texture2D(u_in, clamp(b, 0.0, 1.0)).rgb);\n"
    "    float d0 = tk + sg * (l0 - 0.5) * u_h, d1 = tk + sg * (l1 - 0.5) * u_h;\n"
    "    float dist = max(0.0, max(min(d0, d1) - t, t - max(d0, d1))) * across;\n"
    "    float it = 1.0 - smoothstep(u_thick * 0.5, u_thick * 0.5 + 1.0, dist);\n"
    "    acc = max(acc, lcol(src, l0) * it);\n"
    "  }\n"
    "  return acc;\n"
    "}\n"
    "void main(){\n"
    "  vec3 c = texture2D(u_in, v_uv).rgb;\n"
    "  vec3 l;\n"
    "  if (u_mode < 0.5) l = scan(v_uv, 0.0);\n"
    "  else if (u_mode < 1.5) l = scan(v_uv, 1.0);\n"
    "  else if (u_mode < 2.5) l = max(scan(v_uv, 0.0), scan(v_uv, 1.0));\n"
    "  else l = scan(v_uv, 2.0);\n"
    "  vec3 back = u_back < 0.5 ? vec3(0.0) : u_back < 1.5 ? c * 0.25 : c;\n"
    "  gl_FragColor = vec4(mix(c, clamp(max(back, l), 0.0, 1.0), u_amt), 1.0);\n"
    "}\n";

/* ---------- GL plumbing ---------- */

typedef struct { GLuint tex, fbo; int w, h; } Target;

enum { P_COPY, P_PATTERN, P_TIME, P_BEND, P_FEED, P_COLOR, P_LIMIT,
       P_MIX, P_TILE, P_PAT, P_PATUSE, P_GEO, P_MIR, P_KEY, P_SORT, P_BLOCK, P_MOTION, P_MOSH, P_DITHER, P_SCAN, P_LIFT, P_TAPE, P_N };
static GLuint prog[P_N];
static GLuint quad;
static Target src, atlas, work[2], fbout[2], lim[2];
static Target probe;
static float src_luma = .5f, luma_fast = .5f, luma_slow = .5f, kick;   /* how the picture's brightness moves */
static Target pat, bsrc, gbuf[2], gprev, motion[2], small[2];     /* PATTERN, clip B, GLITCH's memory */
static Target bhalf;                  /* KEY's B LOOP: clip B at half size, made full size smoothly by the chip */
static int b_is_half, bhalf_ok;
static int W, H, tile_w, tile_h, cols, rows, cap, head = -1, count;
static int small_cur;
static int fb_cur, lim_cur, g_cur, b_loaded, b_have, g_last_mode = -1, frame_no;
static GLuint final_tex;
static int tap_sync;
static float tap_hz = .5f;            /* WOBBLE TAP: one wave a beat (120 a minute until you tap) */
static float lfo_ph[PR_COUNT], lfo_noise[PR_COUNT][2], bend_tm, cyc, pat_tm, geo_spin, mir_spin, glt_tm;
static char err[512];

const char *engine_error(void) { return err; }
int engine_history(void) { return cap; }

static GLuint compile(GLenum type, const char *a, const char *b)
{
    GLuint s = glCreateShader(type);
    const char *src2[2] = { a, b };
    glShaderSource(s, b ? 2 : 1, src2, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[400] = "";
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        snprintf(err, sizeof(err), "shader: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint program(const char *fs)
{
    GLuint v = compile(GL_VERTEX_SHADER, VS, NULL), f = compile(GL_FRAGMENT_SHADER, FS_HEAD, fs);
    if (!v || !f) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glBindAttribLocation(p, 0, "a_pos");
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    glDeleteShader(v);
    glDeleteShader(f);
    if (!ok) {
        char log[400] = "";
        glGetProgramInfoLog(p, sizeof(log), NULL, log);
        snprintf(err, sizeof(err), "link: %s", log);
        return 0;
    }
    return p;
}

static int target(Target *t, int w, int h)
{
    t->w = w; t->h = h;
    glGenTextures(1, &t->tex);
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &t->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) snprintf(err, sizeof(err), "framebuffer %dx%d not complete", w, h);
    return ok;
}

static GLuint cur_prog;
static void use(int p) { cur_prog = prog[p]; glUseProgram(cur_prog); }
static GLint U(const char *n) { return glGetUniformLocation(cur_prog, n); }
static void tex(int unit, const char *name, GLuint t)
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, t);
    glUniform1i(U(name), unit);
}

/* draw the current program into t (or the screen when t is NULL) */
static void draw_to(const Target *t, int x, int y, int w, int h, int flip)
{
    glBindFramebuffer(GL_FRAMEBUFFER, t ? t->fbo : 0);
    glViewport(x, y, w, h);
    glUniform4f(U("u_xf"), 1, flip ? -1 : 1, 0, flip ? 1 : 0);
    glBindBuffer(GL_ARRAY_BUFFER, quad);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
    glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static void draw_full(const Target *t) { draw_to(t, 0, 0, t->w, t->h, 0); }

static void copy_to(const Target *t, GLuint from)
{
    use(P_COPY);
    tex(0, "u_in", from);
    draw_full(t);
}

int engine_init(int w, int h, int max_history)
{
    W = w; H = h;
    const char *fs[P_N] = { FS_COPY, FS_PATTERN, FS_TIME, FS_BEND, FS_FEED, FS_COLOR, FS_LIMIT,
                            FS_MIX, FS_TILE, FS_PAT, FS_PATUSE, FS_GEO, FS_MIR, FS_KEY, FS_SORT, FS_BLOCK,
                            FS_MOTION, FS_MOSH, FS_DITHER, FS_SCAN, FS_LIFT, FS_TAPE };
    static const char *names[P_N] = { "copy", "pattern", "time", "bend", "feed", "color", "limit",
                                      "mix", "tile", "pat", "patuse", "geo", "mir", "key", "sort", "block",
                                      "motion", "mosh", "dither", "scan", "lift", "tape" };
    for (int i = 0; i < P_N; i++)
        if (!(prog[i] = program(fs[i]))) {
            char e2[512];
            snprintf(e2, sizeof(e2), "%s %s", names[i], err);
            snprintf(err, sizeof(err), "%s", e2);
            return 0;
        }
    static const float q[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    glGenBuffers(1, &quad);
    glBindBuffer(GL_ARRAY_BUFFER, quad);
    glBufferData(GL_ARRAY_BUFFER, sizeof(q), q, GL_STATIC_DRAW);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    if (!target(&src, W, H) || !target(&pat, W, H) || !target(&bsrc, W, H) || !target(&gprev, W, H)) return 0;
    bhalf_ok = target(&bhalf, W / 2, H / 2);   /* (without it, B LOOP is made full size first) */
    if (!bhalf_ok) err[0] = 0;
    for (int i = 0; i < 2; i++)
        if (!target(&work[i], W, H) || !target(&fbout[i], W, H) || !target(&lim[i], W, H) || !target(&gbuf[i], W, H)) return 0;
    /* mosh motion: one texel per 8x8 block, read back as hard blocks */
    for (int i = 0; i < 2; i++) {
        if (!target(&motion[i], (W + 7) / 8, (H + 7) / 8) || !target(&small[i], W / 4, H / 4)) return 0;
        glBindTexture(GL_TEXTURE_2D, motion[i].tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    if (!target(&probe, 16, 24)) return 0;
    /* pixel sort compares exact neighbors */
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, gbuf[i].tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    /* the history: the last few seconds at half size, tiled into one big texture */
    GLint maxt = 2048;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxt);
    if (maxt > 4096) maxt = 4096;
    tile_w = W / 2; tile_h = H / 2;
    cols = maxt / tile_w; rows = maxt / tile_h;
    while (cols * rows > max_history && rows > 1) rows--;
    while (cols * rows > max_history && cols > 1) cols--;
    cap = cols * rows;
    if (cap < 2 || !target(&atlas, cols * tile_w, rows * tile_h)) {
        /* too big for this chip? try a quarter of it */
        cols = cols > 2 ? cols / 2 : 1; rows = rows > 2 ? rows / 2 : 1; cap = cols * rows;
        err[0] = 0;
        if (!target(&atlas, cols * tile_w, rows * tile_h)) return 0;
    }
    final_tex = fbout[0].tex;
    return 1;
}

void engine_source_rgba(const uint8_t *rgba)
{
    glBindTexture(GL_TEXTURE_2D, src.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    long sum = 0, n = 0;
    for (int i = 0; i < W * H * 4; i += 4 * 331, n++) sum += rgba[i] * 3 + rgba[i + 1] * 6 + rgba[i + 2];
    src_luma = (float)sum / (float)n / 2550.f;
}

void engine_source_b_rgba(const uint8_t *rgba)
{
    glBindTexture(GL_TEXTURE_2D, bsrc.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    b_loaded = 1;
    b_have = 1;
    b_is_half = 0;
}

int engine_source_b_half(const uint8_t *rgba)
{
    if (!bhalf_ok) return 0;
    glBindTexture(GL_TEXTURE_2D, bhalf.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W / 2, H / 2, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    b_loaded = 1;
    b_have = 1;
    b_is_half = 1;
    return 1;
}

void engine_source_b_none(void) { b_loaded = 0; }

void engine_source_pattern(float t)
{
    use(P_PATTERN);
    glUniform1f(U("u_t"), t);
    draw_to(&src, 0, 0, W, H, 0);
}

void engine_clear_feedback(void)
{
    Target *t[] = { &fbout[0], &fbout[1], &gbuf[0], &gbuf[1] };
    for (int i = 0; i < 4; i++) {
        glBindFramebuffer(GL_FRAMEBUFFER, t[i]->fbo);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    g_last_mode = -1;
}

/* wobble: something moves a process's settings by itself: its own clock, a clock pushed
 * around by the wobble before it in the chain (patterns nobody set), or the picture */
static float wobble(int p, const Proc *pr, float dt, float before)
{
    const ProcDef *d = &PROC_DEF[p];
    int rate = (int)pr->v[ROW_WOBBLE(d)], shape = (int)pr->v[ROW_WSHAPE(d)], from = (int)pr->v[ROW_WFROM(d)];
    if (!rate) return 0;
    static const float hz[5] = { 0, .05f, .2f, .7f, 0 }, gain[5] = { 0, 5, 10, 20, 10 };
    if (rate < 0 || rate > 4) rate = 0;
    if (!rate) return 0;
    if (from == 2) return clampf(kick * gain[rate], -1, 1);
    float old = lfo_ph[p];
    lfo_ph[p] = fmodf(lfo_ph[p] + (rate == 4 ? tap_hz : hz[rate]) * dt, 1.f);
    if (lfo_ph[p] < old) { lfo_noise[p][0] = lfo_noise[p][1]; lfo_noise[p][1] = (float)((p * 7919 + (int)(old * 1e5f)) % 1000) / 500.f - 1.f; }
    float ph = lfo_ph[p];
    if (from == 1 && shape != 3) { ph += before * .5f; ph -= floorf(ph); }
    switch (shape) {
    case 1: return ph < .5f ? 1.f : -1.f;
    case 2: return ph * 2.f - 1.f;
    case 3: { float s = ph * ph * (3 - 2 * ph), v = lfo_noise[p][0] + (lfo_noise[p][1] - lfo_noise[p][0]) * s;
              return from == 1 ? clampf(v + before * .5f, -1, 1) : v; }
    default: return sinf(ph * 6.2832f);
    }
}

/* SELECT + R1: a beat. TAP wobbles take its speed and start their wave on it. */
void engine_tap(float beat_seconds)
{
    if (beat_seconds > .1f && beat_seconds < 10.f) tap_hz = 1.f / beat_seconds;
    tap_sync = 1;                                        /* only TAP wobbles start again: the others mustn't jump */
}
float engine_tap_seconds(void) { return 1.f / tap_hz; }

static void move_settings(const Proc in[PR_COUNT], Proc out[PR_COUNT], float dt)
{
    luma_fast += (src_luma - luma_fast) * clampf(dt * 12.f, 0, 1);
    luma_slow += (src_luma - luma_slow) * clampf(dt * .8f, 0, 1);
    kick = luma_fast - luma_slow;
    float before = 0;
    for (int p = 0; tap_sync && p < PR_COUNT; p++) if ((int)in[p].v[ROW_WOBBLE(&PROC_DEF[p])] == 4) lfo_ph[p] = 0;
    tap_sync = 0;
    for (int p = 0; p < PR_COUNT; p++) {
        Proc *o = &out[p];
        *o = in[p];
        int moves = (int)o->v[ROW_WMOVES(&PROC_DEF[p])];
        if (!(int)o->v[ROW_WOBBLE(&PROC_DEF[p])]) continue;
        float w = wobble(p, o, dt, before);
        if (moves == 0 || moves == 2) o->x = clampf(o->x + w * .25f, 0, 1);
        if (moves == 1 || moves == 2) o->y = clampf(o->y + w * .25f, 0, 1);
        if (moves == 3) o->amt *= .6f + .4f * w;
        if (o->on) before = w;
    }
}

static const float SPIN[4] = { 0, .15f, .6f, 2.f };    /* radians a second */
static const float MOTION[4] = { 0, .3f, 1.f, 3.f };

static Proc now_pr[PR_COUNT];
const Proc *engine_now(int p) { return &now_pr[p]; }

void engine_step(const Proc set[PR_COUNT], float t, float dt, int flash_limit, int freeze_history)
{
    Proc pr[PR_COUNT];
    float wx[PR_COUNT];
    int any = 0;
    move_settings(set, pr, dt);
    for (int p = 0; p < PR_COUNT; p++) { wx[p] = pr[p].x; if (p != PR_CLIP) any |= pr[p].on; }
    memcpy(now_pr, pr, sizeof(now_pr));
    frame_no++;

    /* keep the newest source frame in the history */
    if (!freeze_history || count == 0) {
        head = (head + 1) % cap;
        if (count < cap) count++;
        use(P_COPY);
        tex(0, "u_in", src.tex);
        draw_to(&atlas, (head % cols) * tile_w, (head / cols) * tile_h, tile_w, tile_h, 0);
    }

    GLuint in = src.tex;
    int wi = 0;
#define NEXT() do { in = work[wi].tex; wi ^= 1; } while (0)

    if (pr[PR_TIME].on) {
        const Proc *p = &pr[PR_TIME];
        use(P_TIME);
        tex(0, "u_cur", in);
        tex(1, "u_atlas", atlas.tex);
        glUniform1f(U("u_t"), t);
        glUniform2f(U("u_grid"), (float)cols, (float)rows);
        glUniform2f(U("u_inset"), .5f / tile_w, .5f / tile_h);
        glUniform2f(U("u_pos"), p->px, p->py);
        glUniform1f(U("u_cap"), (float)cap);
        glUniform1f(U("u_head"), (float)head);
        glUniform1f(U("u_count"), (float)count);
        glUniform1f(U("u_span"), wx[PR_TIME] * wx[PR_TIME] * (cap - 1));
        glUniform1f(U("u_bands"), (float)time_bands(p));
        glUniform1f(U("u_amt"), p->amt);
        glUniform1f(U("u_shape"), p->v[0]);
        glUniform1f(U("u_smooth"), p->v[1] < .5f ? 1.f : 0.f);
        draw_to(&work[wi], 0, 0, W, H, 0);
        NEXT();
    }

    /* PATTERN: made whenever something uses it (itself, or KEY) */
    const Proc *kp = &pr[PR_KEY];
    int key_wants_pat = kp->on && ((int)kp->v[KEY_ROW_FROM] == KEY_FROM_PATTERN || (int)kp->v[KEY_ROW_BY] == 3);
    {
        const Proc *p = &pr[PR_PAT];
        pat_tm += MOTION[(int)p->v[3] & 3] * dt;
        if (p->on || key_wants_pat) {
            use(P_PAT);
            glUniform1f(U("u_scale"), wx[PR_PAT]);
            glUniform1f(U("u_edge"), p->y);
            glUniform1f(U("u_shape"), p->v[0]);
            glUniform1f(U("u_tm"), pat_tm);
            glUniform1f(U("u_rot"), p->px * 3.1416f);
            glUniform1f(U("u_off"), p->py);
            draw_full(&pat);
        }
        if (p->on && (int)p->v[1] < 2) {
            use(P_PATUSE);
            tex(0, "u_in", in);
            tex(1, "u_pat", pat.tex);
            glUniform2f(U("u_px"), 1.f / W, 1.f / H);
            glUniform1f(U("u_use"), p->v[1]);
            glUniform1f(U("u_blend"), p->v[2]);
            glUniform1f(U("u_amt"), p->amt);
            glUniform1f(U("u_ang"), p->px * 3.1416f);
            draw_full(&work[wi]);
            NEXT();
        }
    }

    if (pr[PR_GEO].on) {
        const Proc *p = &pr[PR_GEO];
        static const float tiles[6] = { 1, 2, 3, 4, 6, 8 }, pix[6] = { 1, 2, 4, 8, 16, 32 };
        geo_spin = fmodf(geo_spin + SPIN[(int)p->v[3] & 3] * dt, 6.2832f);
        use(P_GEO);
        tex(0, "u_in", in);
        glUniform2f(U("u_pan"), p->px, -p->py);
        glUniform2f(U("u_res"), (float)W, (float)H);
        glUniform1f(U("u_rot"), geo_rot(wx[PR_GEO]) * p->amt + geo_spin);
        glUniform1f(U("u_zoom"), powf(geo_zoom(p->y), p->amt));
        glUniform1f(U("u_tile"), tiles[(int)p->v[0] % 6]);
        glUniform1f(U("u_pix"), pix[(int)p->v[1] % 6]);
        glUniform1f(U("u_edge"), p->v[2]);
        draw_full(&work[wi]);
        NEXT();
    }

    if (pr[PR_MIR].on) {
        const Proc *p = &pr[PR_MIR];
        static const float sl[8] = { 2, 3, 4, 5, 6, 8, 12, 16 };
        mir_spin = fmodf(mir_spin + SPIN[(int)p->v[2] & 3] * dt, 6.2832f);
        use(P_MIR);
        tex(0, "u_in", in);
        glUniform2f(U("u_ctr"), p->px, -p->py);
        glUniform1f(U("u_ang"), wx[PR_MIR] * 3.1416f + mir_spin);
        glUniform1f(U("u_zoom"), mir_zoom(p->y));
        glUniform1f(U("u_mode"), p->v[0]);
        glUniform1f(U("u_n"), sl[(int)p->v[1] % 8]);
        glUniform1f(U("u_amt"), p->amt);
        draw_full(&work[wi]);
        NEXT();
    }

    if (pr[PR_BEND].on) {
        const Proc *p = &pr[PR_BEND];
        static const float speed[4] = { 0, .4f, 1.2f, 3.5f };
        bend_tm += speed[(int)p->v[2] & 3] * dt;
        use(P_BEND);
        tex(0, "u_in", in);
        glUniform1f(U("u_t"), t);
        glUniform2f(U("u_px"), 1.f / W, 1.f / H);
        glUniform2f(U("u_pos"), p->px, p->py);
        glUniform1f(U("u_str"), wx[PR_BEND] * wx[PR_BEND] * p->amt);
        glUniform1f(U("u_scale"), p->y);
        glUniform1f(U("u_src"), p->v[0]);
        glUniform1f(U("u_edge"), p->v[1]);
        glUniform1f(U("u_tm"), bend_tm);
        draw_to(&work[wi], 0, 0, W, H, 0);
        NEXT();
    }

    if (kp->on) {
        int from = (int)kp->v[KEY_ROW_FROM], hold = (int)kp->v[KEY_ROW_HOLD];
        GLuint b = b_is_half ? bhalf.tex : bsrc.tex;
        if (from == KEY_FROM_PATTERN) b = pat.tex;
        else if ((from == KEY_FROM_ECHO || !b_loaded) && (!hold || !b_have)) {   /* (HOLD needs a picture to hold first) */
            /* ECHO: the clip about two seconds ago (or as far back as the history goes) */
            int back = cap / 2 < count - 1 ? cap / 2 : count - 1;
            int i = ((head - back) % cap + cap) % cap;
            use(P_TILE);
            tex(0, "u_atlas", atlas.tex);
            glUniform2f(U("u_grid"), (float)cols, (float)rows);
            glUniform2f(U("u_cell"), (float)(i % cols), (float)(i / cols));
            glUniform2f(U("u_inset"), .5f / tile_w, .5f / tile_h);
            draw_full(&bsrc);
            b = bsrc.tex;
            b_have = count > 1;
            b_is_half = 0;
        }
        use(P_KEY);
        tex(0, "u_in", in);
        tex(1, "u_b", b);
        tex(2, "u_pat", pat.tex);
        glUniform2f(U("u_boff"), kp->px, -kp->py);
        glUniform1f(U("u_th"), wx[PR_KEY]);
        glUniform1f(U("u_soft"), kp->y);
        glUniform1f(U("u_by"), kp->v[KEY_ROW_BY]);
        glUniform1f(U("u_blend"), kp->v[KEY_ROW_BLEND]);
        glUniform1f(U("u_amt"), kp->amt);
        draw_full(&work[wi]);
        NEXT();
    }

    if (pr[PR_GLT].on) {
        const Proc *p = &pr[PR_GLT];
        int mode = (int)p->v[0] % 5, dir = (int)p->v[1] & 3, size = (int)p->v[2] % 3;
        float ax = dir < 2 ? 1.f : 0.f, ay = 1.f - ax, sign = (dir & 1) ? -1.f : 1.f;
        GLuint gout = in;
        if (mode != g_last_mode) { copy_to(&gbuf[g_cur], in); copy_to(&small[0], in); copy_to(&small[1], in); }   /* start fresh */
        if (mode == 0) {
            /* keep some of the last sorted picture (LENGTH), then sort a few steps */
            use(P_MIX);
            tex(0, "u_a", in);
            tex(1, "u_b", gbuf[g_cur].tex);
            glUniform1f(U("u_k"), p->y * .94f);
            g_cur ^= 1;
            draw_full(&gbuf[g_cur]);
            static const int passes[3] = { 4, 8, 14 };
            for (int k = 0; k < passes[size]; k++) {
                use(P_SORT);
                tex(0, "u_in", gbuf[g_cur].tex);
                glUniform2f(U("u_axis"), ax, ay);
                glUniform2f(U("u_step"), ax / W, ay / H);
                glUniform1f(U("u_n"), ax ? (float)W : (float)H);
                glUniform1f(U("u_par"), (float)((frame_no * passes[size] + k) & 1));
                glUniform1f(U("u_th"), wx[PR_GLT] * .9f);
                glUniform1f(U("u_asc"), sign);
                g_cur ^= 1;
                draw_full(&gbuf[g_cur]);
            }
            gout = gbuf[g_cur].tex;
        } else if (mode == 1) {
            static const float bs[3] = { 8, 16, 32 };
            glt_tm += glt_rate(p->y) * dt;
            use(P_BLOCK);
            tex(0, "u_in", in);
            glUniform2f(U("u_res"), (float)W, (float)H);
            glUniform2f(U("u_axis"), ax, ay);
            glUniform1f(U("u_bs"), bs[size]);
            glUniform1f(U("u_x"), wx[PR_GLT]);
            glUniform1f(U("u_seed"), floorf(glt_tm));
            glUniform1f(U("u_sign"), sign);
            draw_full(&work[wi]);
            gout = work[wi].tex;
        } else if (mode == 2) {
            static const float st[3] = { 2, 4, 7 };
            static const float row[5] = { 0, -1, 1, -2, 2 };     /* nearest first: no movement wins a tie */
            small_cur ^= 1;
            copy_to(&small[small_cur], in);
            glBindFramebuffer(GL_FRAMEBUFFER, motion[0].fbo);
            glClearColor(.5f, .5f, 1, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            int mv = 0;
            for (int k = 0; k < 5; k++) {
                use(P_MOTION);
                tex(0, "u_cur", small[small_cur].tex);
                tex(1, "u_prev", small[small_cur ^ 1].tex);
                tex(2, "u_best", motion[mv].tex);
                glUniform2f(U("u_px"), 1.f / W, 1.f / H);
                glUniform1f(U("u_stepd"), st[size]);
                glUniform1f(U("u_row"), row[k]);
                mv ^= 1;
                draw_full(&motion[mv]);
            }
            use(P_MOSH);
            tex(0, "u_in", in);
            tex(1, "u_stale", gbuf[g_cur].tex);
            tex(2, "u_mv", motion[mv].tex);
            glUniform2f(U("u_px"), 1.f / W, 1.f / H);
            glUniform1f(U("u_gain"), .5f + p->y * 2.5f);
            float r = 1.f - wx[PR_GLT];
            glUniform1f(U("u_refresh"), .004f + r * r * .3f);
            g_cur ^= 1;
            draw_full(&gbuf[g_cur]);
            gout = gbuf[g_cur].tex;
        } else if (mode == 4) {
            static const float lh[3] = { 2, 4, 8 };
            glt_tm += dt;
            use(P_TAPE);
            tex(0, "u_in", in);
            glUniform2f(U("u_res"), (float)W, (float)H);
            glUniform1f(U("u_x"), wx[PR_GLT]);
            glUniform1f(U("u_y"), p->y);
            glUniform1f(U("u_tm"), fmodf(glt_tm, 600.f));
            glUniform1f(U("u_lh"), lh[size]);
            draw_full(&work[wi]);
            gout = work[wi].tex;
        } else {
            use(P_DITHER);
            tex(0, "u_in", in);
            glUniform2f(U("u_res"), (float)W, (float)H);
            glUniform1f(U("u_levels"), (float)dither_levels(wx[PR_GLT]));
            glUniform1f(U("u_pix"), (float)dither_pixel(p->y));
            glUniform1f(U("u_tone"), p->v[3]);
            draw_full(&work[wi]);
            gout = work[wi].tex;
        }
        g_last_mode = mode;
        /* AMT: how much of the glitch shows */
        if (p->amt < .999f) {
            Target *o = gout == work[wi].tex ? &work[wi ^ 1] : &work[wi];
            if (o->tex == in) {   /* never draw over what we read */
                copy_to(&gprev, in);   
                in = gprev.tex;
            }
            use(P_MIX);
            tex(0, "u_a", in);
            tex(1, "u_b", gout);
            glUniform1f(U("u_k"), p->amt);
            draw_full(o);
            gout = o->tex;
            wi = (o == &work[0]) ? 1 : 0;
        } else if (gout == work[wi].tex) wi ^= 1;
        in = gout;
    } else g_last_mode = -1;

    GLuint out = in;
    if (pr[PR_FEED].on) {
        const Proc *p = &pr[PR_FEED];
        static const float hd[5] = { 0, 1, 4, 12, -4 };
        use(P_FEED);
        tex(0, "u_in", in);
        tex(1, "u_prev", fbout[fb_cur].tex);
        glUniform2f(U("u_drift"), p->px, -p->py);
        glUniform1f(U("u_rot"), feed_rot(wx[PR_FEED]));
        glUniform1f(U("u_zoom"), feed_zoom(p->y));
        glUniform1f(U("u_amt"), p->amt);
        glUniform1f(U("u_mix"), p->v[0]);
        glUniform1f(U("u_key"), .08f + p->v[1] * .8f);   /* (0 or 100% would let nothing through) */
        glUniform1f(U("u_hue"), hd[(int)p->v[2] % 5] * 0.01745f);
        glUniform1f(U("u_edge"), p->v[3]);
        fb_cur ^= 1;
        draw_to(&fbout[fb_cur], 0, 0, W, H, 0);
        out = fbout[fb_cur].tex;
    } else {
        /* feedback that is switched off still follows the picture, so switching it on doesn't jump */
        use(P_COPY);
        tex(0, "u_in", in);
        fb_cur ^= 1;
        draw_to(&fbout[fb_cur], 0, 0, W, H, 0);
    }

    /* from here on, write into whichever work buffer isn't being read */
#define DEST() (out == work[0].tex ? &work[1] : &work[0])
    if (pr[PR_SCAN].on) {
        const Proc *p = &pr[PR_SCAN];
        static const float th[3] = { 1.2f, 2.2f, 3.6f };
        Target *o = DEST();
        use(P_SCAN);
        tex(0, "u_in", out);
        glUniform2f(U("u_res"), (float)W, (float)H);
        glUniform2f(U("u_tilt"), p->px, -p->py);
        glUniform1f(U("u_n"), (float)scan_lines(p->y));
        glUniform1f(U("u_h"), wx[PR_SCAN] * .35f);
        glUniform1f(U("u_mode"), p->v[0]);
        glUniform1f(U("u_col"), p->v[1]);
        glUniform1f(U("u_thick"), th[(int)p->v[2] % 3]);
        glUniform1f(U("u_back"), p->v[3]);
        glUniform1f(U("u_amt"), p->amt);
        draw_full(o);
        out = o->tex;
    }

    if (pr[PR_COLOR].on) {
        const Proc *p = &pr[PR_COLOR];
        static const float cs[3] = { 0, .03f, .2f };
        cyc = fmodf(cyc + cs[(int)p->v[1] % 3] * dt, 1.f);
        Target *o = DEST();
        use(P_COLOR);
        tex(0, "u_in", out);
        glUniform2f(U("u_pos"), p->px, p->py);
        glUniform1f(U("u_h"), wx[PR_COLOR] + cyc);
        glUniform1f(U("u_y"), p->y);
        glUniform1f(U("u_mode"), p->v[0]);
        glUniform1f(U("u_amt"), p->amt);
        draw_full(o);
        out = o->tex;
    }
#undef DEST
#undef NEXT
    if (flash_limit) {
        use(P_LIMIT);
        tex(0, "u_in", out);
        tex(1, "u_prev", lim[lim_cur].tex);
        glUniform1f(U("u_k"), any ? .14f : 1.f);   /* nothing on: the clip itself, untouched */
        lim_cur ^= 1;
        draw_to(&lim[lim_cur], 0, 0, W, H, 0);
        out = lim[lim_cur].tex;
    }
    final_tex = out;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

GLuint engine_output(void) { return final_tex; }

void engine_read(uint8_t *rgba)
{
    const Target *all[] = { &lim[0], &lim[1], &fbout[0], &fbout[1], &work[0], &work[1], &gbuf[0], &gbuf[1], &gprev };
    const Target *t = &src;
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) if (all[i]->tex == final_tex) t = all[i];
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void engine_probe(uint8_t src_l[PROBE_N], uint8_t out_l[PROBE_N])
{
    uint8_t px[PROBE_N * 2 * 4];
    use(P_COPY);
    tex(0, "u_in", src.tex);
    draw_to(&probe, 0, 0, 16, 12, 0);
    tex(0, "u_in", final_tex);
    draw_to(&probe, 0, 12, 16, 12, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, 16, 24, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (int i = 0; i < PROBE_N * 2; i++) {
        int l = (px[i * 4] * 3 + px[i * 4 + 1] * 6 + px[i * 4 + 2]) / 10;
        if (i < PROBE_N) src_l[i] = (uint8_t)l; else out_l[i - PROBE_N] = (uint8_t)l;
    }
}

void engine_blit_rect(GLuint t, int x, int y, int w, int h)
{
    use(P_COPY);
    tex(0, "u_in", t);
    draw_to(NULL, x, y, w, h, 1);
}

static float lift;
void engine_lift(float k) { lift = k; }

void engine_blit(GLuint t, int sw, int sh)
{
    use(lift > 0 ? P_LIFT : P_COPY);
    if (lift > 0) glUniform1f(U("u_k"), lift);
    tex(0, "u_in", t);
    draw_to(NULL, 0, 0, sw, sh, 1);
}
