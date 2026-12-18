/* RASTER - the picture engine (see engine.h) */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "engine.h"

/* ---------- the processes and their settings ---------- */

#define WOBBLE_ROWS \
    { "WOBBLE", ROW_CHOICE, 4, { "OFF", "SLOW", "MEDIUM", "FAST" } }, \
    { "WOBBLE SHAPE", ROW_CHOICE, 4, { "SINE", "SQUARE", "SAW", "NOISE" } }

const ProcDef PROC_DEF[PR_COUNT] = {
    { "TIM", "TIME", "SPAN", "BANDS", "OFFSET", 4, {
        { "SHAPE", ROW_CHOICE, 6, { "SWEEP X", "SWEEP Y", "RADIAL", "BRIGHT", "DARK", "WAVES" } },
        { "BLEND", ROW_CHOICE, 2, { "SMOOTH", "STEPPED" } },
        WOBBLE_ROWS } },
    { "BND", "BEND", "STRENGTH", "SCALE", "DIRECTION", 5, {
        { "BENT BY", ROW_CHOICE, 5, { "EDGES", "BRIGHTNESS", "WAVES", "NOISE", "COLOR" } },
        { "EDGES", ROW_CHOICE, 3, { "WRAP", "MIRROR", "STRETCH" } },
        { "MOTION", ROW_CHOICE, 4, { "STILL", "SLOW", "MEDIUM", "FAST" } },
        WOBBLE_ROWS } },
    { "FBK", "FEEDBACK", "ROTATE", "ZOOM", "DRIFT", 6, {
        { "MIX", ROW_CHOICE, 5, { "BLEND", "KEY LIGHT", "KEY DARK", "ADD", "DIFFERENCE" } },
        { "KEY LEVEL", ROW_LEVEL, 0, { 0 } },
        { "HUE DRIFT", ROW_CHOICE, 5, { "OFF", "+1", "+4", "+12", "-4" } },
        { "EDGES", ROW_CHOICE, 4, { "WRAP", "MIRROR", "STRETCH", "BLACK" } },
        WOBBLE_ROWS } },
    { "COL", "COLOR", "HUE", "DEPTH", "SHIFT", 4, {
        { "MODE", ROW_CHOICE, 5, { "HUE + SAT", "PALETTE", "POSTERIZE", "SOLARIZE", "RGB SPLIT" } },
        { "CYCLE", ROW_CHOICE, 3, { "OFF", "SLOW", "FAST" } },
        WOBBLE_ROWS } },
};

void proc_default(int p, Proc *o)
{
    memset(o, 0, sizeof(*o));
    o->amt = 1.f;
    switch (p) {
    case PR_TIME:  o->x = .5f;  o->y = 0.f;  break;
    case PR_BEND:  o->x = .25f; o->y = .3f; o->v[2] = 1; break;
    case PR_FEED:  o->x = .58f; o->y = .75f; o->amt = .9f; o->v[0] = 1; o->v[1] = .45f; o->v[2] = 2; o->v[3] = 3; o->on = 1; break;
    case PR_COLOR: o->x = 0.f;  o->y = .5f;  break;
    }
}

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

/* what the sticks turn into */
static int   time_bands(const Proc *p) { return 1 + (int)(p->y * 7.99f); }
static float feed_rot(float x) { float r = (x - .5f) * 2.f; return r * fabsf(r) * .08f; }         /* radians a frame */
static float feed_zoom(float y) { float z = (y - .5f) * 2.f; return powf(2.f, z * fabsf(z) * .12f); }

void proc_xtext(int p, const Proc *pr, char *b, int n)
{
    switch (p) {
    case PR_TIME:  snprintf(b, n, "%.0f%%", pr->x * 100); break;
    case PR_BEND:  snprintf(b, n, "%.0f%%", pr->x * 100); break;
    case PR_FEED:  snprintf(b, n, "%+.2f deg", feed_rot(pr->x) * 57.2958f); break;
    default:       snprintf(b, n, "%.0f deg", pr->x * 360); break;
    }
}

void proc_ytext(int p, const Proc *pr, char *b, int n)
{
    switch (p) {
    case PR_TIME:  snprintf(b, n, "%d", time_bands(pr)); break;
    case PR_FEED:  snprintf(b, n, "%.3fx", feed_zoom(pr->y)); break;
    default:       snprintf(b, n, "%.0f%%", pr->y * 100); break;
    }
}

void proc_rowtext(int p, const Proc *pr, int r, char *b, int n)
{
    const Row *row = &PROC_DEF[p].row[r];
    if (row->type == ROW_LEVEL) snprintf(b, n, "%.0f%%", pr->v[r] * 100);
    else snprintf(b, n, "%s", row->choice[(int)pr->v[r] % row->n]);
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
    /* value noise that repeats every 256 cells down, so its clock can wrap without a jump */
    "float vnoise(vec2 p){ vec2 i = floor(p), f = fract(p); f = f*f*(3.0-2.0*f);\n"
    "  float y0 = mod(i.y, 256.0), y1 = mod(i.y + 1.0, 256.0);\n"
    "  return mix(mix(hash(vec2(i.x,y0)), hash(vec2(i.x+1.0,y0)), f.x), mix(hash(vec2(i.x,y1)), hash(vec2(i.x+1.0,y1)), f.x), f.y); }\n";

static const char *FS_COPY =
    "uniform sampler2D u_in;\n"
    "void main(){ gl_FragColor = vec4(texture2D(u_in, v_uv).rgb, 1.0); }\n";

/* a test picture for when there are no clips: bars, a ring and moving stripes */
static const char *FS_PATTERN =
    "void main(){\n"
    "  vec2 p = v_uv;\n"
    "  vec3 bars = vec3(step(0.5, fract(p.x*4.0)), step(0.5, fract(p.x*2.0)), step(0.5, fract(p.x*1.0)));\n"
    "  float ring = smoothstep(0.02, 0.0, abs(length((p-0.5)*vec2(1.333,1.0)) - 0.3 - 0.05*sin(u_t)));\n"
    "  float stripes = step(0.5, fract(p.y*12.0 + u_t*0.381972));\n"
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
    "uniform float u_str, u_scale, u_src, u_edge, u_tm, u_tn;\n"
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
    "    d = rot * (vec2(vnoise(q + vec2(0.0, u_tn)), vnoise(q + vec2(17.3, -u_tn))) * 2.0 - 1.0);\n"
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
    "  if (u_mix < 0.5) o = mix(inc, fb, u_amt * 0.98);\n"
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

/* ---------- GL plumbing ---------- */

typedef struct { GLuint tex, fbo; int w, h; } Target;

enum { P_COPY, P_PATTERN, P_TIME, P_BEND, P_FEED, P_COLOR, P_LIMIT, P_N };
static GLuint prog[P_N];
static GLuint quad;
static Target src, atlas, work[2], fbout[2], lim[2];
static int W, H, tile_w, tile_h, cols, rows, cap, head = -1, count;
static int fb_cur, lim_cur;
static GLuint final_tex;
static float lfo_ph[PR_COUNT], lfo_noise[PR_COUNT][2], cyc;
static double bend_tm;

/* The shaders' clocks repeat, so hours of play never hand the GPU huge numbers (mobile GPUs
 * lose precision in sin() of large values). Each period is a whole number of turns of every
 * wave that uses that clock, so the wrap is invisible. */
#define T_WRAP   31.41592654   /* 10 pi: TIME waves (x0.6, x0.8), the test picture (x1, stripes) */
#define TM_WRAP  62.83185307   /* 20 pi: BEND waves (x1, x1.3) */
#define TN_WRAP  256.0         /* BEND noise: its pattern repeats every 256 cells */
static float wrapt(double t, double period) { return (float)fmod(t, period); }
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

int engine_init(int w, int h, int max_history)
{
    W = w; H = h;
    const char *fs[P_N] = { FS_COPY, FS_PATTERN, FS_TIME, FS_BEND, FS_FEED, FS_COLOR, FS_LIMIT };
    for (int i = 0; i < P_N; i++) if (!(prog[i] = program(fs[i]))) return 0;
    static const float q[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    glGenBuffers(1, &quad);
    glBindBuffer(GL_ARRAY_BUFFER, quad);
    glBufferData(GL_ARRAY_BUFFER, sizeof(q), q, GL_STATIC_DRAW);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    if (!target(&src, W, H)) return 0;
    for (int i = 0; i < 2; i++)
        if (!target(&work[i], W, H) || !target(&fbout[i], W, H) || !target(&lim[i], W, H)) return 0;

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
}

void engine_source_pattern(float t)
{
    use(P_PATTERN);
    glUniform1f(U("u_t"), wrapt(t, T_WRAP));
    draw_to(&src, 0, 0, W, H, 0);
}

void engine_clear_feedback(void)
{
    for (int i = 0; i < 2; i++) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbout[i].fbo);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* wobble: a slow movement added to a process's main (X) setting */
static float wobble(int p, const Proc *pr, float dt)
{
    const ProcDef *d = &PROC_DEF[p];
    int rate = (int)pr->v[ROW_WOBBLE(d)], shape = (int)pr->v[ROW_WSHAPE(d)];
    if (!rate) return 0;
    static const float hz[4] = { 0, .05f, .2f, .7f };
    float old = lfo_ph[p];
    lfo_ph[p] = fmodf(lfo_ph[p] + hz[rate] * dt, 1.f);
    if (lfo_ph[p] < old) { lfo_noise[p][0] = lfo_noise[p][1]; lfo_noise[p][1] = (float)((p * 7919 + (int)(old * 1e5f)) % 1000) / 500.f - 1.f; }
    float ph = lfo_ph[p], v;
    switch (shape) {
    case 1: v = ph < .5f ? 1.f : -1.f; break;
    case 2: v = ph * 2.f - 1.f; break;
    case 3: { float s = ph * ph * (3 - 2 * ph); v = lfo_noise[p][0] + (lfo_noise[p][1] - lfo_noise[p][0]) * s; } break;
    default: v = sinf(ph * 6.2832f);
    }
    return v * .25f;
}

void engine_step(const Proc pr[PR_COUNT], float t, float dt, int flash_limit, int freeze_history)
{
    float wx[PR_COUNT];
    for (int p = 0; p < PR_COUNT; p++) wx[p] = clampf(pr[p].x + wobble(p, &pr[p], dt), 0, 1);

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

    if (pr[PR_TIME].on) {
        const Proc *p = &pr[PR_TIME];
        use(P_TIME);
        tex(0, "u_cur", in);
        tex(1, "u_atlas", atlas.tex);
        glUniform1f(U("u_t"), wrapt(t, T_WRAP));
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
        in = work[wi].tex; wi ^= 1;
    }

    if (pr[PR_BEND].on) {
        const Proc *p = &pr[PR_BEND];
        static const float speed[4] = { 0, .4f, 1.2f, 3.5f };
        bend_tm += speed[(int)p->v[2] & 3] * dt;
        use(P_BEND);
        tex(0, "u_in", in);
        glUniform1f(U("u_t"), wrapt(t, T_WRAP));
        glUniform2f(U("u_px"), 1.f / W, 1.f / H);
        glUniform2f(U("u_pos"), p->px, p->py);
        glUniform1f(U("u_str"), wx[PR_BEND] * wx[PR_BEND] * p->amt);
        glUniform1f(U("u_scale"), p->y);
        glUniform1f(U("u_src"), p->v[0]);
        glUniform1f(U("u_edge"), p->v[1]);
        glUniform1f(U("u_tm"), wrapt(bend_tm, TM_WRAP));
        glUniform1f(U("u_tn"), wrapt(bend_tm * 0.3, TN_WRAP));
        draw_to(&work[wi], 0, 0, W, H, 0);
        in = work[wi].tex; wi ^= 1;
    }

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
        glUniform1f(U("u_key"), p->v[1]);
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

    if (pr[PR_COLOR].on) {
        const Proc *p = &pr[PR_COLOR];
        static const float cs[3] = { 0, .03f, .2f };
        cyc = fmodf(cyc + cs[(int)p->v[1] % 3] * dt, 1.f);
        use(P_COLOR);
        tex(0, "u_in", out);
        glUniform2f(U("u_pos"), p->px, p->py);
        glUniform1f(U("u_h"), wx[PR_COLOR] + cyc);
        glUniform1f(U("u_y"), p->y);
        glUniform1f(U("u_mode"), p->v[0]);
        glUniform1f(U("u_amt"), p->amt);
        draw_to(&work[wi], 0, 0, W, H, 0);
        out = work[wi].tex; wi ^= 1;
    }
    if (flash_limit) {
        use(P_LIMIT);
        tex(0, "u_in", out);
        tex(1, "u_prev", lim[lim_cur].tex);
        glUniform1f(U("u_k"), .14f);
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
    const Target *t = NULL;
    for (int i = 0; i < 2 && !t; i++) {
        if (lim[i].tex == final_tex) t = &lim[i];
        else if (fbout[i].tex == final_tex) t = &fbout[i];
        else if (work[i].tex == final_tex) t = &work[i];
    }
    if (!t) t = &src;
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void engine_blit(GLuint t, int sw, int sh)
{
    use(P_COPY);
    tex(0, "u_in", t);
    draw_to(NULL, 0, 0, sw, sh, 1);
}
