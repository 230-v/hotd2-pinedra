/* von_clip.h (Virtual-On, 2026-12-28): the tile accelerator's user clip, which SPEC VR2 leaves out (SPEC_VR2 section 7).

   Two players share the screen: each view's polygons carry a window of tiles (parameter type 1, then PCW bits 17-16 = 2, "inside only").
   The core draws them everywhere, so one view lay over the other. Here the polygons are cut at the window's sides on their way to the core:
   strips inside go as they are, those outside are left out, triangles across a side are cut and sent as strips of their own.
   1/w is linear on the screen; what goes with it (texture place, colours) is linear once multiplied by it.
   A window of the whole screen's width and height (one player) cuts nothing and costs a look at each parameter.
   One thread's: the one that writes the core's words. clip_put(words) is the way out. */
static void clip_put(const uint32_t *w, uint32_t n);
#define CLIP_OUT 256u
static struct {
    int win, inside;                             /* a window that cuts is set; this polygon is to be cut by it */
    float x0, y0, x1, y1;
    int half, fresh, list, solid, wide, sprite;  /* the parameter's second 32 bytes next; the list's first header to come */
    int kind, tex, uv16, flat;                   /* the vertex's colours: PCW's colour type */
    uint32_t v[3][16]; int code[3];              /* the strip's last corners */
    int n, odd, run;                             /* corners so far; the next triangle's sense; a strip of whole triangles is open */
    uint32_t pend[16]; int has;                  /* the last corner out, kept until it is known whether its strip ends there */
    uint32_t buf[CLIP_OUT][8], fill;
} cl = { .fresh = 1 };
unsigned long von_clip_cut, von_clip_out;        /* triangles cut, left out */

static inline float cl_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static inline uint32_t cl_u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void cl_flush(void) { if (cl.fill) clip_put(cl.buf[0], cl.fill), cl.fill = 0; }
static void cl_word(const uint32_t *w, int n)
{
    if (cl.fill + (uint32_t)n > CLIP_OUT) cl_flush();
    memcpy(cl.buf[cl.fill], w, 32u * (uint32_t)n), cl.fill += (uint32_t)n;
}
static void cl_corner(const uint32_t *v, int last)
{
    const int n = 1 + cl.wide;
    if (cl.has) cl_word(cl.pend, n);
    memcpy(cl.pend, v, 32u * (unsigned)n);
    cl.pend[0] = last ? 0xF0000000u : 0xE0000000u;
    cl.has = 1;
    if (last) cl_word(cl.pend, n), cl.has = 0;
}
static void cl_end_run(void)
{
    if (cl.has) cl.pend[0] = 0xF0000000u, cl_word(cl.pend, 1 + cl.wide), cl.has = 0;
    cl.run = 0;
}
static int cl_code(float x, float y) { return (x < cl.x0) | (x > cl.x1) << 1 | (y < cl.y0) << 2 | (y > cl.y1) << 3; }
static uint32_t cl_argb(uint32_t a, uint32_t b, double ka, double kb)
{
    uint32_t r = 0;
    for (int s = 0; s < 32; s += 8) {
        double c = (a >> s & 255) * ka + (b >> s & 255) * kb + 0.5;
        r |= (uint32_t)(c < 0 ? 0 : c > 255 ? 255 : c) << s;
    }
    return r;
}
/* the corner where the way from a to b meets a side, t of the way along */
static void cl_mix(uint32_t *o, const uint32_t *a, const uint32_t *b, double t, int axis, float at)
{
    const double za = cl_f(a[3]), zb = cl_f(b[3]), z = za + t * (zb - za);
    double kb = z > 0 ? t * zb / z : t, ka = 1.0 - kb;
#define MIXF(i) o[i] = cl_u((float)(cl_f(a[i]) * ka + cl_f(b[i]) * kb))
    memcpy(o, a, 64);
    o[1] = cl_u((float)((double)cl_f(a[1]) + t * ((double)cl_f(b[1]) - cl_f(a[1]))));
    o[2] = cl_u((float)((double)cl_f(a[2]) + t * ((double)cl_f(b[2]) - cl_f(a[2]))));
    o[1 + axis] = cl_u(at);
    o[3] = cl_u((float)z);
    if (cl.tex) {
        if (cl.uv16) {
            const float u = (float)(cl_f(a[4] & 0xFFFF0000u) * ka + cl_f(b[4] & 0xFFFF0000u) * kb), v = (float)(cl_f(a[4] << 16) * ka + cl_f(b[4] << 16) * kb);
            o[4] = (cl_u(u) & 0xFFFF0000u) | cl_u(v) >> 16;
        } else { MIXF(4); MIXF(5); }
    }
    if (cl.kind == 1) { for (int i = cl.wide ? 8 : 4, e = i + (cl.wide ? 8 : 4); i < e; i++) MIXF(i); }
    else if (cl.kind == 0) o[6] = cl_argb(a[6], b[6], ka, kb), o[7] = cl.tex ? cl_argb(a[7], b[7], ka, kb) : a[7];
    else { MIXF(6); if (cl.tex) MIXF(7); }
#undef MIXF
}
static void cl_cut(const uint32_t *a, const uint32_t *b, const uint32_t *c, int sides)
{
    uint32_t p[2][8][16]; int n = 3, k = 0;
    memcpy(p[0][0], a, 64), memcpy(p[0][1], b, 64), memcpy(p[0][2], c, 64);
    if (cl.flat) for (int i = 0; i < 2; i++) {   /* one colour, the last corner's */
        if (cl.kind != 1) p[0][i][6] = c[6], p[0][i][7] = c[7];
        else if (cl.wide) memcpy(p[0][i] + 8, c + 8, 32); else memcpy(p[0][i] + 4, c + 4, 16);
    }
    for (int s = 0; s < 4 && n; s++) {
        if (!(sides >> s & 1)) continue;
        const int axis = s >> 1; const float at = s == 0 ? cl.x0 : s == 1 ? cl.x1 : s == 2 ? cl.y0 : cl.y1; const double sg = s & 1 ? -1.0 : 1.0;
        int m = 0;
        for (int i = 0; i < n; i++) {
            const uint32_t *q = p[k][i], *r = p[k][(i + 1) % n];
            const double dq = sg * ((double)cl_f(q[1 + axis]) - at), dr = sg * ((double)cl_f(r[1 + axis]) - at);
            if (dq >= 0) memcpy(p[!k][m++], q, 64);
            if ((dq > 0 && dr < 0) || (dq < 0 && dr > 0)) {    /* always from the inner corner: a shared edge is cut at one place */
                if (dq > 0) cl_mix(p[!k][m++], q, r, dq / (dq - dr), axis, at); else cl_mix(p[!k][m++], r, q, dr / (dr - dq), axis, at);
            }
        }
        n = m, k = !k;
    }
    if (n < 3) { von_clip_out++; return; }
    von_clip_cut++;
    for (int i = 0, lo = 0, hi = n; i < n; i++)  /* 0, 1, n-1, 2, n-2, ... */
        cl_corner(p[k][i == 0 ? lo++ : i & 1 ? lo++ : --hi], i == n - 1);
}
static void cl_vertex(const uint32_t *w)
{
    const int last = w[0] >> 28 & 1;
    if (cl.n == 3) { memmove(cl.v[0], cl.v[1], 128); cl.code[0] = cl.code[1], cl.code[1] = cl.code[2], cl.n = 2; }
    memcpy(cl.v[cl.n], w, 32u * (unsigned)(1 + cl.wide));
    cl.code[cl.n++] = cl_code(cl_f(w[1]), cl_f(w[2]));
    if (cl.n == 3) {
        const int any = cl.code[0] | cl.code[1] | cl.code[2], all = cl.code[0] & cl.code[1] & cl.code[2];
        if (!any) {
            if (!cl.run) {
                if (cl.odd) cl_corner(cl.v[0], 0);           /* (a triangle of no size: the next one keeps its sense) */
                cl_corner(cl.v[0], 0), cl_corner(cl.v[1], 0);
                cl.run = 1;
            }
            cl_corner(cl.v[2], 0);
        } else {
            cl_end_run();
            if (all) von_clip_out++;
            else if (cl.odd) cl_cut(cl.v[1], cl.v[0], cl.v[2], any);
            else cl_cut(cl.v[0], cl.v[1], cl.v[2], any);
        }
        cl.odd ^= 1;
    }
    if (last) cl_end_run(), cl.n = cl.odd = 0;
}
/* a sprite (A, B, C; D's x and y): whole, left out, or, upright as the game's are, its corners moved in */
static void cl_sprite(uint32_t *w)
{
    float x[4], y[4]; int any = 0, all = 15;
    static const int at[4] = { 1, 4, 7, 10 };
    for (int i = 0; i < 4; i++) { x[i] = cl_f(w[at[i]]), y[i] = cl_f(w[at[i] + 1]); const int c = cl_code(x[i], y[i]); any |= c, all &= c; }
    if (all) { von_clip_out++; return; }
    if (any) {
        const int h = y[0] == y[1] && x[1] == x[2] && y[2] == y[3] && x[3] == x[0], v = x[0] == x[1] && y[1] == y[2] && x[2] == x[3] && y[3] == y[0];
        if (h || v) {
            float u[4], t[4];
            for (int i = 0; i < 3; i++) u[i] = cl_f(w[13 + i] & 0xFFFF0000u), t[i] = cl_f(w[13 + i] << 16);
            float nx[4], ny[4], nu[3], nt[3];
            for (int i = 0; i < 4; i++) nx[i] = x[i] < cl.x0 ? cl.x0 : x[i] > cl.x1 ? cl.x1 : x[i], ny[i] = y[i] < cl.y0 ? cl.y0 : y[i] > cl.y1 ? cl.y1 : y[i];
            for (int i = 0; i < 3; i++) {        /* along B-A and B-C */
                const float ax = x[0] - x[1], ay = y[0] - y[1], cx = x[2] - x[1], cy = y[2] - y[1], dx = nx[i] - x[1], dy = ny[i] - y[1];
                const float la = ax * ax + ay * ay, lc = cx * cx + cy * cy, ka = la > 0 ? (dx * ax + dy * ay) / la : 0, kc = lc > 0 ? (dx * cx + dy * cy) / lc : 0;
                nu[i] = u[1] + ka * (u[0] - u[1]) + kc * (u[2] - u[1]), nt[i] = t[1] + ka * (t[0] - t[1]) + kc * (t[2] - t[1]);
            }
            for (int i = 0; i < 4; i++) w[at[i]] = cl_u(nx[i]), w[at[i] + 1] = cl_u(ny[i]);
            if (cl.tex) for (int i = 0; i < 3; i++) w[13 + i] = (cl_u(nu[i]) & 0xFFFF0000u) | cl_u(nt[i]) >> 16;
            von_clip_cut++;
        }
    }
    cl_word(w, 2);
}
/* n parameters of 32 bytes on their way; down: how far the picture was lowered */
static void clip_words(const uint32_t *w, uint32_t n, float down)
{
    static uint32_t two[16];
    const uint32_t *from = w; uint32_t plain = 0;             /* words that go as they are, not yet sent */
#define PLAIN() do { if (plain) { cl_flush(); clip_put(from, plain); plain = 0; } } while (0)
    for (; n--; w += 8) {
        const uint32_t p = w[0], t = p >> 29;
        const int second = cl.half;
        if (second) cl.half = 0;
        else if (t == 0) cl.fresh = 1;
        else if (t == 1) {
            cl.x0 = 32.0f * (float)(w[4] & 63), cl.y0 = 32.0f * (float)(w[5] & 15) + down, cl.x1 = 32.0f * (float)((w[6] & 63) + 1), cl.y1 = 32.0f * (float)((w[7] & 15) + 1) + down;
            cl.win = !(cl.x0 <= 0 && cl.x1 >= 640 && (w[5] & 15) == 0 && (w[7] & 15) >= 13);
        } else if (t == 4 || t == 5) {
            if (cl.fresh) cl.list = (int)(p >> 24 & 7), cl.fresh = 0;
            const int volume = cl.list == 1 || cl.list == 3;
            cl.kind = (int)(p >> 4 & 3), cl.tex = p >> 3 & 1, cl.uv16 = p & 1, cl.flat = !(p & 2);
            cl.sprite = t == 5, cl.solid = t == 5 || volume;
            cl.wide = !cl.solid && cl.kind == 1 && cl.tex;
            cl.inside = cl.win && !volume && (p >> 16 & 3) == 2;
            cl.half = !cl.solid && cl.kind == 2 && (p & 12) == 12;
            cl.n = cl.odd = cl.run = 0;
        } else if (t == 7) {
            cl.half = cl.solid || cl.wide;
            if (cl.inside) {
                PLAIN();
                if (cl.half) memcpy(two, w, 32); else cl_vertex(w);
                continue;
            }
        }
        if (second && cl.inside && two[0] >> 29 == 7) {       /* a corner's (a sprite's) second half */
            PLAIN();
            memcpy(two + 8, w, 32);
            if (cl.sprite) cl_sprite(two); else cl_vertex(two);
            two[0] = 0;
            continue;
        }
        if (!plain) from = w;
        plain++;
    }
    PLAIN();
    cl_flush();
#undef PLAIN
}
