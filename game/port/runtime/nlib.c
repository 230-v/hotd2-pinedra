#include <math.h>
#include <stdlib.h>
#include "port.h"
#include "game.h"
/* nlib.c: host C for code of the NAOMI library (0x0C0739C0-0x0C089F26) the game reaches and the decomp lists no
   function for, or has no C for. */
#include <stdint.h>
#include <stdio.h>

#define U32(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define U8(a) (*(volatile uint8_t *)(uintptr_t)(a))

/* nlSetIntrFunction's setters for events 0-2 are functions of their own in Crazy Taxi (nlIntrSetEORFunction,
   nlIntrSetEvent900Function, nlIntrSetEvent920Function, with C): no host entry is needed for them here */

/* --- matrices: the current matrix is the SH-4's XMTRX (shim.c's port_xmtrx), column by column -------------------- */

#include <string.h>
#include "play_math.h"

#include "pnd_fast.h"
/* nlMultiMatrix(m), nlMultiMatrix8(m): XMTRX = XMTRX . M, each column of M through FTRV (the console's bits) */
static void multi(uint32_t m)
{
    float r[16], c[16];
    extern void pnd_sa_ftrv4(const float m[16], const float v[16], float out[16]);   /* Pinedra (local, ct_speed9.py) */
    memcpy(c, (const void *)(uintptr_t)m, sizeof c);
    if (PND_FAST)                               /* Pinedra (local, ct_speed12.py) */
        pnd_mul4_fast(port_xmtrx, c, r);
    else
        pnd_sa_ftrv4(port_xmtrx, c, r);
    memcpy(port_xmtrx, r, sizeof r);
}
void nl_multi_matrix(uint32_t m) __asm__("nlMultiMatrix");
void nl_multi_matrix(uint32_t m) { multi(m); }
void nl_multi_matrix8(uint32_t m) __asm__("nlMultiMatrix8");
void nl_multi_matrix8(uint32_t m) { multi(m); }

/* nlScale(sx, sy, sz): XMTRX's first three columns scaled */
void nl_scale(float sx, float sy, float sz) __asm__("nlScale");
void nl_scale(float sx, float sy, float sz)
{
    for (int i = 0; i < 4; i++) {
        port_xmtrx[i] *= sx;
        port_xmtrx[4 + i] *= sy;
        port_xmtrx[8 + i] *= sz;
    }
}

/* setBorderColor(rgb): Kamui's border colour, opaque */
int32_t kmSetBorderColor(uint32_t argb);
int32_t set_border_color(uint32_t rgb) __asm__("setBorderColor");
int32_t set_border_color(uint32_t rgb) { return kmSetBorderColor(rgb | 0xFF000000u); }

/* nlSynchFunction(fn): the function Kamui calls while it waits for the V-blank */
int32_t kmSetWaitVsyncCallback(uint32_t fn, uint32_t arg);
int32_t nl_synch_function(uint32_t fn) __asm__("nlSynchFunction");
int32_t nl_synch_function(uint32_t fn)
{
    kmSetWaitVsyncCallback(fn, 0);
    return 0;
}

/* nlObjPutInit: the objects' global ambience from the library's, and the specular table at 0x8C2B3578 (32 rows of 128:
   row r, column c: ((c * K1 / K2 + K3)^2 * 2 - 1)^2 to the power r, rows 0 and 1 the power 1). The constants are the
   ones in its literal pool; the arithmetic runs under the game's rounding */
void nl_obj_put_init(void) __asm__("nlObjPutInit");
void nl_obj_put_init(void)
{
    float k1, k2, k3;
    memcpy(&k1, (const void *)(uintptr_t)0x8C07AE58u, 4);
    memcpy(&k3, (const void *)(uintptr_t)0x8C07AE5Cu, 4);
    memcpy(&k2, (const void *)(uintptr_t)0x8C07AE60u, 4);
    *(volatile float *)(uintptr_t)0x8C2B316Cu = *(volatile float *)(uintptr_t)0x8C14A910u;
    U32(0x8C2B3568u) = 0;
    for (int row = 0; row < 32; row++)
        for (int col = 0; col < 128; col++) {
            volatile float f = (float)col;
            f = f * k1;
            f = f / k2;
            float x = f + k3;
            x = x * x;
            x = x + x;
            x = x - 1.0f;
            x = x * x;
            float v = x;
            if (row >= 2) {
                v = 1.0f;
                for (int k = 0; k < row; k++)
                    v = v * x;
            }
            *(volatile float *)(uintptr_t)(0x8C2B3578u + (uint32_t)row * 512u + (uint32_t)col * 4u) = v;
        }
}

/* --- the models' kernel: nlobjput_sub, nlobjput_sub_trnsl, displaypolygondata_sidx(_trnsl) -------------------------

   The library's assembly (nlobjput_sub at 0x0C07B340, displaypolygondata_sidx at 0x0C081660) takes a model in the NAOMI library's format and sends it to the tile
   accelerator: per mesh a polygon header, per strip its vertices transformed by XMTRX, lit, and near-clipped. This is
   that kernel in C, from its disassembly; its output goes where the assembly's store queues write: the vertex buffer
   of the polygon's list (the list pointers, list_ptr_array below), so it reaches the TA with the rest of the frame.

   The model: a format word (0 or 1) at +0, its meshes from +0x18. A mesh: PCW, ISP, TSP, TCW, the bounding sphere's
   centre and radius (+0x10), the shading row at +0x24 (a byte: >= 0 lit, -1 unlit, -2 bump, -3 vertex colours), the
   ambient at +0x28, the face colour (A R G B) at +0x2C, the offset colour at +0x3C, the size of its strips at +0x4C,
   the strips from +0x50; the next mesh follows (its PCW), 0 ends the model. A strip: flags (bits 0-1 the cull mode,
   0x10 a strip, else triangles), a count, the vertices: 32 bytes (position, normal, u, v; bit 0 of the first word
   set), or 8 bytes referring to an earlier vertex (+4: its offset from the reference's end).

   The lighting context (0x8C2B3150): words 0-2 the eye vector (specular), word 3 the near W (bit 0 a flag), words 4-6
   the light's direction in the model's space, word 7 the ambient's scale. Each vertex's intensity: the mesh's ambient
   (scaled) plus max(0, normal . light). Specular highlights and the saturation, bump and vertex colour variants are
   drawn as plain lit meshes. */

void hw_bus_write(uint32_t a, const void *src, uint32_t n);
int32_t nlPopMatrix(int32_t n);

#define F32(a) (*(volatile float *)(uintptr_t)(a))

struct mvert { float w, xw, yw, u, v, i, o, c[4]; };  /* i, o: base and offset intensity */  /* c: A R G B, for meshes with vertex colours */

static uint32_t list_ptr_array(void) { return U32(GAME_NL_LIST_PTRS); }

/* ta_emit: n bytes onto list `list`'s buffer, advancing its pointer as the kernel's store queues do. The buffers in RAM
   sit one after another (Kamui gives a list it was not asked for no room: its pointer sits at the end of RAM), so a
   buffer ends where the next list's pointer, or RAM, begins: data that would pass that is dropped (the console's
   kernel never gets there; written on, it ran past RAM's end and came round onto the exception vectors at
   0x8C000000). The TA's input (0x10000000, a FIFO) has no end. Each list that fills up says so once */
/* PORT_DEBUG_LISTS: what fills the lists, per frame (port_models_frame_end reports a frame whose translucent list
   passes 700 KB: the models that wrote most, how often, their alpha and callers) */
static int list_debug = -1;
static uint32_t emitted[5];
static struct use { uint32_t obj, bytes, calls; float alpha; void *bt[6]; int nbt; } uses[512];
static int nuses;
static struct use *cur_use;

static void ta_emit_run(int list, const void *data, uint32_t n, uint32_t unit);
/* Pinedra (local, ct_models.py): the kernel's sums on the second core (pnd_models.c) */
struct pnd_mparam {
    uint32_t obj;
    float alpha, near, lx, ly, lz, ex, ey, ez, amb_scale, fade[3], fade_ofs[3];
    uint32_t pcw_or, tsp_or;
    float m[16];
};
struct strip_in { uint32_t p, end; int nv; float amb; int shading, vcol; };
int pnd_models_active(void);
uint32_t pnd_models_copy_max(void);
int pnd_models_layouts(void);
void pnd_models_direct(void);
const void *pnd_models_keep(const void *param, unsigned size, uint32_t bytes, int copy);
void pnd_models_strip(const void *job, unsigned size, uint32_t ta_lo, uint32_t ta_hi);
void pnd_models_job(int kind, const void *job, unsigned size, uint32_t ta_lo, uint32_t ta_hi);
uint8_t *pvr_ta_reserve_poly(const uint32_t *w, uint32_t bytes, int *dropped, uint32_t *at);
int pnd_models_checking(void);
void pnd_models_count(int what);
uint8_t *pvr_ta_reserve(uint32_t bytes, int *dropped, uint32_t *at);
static __thread int strip_only;                 /* emit_strip: the words only (strip_words), for a place taken */
static __thread uint8_t *strip_check;           /* PND_STRIP_CHECK: where emit_vertex's bytes go while a strip is checked */
static __thread uint32_t strip_check_n;
static void ta_emit(int list, const void *data, uint32_t n)
{
    if (strip_check) {
        memcpy(strip_check + strip_check_n, data, n);
        strip_check_n += n;
        return;
    }
    ta_emit_run(list, data, n, n);
}

/* Pinedra (local, ct_speed8.py): n bytes in units (a strip's vertices), as that many calls of the old ta_emit would
   have left them: a RAM buffer short of room takes the units that fit */
static void ta_emit_run(int list, const void *data, uint32_t n, uint32_t unit)
{
    if (list_debug > 0 && list >= 0 && list < 5) {
        emitted[list] += n;
        if (cur_use && list == 2)
            cur_use->bytes += n;
    }
    uint32_t arr = list_ptr_array();
    if (!arr || list < 0 || list > 4)
        return;
    uint32_t dst = U32(arr + 4u * (uint32_t)list);
    if (!dst)
        return;
    uint32_t phys = dst & 0x1FFFFFFFu;
    if (phys >= 0x0C000000u && phys < 0x10000000u) {     /* RAM, and past its end (the bus mirrors it back to the start) */
        uint32_t limit = 0x0D000000u;
        for (int k = 0; k < 5; k++) {
            uint32_t o = U32(arr + 4u * (uint32_t)k) & 0x1FFFFFFFu;
            if (k != list && o > phys && o < limit)
                limit = o;
        }
        if (phys >= 0x0D000000u || phys + n > limit) {
            static int warned[5];
            if (!warned[list]++)
                fprintf(stderr, PORT_NAME ": list %d's buffer is full at %08X (it ends at %08X): its polygons are dropped\n",
                        list, dst, 0x80000000u | limit);
            uint32_t room = limit > phys ? (limit - phys) / unit * unit : 0;
            if (room < n)
                n = room;
            if (!n)
                return;
        }
    }
    hw_bus_write(dst, data, n);
    U32(arr + 4u * (uint32_t)list) = dst + n;
}

static float fbits(uint32_t v) { float f; memcpy(&f, &v, 4); return f; }
static uint32_t ubits(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }

/* one vertex, projected, as the TA's intensity vertex (kind 7: float u v; kind 2 untextured) */
static void emit_vertex(int list, uint32_t pcw, const struct mvert *m, int end)
{
    uint32_t w[16] = {0};
    float iw = 1.0f / m->w;
    w[0] = 0xE0000000u | (end ? 0x10000000u : 0);
    w[1] = ubits(m->xw * iw);
    w[2] = ubits(m->yw * iw);
    w[3] = ubits(iw);
    if (((pcw >> 4) & 3) == 1) {               /* float colours: kind 5 (textured, 64 bytes) or kind 1 */
        if (pcw & 8) {
            w[4] = ubits(m->u);
            w[5] = ubits(m->v);
            for (int k = 0; k < 4; k++)
                w[8 + k] = ubits(m->c[k]);
            ta_emit(list, w, 64);
        } else {
            for (int k = 0; k < 4; k++)
                w[4 + k] = ubits(m->c[k]);
            ta_emit(list, w, 32);
        }
        return;
    }
    if (pcw & 8) {
        w[4] = ubits(m->u);
        w[5] = ubits(m->v);
    }
    w[6] = ubits(m->i);
    w[7] = ubits(m->o);
    ta_emit(list, w, 32);
}

/* Pinedra (local, ct_speed8.py): a strip's vertices as emit_vertex makes them one by one (the same sums in the same
   order), side by side, handed on at once */
static __thread uint32_t strip_words[8192 * 16];
static void emit_vertex(int list, uint32_t pcw, const struct mvert *m, int end);
static uint8_t *strip_check_old(void)
{
    static __thread uint8_t old[8192 * 64];
    return old;
}
static void strip_compare(int check, uint32_t size)
{
    if (check && (strip_check_n != size || memcmp(strip_check_old(), strip_words, size) != 0)) {
        fprintf(stderr, PORT_NAME ": strip check FAILED: %u bytes one by one, %u at once\n", strip_check_n, size);
        abort();
    }
}
static void emit_strip(int list, uint32_t pcw, const struct mvert *sv, int nv)
{
    uint32_t *w = strip_words;
    const int textured = (pcw & 8) != 0;
    static int check = -1;                      /* PND_STRIP_CHECK=1: every strip against emit_vertex's bytes */
    if (check < 0)
        check = getenv("PND_STRIP_CHECK") != 0;
    if (check && !strip_only) {
        uint8_t *old = strip_check_old();
        static unsigned long strips;
        uint32_t size = (uint32_t)nv * ((((pcw >> 4) & 3) == 1 && textured) ? 64u : 32u);
        strip_check = old;
        strip_check_n = 0;
        for (int k = 0; k < nv; k++)
            emit_vertex(list, pcw, &sv[k], k == nv - 1);
        strip_check = 0;
        (void)size;
        if (!(++strips & 0xFFFF))
            fprintf(stderr, PORT_NAME ": strip check: %lu strips the same\n", strips);
    }
    if (((pcw >> 4) & 3) != 1) {
        for (int k = 0; k < nv; k++, w += 8) {
            const struct mvert *m = &sv[k];
            float iw = 1.0f / m->w;
            w[0] = 0xE0000000u | (k == nv - 1 ? 0x10000000u : 0);
            w[1] = ubits(m->xw * iw);
            w[2] = ubits(m->yw * iw);
            w[3] = ubits(iw);
            w[4] = textured ? ubits(m->u) : 0;
            w[5] = textured ? ubits(m->v) : 0;
            w[6] = ubits(m->i);
            w[7] = ubits(m->o);
        }
        if (strip_only)
            return;
        strip_compare(check, (uint32_t)nv * 32u);
        ta_emit_run(list, strip_words, (uint32_t)nv * 32u, 32);
    } else if (textured) {                      /* float colours: kind 5, 64 bytes */
        for (int k = 0; k < nv; k++, w += 16) {
            const struct mvert *m = &sv[k];
            float iw = 1.0f / m->w;
            w[0] = 0xE0000000u | (k == nv - 1 ? 0x10000000u : 0);
            w[1] = ubits(m->xw * iw);
            w[2] = ubits(m->yw * iw);
            w[3] = ubits(iw);
            w[4] = ubits(m->u);
            w[5] = ubits(m->v);
            w[6] = w[7] = 0;
            for (int c = 0; c < 4; c++)
                w[8 + c] = ubits(m->c[c]);
            w[12] = w[13] = w[14] = w[15] = 0;
        }
        if (strip_only)
            return;
        strip_compare(check, (uint32_t)nv * 64u);
        ta_emit_run(list, strip_words, (uint32_t)nv * 64u, 64);
    } else {                                    /* kind 1 */
        for (int k = 0; k < nv; k++, w += 8) {
            const struct mvert *m = &sv[k];
            float iw = 1.0f / m->w;
            w[0] = 0xE0000000u | (k == nv - 1 ? 0x10000000u : 0);
            w[1] = ubits(m->xw * iw);
            w[2] = ubits(m->yw * iw);
            w[3] = ubits(iw);
            for (int c = 0; c < 4; c++)
                w[4 + c] = ubits(m->c[c]);
        }
        if (strip_only)
            return;
        strip_compare(check, (uint32_t)nv * 32u);
        ta_emit_run(list, strip_words, (uint32_t)nv * 32u, 32);
    }
}

/* a triangle, clipped against W = near: none, or a fan of one or two triangles */
static void emit_tri(int list, uint32_t pcw, const struct mvert *a, const struct mvert *b, const struct mvert *c, float near)
{
    const struct mvert *in[3] = {a, b, c};
    struct mvert out[4];
    int n = 0;
    for (int k = 0; k < 3; k++) {
        const struct mvert *p = in[k], *q = in[(k + 1) % 3];
        int pin = p->w >= near, qin = q->w >= near;
        if (pin)
            out[n++] = *p;
        if (pin != qin) {
            float t = (near - p->w) / (q->w - p->w);
            struct mvert r;
            r.w = near;
            r.xw = p->xw + t * (q->xw - p->xw);
            r.yw = p->yw + t * (q->yw - p->yw);
            r.u = p->u + t * (q->u - p->u);
            r.v = p->v + t * (q->v - p->v);
            r.i = p->i + t * (q->i - p->i);
            r.o = p->o + t * (q->o - p->o);
            for (int c = 0; c < 4; c++)
                r.c[c] = p->c[c] + t * (q->c[c] - p->c[c]);
            out[n++] = r;
        }
    }
    if (n < 3)
        return;
    /* a strip of n vertices in fan order: 0 1 (n-1) 2 for a quad */
    if (n == 3) {
        emit_vertex(list, pcw, &out[0], 0);
        emit_vertex(list, pcw, &out[1], 0);
        emit_vertex(list, pcw, &out[2], 1);
    } else {
        emit_vertex(list, pcw, &out[0], 0);
        emit_vertex(list, pcw, &out[1], 0);
        emit_vertex(list, pcw, &out[3], 0);
        emit_vertex(list, pcw, &out[2], 1);
    }
}

/* F12 (platform.c): the next frame's model draws, with the matrix and the game's callers, to models.txt */
int port_dump_models;
static FILE *model_dump;

static int use_cmp(const void *a, const void *b)
{
    const struct use *x = a, *y = b;
    return x->bytes < y->bytes ? 1 : x->bytes > y->bytes ? -1 : 0;
}

void port_models_frame_end(void)
{
    if (list_debug > 0) {
        extern unsigned long port_frames;
        uint32_t arr = U32(GAME_NL_LIST_PTRS);
        uint32_t l2 = arr ? U32(arr + 8) : 0;
        static uint32_t base2;
        if (!base2 || (l2 && l2 < base2))
            base2 = l2;
        uint32_t used = l2 - base2;
        if (l2 && used > 700u * 1024u) {
            fprintf(stderr, PORT_NAME ": frame %lu: the translucent list holds %u KB (%u KB of it from models); its biggest writers:\n",
                    port_frames, used >> 10, emitted[2] >> 10);
            qsort(uses, (size_t)nuses, sizeof uses[0], use_cmp);
            for (int i = 0; i < nuses && i < 8; i++) {
                fprintf(stderr, "  model %08X: %u KB in %u draws, alpha %g, callers", uses[i].obj, uses[i].bytes >> 10,
                        uses[i].calls, uses[i].alpha);
                for (int k = 1; k < uses[i].nbt; k++)
                    fprintf(stderr, " %p", uses[i].bt[k]);
                fprintf(stderr, "\n");
            }
        }
        memset(emitted, 0, sizeof emitted);
        nuses = 0;
        cur_use = 0;
    }
    if (model_dump) {
        fclose(model_dump);
        model_dump = 0;
        port_dump_models = 0;
    } else if (port_dump_models)
        model_dump = fopen("models.txt", "w");
}

#include <execinfo.h>

/* whether a bounding sphere (model space: centre, radius) is wholly out of sight: behind the near plane, or off the
   screen (640 x 480, a margin around it) on its projected bounds, taken over the box the sphere fits in. The console's
   kernel culls meshes on these spheres; drawing them all made a stadium's crowd fill the translucent list's buffer */
static int sphere_unseen(const float *m, const float *len, float cx, float cy, float cz, float r, float near)
{
    if (!(r > 0.0f))
        return 0;
    float w = m[0] * cx + m[4] * cy + m[8] * cz + m[12];
    float x = m[1] * cx + m[5] * cy + m[9] * cz + m[13];
    float y = m[2] * cx + m[6] * cy + m[10] * cz + m[14];
    float rw = r * len[0];                      /* Pinedra (local, ct_speed8.py): the lengths once a model (draw_model) */
    float rx = r * len[1];
    float ry = r * len[2];
    if (w + rw < near)
        return 1;                               /* wholly behind */
    if (w - rw <= near)
        return 0;                               /* across the near plane: clipped, not culled */
    float w0 = w - rw, w1 = w + rw;
    float xlo = fminf((x - rx) / w0, (x - rx) / w1), xhi = fmaxf((x + rx) / w0, (x + rx) / w1);
    float ylo = fminf((y - ry) / w0, (y - ry) / w1), yhi = fmaxf((y + ry) / w0, (y + ry) / w1);
    const float margin = 64.0f;
    return xhi < -margin || xlo > 640.0f + margin || yhi < -margin || ylo > 480.0f + margin;
}


/* Pinedra (local, ct_models.py): the kernel's sums on the second core (pnd_models.c). A sphere wholly in front of
   the near plane, with room for the vertices' own rounding: no vertex in it can need clipping (sphere_unseen's sums) */
static int sphere_front(const float *m, const float *len, float cx, float cy, float cz, float r, float near)
{
    if (!(r > 0.0f))
        return 0;
    float w = m[0] * cx + m[4] * cy + m[8] * cz + m[12];
    float rw = r * len[0];
    float lo = w - rw;
    return lo > near && lo - near > (w + rw) * (1.0f / 4096.0f);
}

static __thread struct mvert model_sv[8192];

/* a strip's vertices transformed and lit (the kernel's loop as it was): 1 when one is behind the near plane; *pe the
   strip's end */
static int strip_vertices(const struct pnd_mparam *q, const struct strip_in *in, struct mvert *sv, uint32_t *pe)
{
    const float alpha = q->alpha, near = q->near, lx = q->lx, ly = q->ly, lz = q->lz, ex = q->ex, ey = q->ey, ez = q->ez;
    const float *fade = q->fade, *m = q->m;
    const float amb = in->amb;
    const int8_t shading = (int8_t)in->shading;
    const int vcol = in->vcol;
    uint32_t p = in->p;
    const uint32_t end = in->end;
    const int nv = in->nv;
    int need_clip = 0;
    static int ahead = -1;                      /* Pinedra (local, ct_speed11.py) */
    if (ahead < 0)
        ahead = getenv("PND_PREFETCH") ? atoi(getenv("PND_PREFETCH")) : 128;
    for (int k = 0; k < nv && p < end; k++) {
        if (ahead)
            __builtin_prefetch((const void *)(uintptr_t)(p + (uint32_t)ahead));
        uint32_t vp = p;
        if (!(U32(p) & 1)) {             /* a reference to an earlier vertex */
            vp = p + 8 + U32(p + 4);
            if (vp - p + 0x100000u > 0x200000u) /* Pinedra (local, ct_models2.py): no model reaches that far */
                vp = p;
            p += 8;
        } else
            p += 32;
        float x = F32(vp), y = F32(vp + 4), z = F32(vp + 8);
        float nx = F32(vp + 12), ny = F32(vp + 16), nz = F32(vp + 20);
        struct mvert *o = &sv[k];
        o->w = m[0] * x + m[4] * y + m[8] * z + m[12];
        o->xw = m[1] * x + m[5] * y + m[9] * z + m[13];
        o->yw = m[2] * x + m[6] * y + m[10] * z + m[14];
        o->u = F32(vp + 24);
        o->v = F32(vp + 28);
        if (vcol) {
            /* +12: the normal in three signed bytes, the fourth > 0 when lit; +16: the colour A R G B */
            uint32_t pn = U32(vp + 12), pc = U32(vp + 16);
            float li = 1.0f;
            if ((int8_t)(pn >> 24) > 0) {
                float d = ((int8_t)pn * lx + (int8_t)(pn >> 8) * ly + (int8_t)(pn >> 16) * lz) * (1.0f / 128.0f);
                li = amb + (d > 0 ? d : 0);
            }
            o->c[0] = (float)(pc >> 24) * (1.0f / 255.0f) * alpha;
            o->c[1] = (float)((pc >> 16) & 255) * (1.0f / 255.0f) * fade[0] * li;
            o->c[2] = (float)((pc >> 8) & 255) * (1.0f / 255.0f) * fade[1] * li;
            o->c[3] = (float)(pc & 255) * (1.0f / 255.0f) * fade[2] * li;
            o->i = 1.0f;
            o->o = 0.0f;
        } else {
            /* the kernel's three shadings: -1 unlit; 0 lit (ambient + max(0, n.L)); > 0 lit, and the offset
               intensity from the specular table: (int)(n.E) past 309 indexes row `shading` (0x8C2B30A4 +
               shading * 512 + index * 4) */
            float d = nx * lx + ny * ly + nz * lz;
            o->i = shading == -1 ? 1.0f : amb + (d > 0 ? d : 0);
            o->o = 0.0f;
            if (shading > 0) {
                int idx = (int)(nx * ex + ny * ey + nz * ez);
                if (idx > 309 && idx < 65536)
                    o->o = F32(0x8C2B30A4u + (uint32_t)shading * 512u + (uint32_t)idx * 4u);
            }
        }
        if (o->w < near)
            need_clip = 1;
    }
    *pe = p;
    return need_clip;
}

/* the place of n bytes (units of `unit`) of list `list`, for the worker to fill, the list's pointer moved on as
   ta_emit_run moves it: 1 with *at and *fit (*at 0: nothing to fill, as where ta_emit_run sends nothing) and the
   place's offset in the core's memory (*ta_lo, ~0 in RAM); 0: not this way (the bytes are to be sent) */
static int ta_reserve(int list, uint32_t n, uint32_t unit, const uint32_t *poly, uint8_t **at, uint32_t *fit, uint32_t *ta_lo)
{
    *at = 0;
    *fit = 0;
    *ta_lo = ~0u;
    if (list_debug > 0)
        return 0;
    uint32_t arr = list_ptr_array();
    if (!arr || list < 0 || list > 4)
        return 1;
    uint32_t dst = U32(arr + 4u * (uint32_t)list);
    if (!dst)
        return 1;
    uint32_t phys = dst & 0x1FFFFFFFu;
    if (phys >= 0x0C000000u && phys < 0x10000000u) {
        uint32_t limit = 0x0D000000u;
        for (int k = 0; k < 5; k++) {
            uint32_t o = U32(arr + 4u * (uint32_t)k) & 0x1FFFFFFFu;
            if (k != list && o > phys && o < limit)
                limit = o;
        }
        if (phys >= 0x0D000000u || phys + n > limit) {
            static int warned[5];
            if (!warned[list]++)
                fprintf(stderr, PORT_NAME ": list %d's buffer is full at %08X (it ends at %08X): its polygons are dropped\n",
                        list, dst, 0x80000000u | limit);
            uint32_t room = limit > phys ? (limit - phys) / unit * unit : 0;
            if (room < n)
                n = room;
            if (!n)
                return 1;
        }
        *at = (uint8_t *)(uintptr_t)(0x8C000000u | (phys & 0x00FFFFFFu));
        *fit = n;
        U32(arr + 4u * (uint32_t)list) = dst + n;
        return 1;
    }
    if ((phys >= 0x10000000u && phys < 0x10800000u) || (phys >= 0x12000000u && phys < 0x12800000u)) {
        int dropped;
        uint8_t *place = poly ? pvr_ta_reserve_poly(poly, n, &dropped, ta_lo) : pvr_ta_reserve(n, &dropped, ta_lo);
        if (!place && !dropped)
            return 0;
        if (place) {
            *at = place;
            *fit = n;
        } else
            *ta_lo = ~0u;
        U32(arr + 4u * (uint32_t)list) = dst + n;
        return 1;
    }
    return 0;
}

struct pnd_strip {
    const struct pnd_mparam *q;
    struct strip_in in;
    uint32_t pcw, fit, bytes;
    uint8_t *at, *expect;
};
static void emit_strip(int list, uint32_t pcw, const struct mvert *sv, int nv);

/* a strip of a mesh in front of the near plane to the worker: 1 when its place is taken (0: its sums here) */
static int strip_put(const struct pnd_mparam *q, const struct strip_in *in, uint32_t pcw, int list)
{
    uint32_t unit = (((pcw >> 4) & 3) == 1 && (pcw & 8)) ? 64u : 32u, bytes = (uint32_t)in->nv * unit;
    struct pnd_strip s;
    s.expect = 0;
    if (pnd_models_checking()) {                /* its words here too, as the kernel makes them */
        uint32_t pe;
        if (strip_vertices(q, in, model_sv, &pe)) {
            pnd_models_count(0);                /* a vertex behind the near plane after all: the kernel's way */
            return 0;
        }
        strip_only = 1;
        emit_strip(0, pcw, model_sv, in->nv);
        strip_only = 0;
        s.expect = malloc(bytes);
        memcpy(s.expect, strip_words, bytes);
    }
    uint32_t ta_lo;
    if (!ta_reserve(list, bytes, unit, 0, &s.at, &s.fit, &ta_lo)) {
        free(s.expect);
        return 0;
    }
    if (!s.at) {                                /* nowhere to go: counted where it was to be, nothing to fill */
        free(s.expect);
        return 1;
    }
    s.q = q;
    s.in = *in;
    s.pcw = pcw;
    s.bytes = bytes;
    pnd_models_strip(&s, sizeof s, ta_lo, ta_lo + bytes);
    return 1;
}

/* the worker: a queued strip's sums, its words into its place */
void pnd_strip_run(const void *job)
{
    struct pnd_strip s;
    memcpy(&s, job, sizeof s);
    uint32_t pe;
    if (strip_vertices(s.q, &s.in, model_sv, &pe))
        pnd_models_count(1);
    strip_only = 1;
    emit_strip(0, s.pcw, model_sv, s.in.nv);
    strip_only = 0;
    if (s.expect) {
        pnd_models_count(memcmp(s.expect, strip_words, s.bytes) != 0 ? 2 : 3);
        free(s.expect);
    }
    memcpy(s.at, strip_words, s.fit);
}

/* a model's bytes: its header and meshes, up to the zero that ends them (what the kernel reads of it) */
uint32_t pnd_model_bytes(uint32_t obj)
{
    uint32_t mesh = obj + 0x18;
    for (int guard = 0; guard < 4096 && U32(mesh) != 0; guard++)
        mesh = mesh + 0x50 + U32(mesh + 0x4C);
    return mesh + 4 - obj;
}

/* Pinedra (local, ct_models2.py): a model's layout, kept by its address: what the kernel's walk finds of its
   structure (the meshes, each one's strips: where their vertices begin and how many they are) and the words the game
   thread needs of it (the spheres, the header words that say the list and the vertex kind). A model drawn by its
   layout is not read by the game thread but for its first 32 bytes */
struct pnd_lstrip { uint32_t off; uint16_t nv; uint8_t cull, tri; };  /* off: its first vertex from the mesh's start;
                                                                         tri: triangles, not a strip */
struct pnd_lmesh {
    uint32_t off, size;                         /* the mesh from the model's start; its strips' bytes (+0x4C) */
    uint32_t pcw, isp, tsp, tcw;
    float c[4];                                 /* its sphere */
    uint32_t first, n, nv;                      /* its strips in the layout's, their vertices together */
    int8_t shading;
    uint8_t whole, pad[2];                      /* whole: each strip and triangle list with all its vertices inside the
                                                   mesh */
};
struct pnd_layout {
    struct pnd_layout *next;                    /* (the retired ones) */
    uint32_t obj, bytes, nmesh, nstrip, checked;
    uint32_t sig[8];                            /* the model's first 32 bytes */
    float c[4];                                 /* its sphere */
    struct pnd_lmesh *mesh;
    struct pnd_lstrip *strip;
};
#define LAY_N 4096u
static struct pnd_layout *lay_tab[LAY_N], *lay_retired;

static struct pnd_layout *layout_build(uint32_t obj)
{
    static struct pnd_lmesh sm[4096];
    static struct pnd_lstrip ss[65536];
    uint32_t nm = 0, ns = 0;
    uint32_t mesh = obj + 0x18;
    for (int guard = 0; guard < 4096 && U32(mesh) != 0; guard++) {
        struct pnd_lmesh *lm = &sm[nm++];
        uint32_t size = U32(mesh + 0x4C);
        memset(lm, 0, sizeof *lm);
        lm->off = mesh - obj;
        lm->size = size;
        lm->pcw = U32(mesh), lm->isp = U32(mesh + 4), lm->tsp = U32(mesh + 8), lm->tcw = U32(mesh + 0xC);
        for (int k = 0; k < 4; k++)
            lm->c[k] = F32(mesh + 0x10 + 4u * (uint32_t)k);
        lm->shading = (int8_t)U8(mesh + 0x24);
        lm->first = ns;
        lm->whole = 1;
        uint32_t p = mesh + 0x50, end = p + size;
        while (p + 8 <= end) {                  /* model_run's walk */
            uint32_t flags = U32(p);
            int32_t count = (int32_t)U32(p + 4);
            p += 8;
            if ((int32_t)flags <= 0)
                break;
            int strip = (flags & 0x10) != 0;
            int nv = strip ? count : count * 3;
            if (nv <= 0 || nv > 8192)
                break;
            uint32_t pe = p;
            int k = 0;
            while (k < nv && pe < end) {
                pe += (U32(pe) & 1) ? 32 : 8;
                k++;
            }
            if (k != nv || ns == 65536) {       /* not a mesh to hand on whole: the old way, from the model */
                lm->whole = 0;
                break;
            }
            ss[ns].off = p - mesh, ss[ns].nv = (uint16_t)nv, ss[ns].cull = (uint8_t)((flags & 3) | ((flags & 0x40) >> 4)), ss[ns].tri = !strip;     /* Pinedra (local, ct_gouraud.py): bit 2 the strip's Gouraud flag */
            ns++;
            lm->n++;
            lm->nv += (uint32_t)nv;
            p = pe;
        }
        if (!lm->whole) {
            ns = lm->first;
            lm->n = lm->nv = 0;
        }
        mesh = mesh + 0x50 + size;
    }
    struct pnd_layout *l = malloc(sizeof *l + nm * sizeof *sm + ns * sizeof *ss);
    if (!l)
        return 0;
    memset(l, 0, sizeof *l);
    l->obj = obj;
    l->bytes = mesh + 4 - obj;                  /* (pnd_model_bytes) */
    l->nmesh = nm, l->nstrip = ns;
    memcpy(l->sig, (const void *)(uintptr_t)obj, 32);
    for (int k = 0; k < 4; k++)
        l->c[k] = F32(obj + 8 + 4u * (uint32_t)k);
    l->mesh = (struct pnd_lmesh *)(l + 1);
    l->strip = (struct pnd_lstrip *)(l->mesh + nm);
    memcpy(l->mesh, sm, nm * sizeof *sm);
    memcpy(l->strip, ss, ns * sizeof *ss);
    return l;
}

/* two layouts of one model: the same structure */
static int layout_same(const struct pnd_layout *a, const struct pnd_layout *b)
{
    if (a->bytes != b->bytes || a->nmesh != b->nmesh || a->nstrip != b->nstrip ||
        memcmp(a->strip, b->strip, a->nstrip * sizeof *a->strip) != 0)
        return 0;
    for (uint32_t i = 0; i < a->nmesh; i++) {
        const struct pnd_lmesh *x = &a->mesh[i], *y = &b->mesh[i];
        if (x->off != y->off || x->size != y->size || x->first != y->first || x->n != y->n || x->nv != y->nv ||
            x->whole != y->whole || (x->shading == -3) != (y->shading == -3) || ((x->pcw ^ y->pcw) & 0x07000008u))
            return 0;
    }
    return 1;
}

uint32_t pnd_model_bytes(uint32_t obj);

/* the model's layout and its size: kept, or built now. 0 for a model of up to `small` bytes (those are copied at the
   draw and walked as they are then: only the size, counted now) and where there is no room to keep one */
static const struct pnd_layout *layout_get(uint32_t obj, uint32_t small, uint32_t *bytes)
{
    extern unsigned long port_frames;
    const uint32_t h = ((obj >> 2) * 2654435761u) >> 20;
    uint32_t slot = LAY_N;
    struct pnd_layout *l = 0;
    for (uint32_t k = 0; k < 16; k++) {
        uint32_t i = (h + k) & (LAY_N - 1);
        if (!lay_tab[i]) {
            slot = i;
            break;
        }
        if (lay_tab[i]->obj == obj) {
            l = lay_tab[i];
            slot = i;
            break;
        }
    }
    int why = 8;
    if (l) {
        if (l->bytes <= small) {
            *bytes = pnd_model_bytes(obj);
            if (*bytes <= small)
                return 0;
            why = 9;                            /* grown */
        } else if (memcmp((const void *)(uintptr_t)obj, l->sig, 32) != 0)
            why = 9;
        else if (((uint32_t)port_frames + h) % 256u == 0 && l->checked != (uint32_t)port_frames)
            why = 10;
        else {
            *bytes = l->bytes;
            return l;
        }
    }
    struct pnd_layout *n = slot < LAY_N ? layout_build(obj) : 0;
    if (!n) {
        *bytes = pnd_model_bytes(obj);
        return 0;
    }
    n->checked = (uint32_t)port_frames;
    pnd_models_count(why);
    if (l) {
        if (why == 10 && !layout_same(l, n))
            pnd_models_count(11);
        l->next = lay_retired;                  /* (a queued mesh may still name it) */
        lay_retired = l;
    }
    lay_tab[slot] = n;
    *bytes = n->bytes;
    return n->bytes <= small ? 0 : n;
}

/* the worker idle (pnd_models.c pnd_models_wait): no queued mesh names a retired layout */
void pnd_layouts_idle(void)
{
    while (lay_retired) {
        struct pnd_layout *n = lay_retired->next;
        free(lay_retired);
        lay_retired = n;
    }
}

struct pnd_meshjob {
    const struct pnd_mparam *q;
    const struct pnd_lmesh *lm;
    const struct pnd_lstrip *ls;
    uint32_t mesh, bytes;
    uint8_t *at, *expect;
};

/* a mesh's strips as the kernel sends them (each one's header, then its vertices) into `out`: the structure the
   layout's, the mesh's values (its header's words, its vertices) as they are now */
static void mesh_fill(const struct pnd_meshjob *j, uint8_t *out)
{
    const struct pnd_mparam *q = j->q;
    const struct pnd_lmesh *lm = j->lm;
    const uint32_t mesh = j->mesh;
    const float alpha = q->alpha;
    const int mirror = (int32_t)q->pcw_or < 0;
    const int vcol = lm->shading == -3;
    uint32_t pcw = U32(mesh), isp = U32(mesh + 4), tsp = U32(mesh + 8) | q->tsp_or, tcw = U32(mesh + 0xC);
    if (vcol)
        pcw = (pcw & ~8u) | (lm->pcw & 8u);     /* (a vertex's size: the layout's) */
    pcw |= q->pcw_or;
    if (alpha < 1.0f) {                         /* see-through: the translucent list, blended by alpha */
        pcw = (pcw & ~0x07000000u) | 0x02000000u;
        tsp = (tsp & 0x03FFFFFFu) | (4u << 29) | (5u << 26) | (1u << 20);
        tsp |= 3u << 6;
    }
    const float amb = F32(mesh + 0x28) * q->amb_scale;
    int8_t shading = (int8_t)U8(mesh + 0x24);
    if ((shading == -3) != vcol)
        shading = lm->shading;
    if (vcol)
        pcw = (pcw & ~0x35u) | 0x10u;
    else
        pcw = (pcw & ~0x31u) | 0x24u;
    const float face[4] = {F32(mesh + 0x2C) * alpha, F32(mesh + 0x30) * q->fade[0], F32(mesh + 0x34) * q->fade[1], F32(mesh + 0x38) * q->fade[2]};
    const float ofs[4] = {F32(mesh + 0x3C), F32(mesh + 0x40) * q->fade_ofs[0], F32(mesh + 0x44) * q->fade_ofs[1], F32(mesh + 0x48) * q->fade_ofs[2]};
    const uint32_t hdr = vcol ? 32u : 64u, unit = (vcol && (pcw & 8)) ? 64u : 32u;
    const uint32_t end = mesh + 0x50 + lm->size;
    uint32_t g[16];
    g[0] = pcw;
    g[2] = tsp;
    g[3] = tcw;
    g[4] = g[5] = g[6] = g[7] = 0;
    for (int k = 0; k < 4; k++) {
        g[8 + k] = ubits(face[k]);
        g[12 + k] = ubits(ofs[k]);
    }
    for (uint32_t i = 0; i < lm->n; i++) {
        const struct pnd_lstrip *st = &j->ls[i];
        const uint32_t cull = (st->cull & 3u) ^ (mirror && (st->cull & 2u) ? 1u : 0u);
        g[0] = (pcw & ~2u) | ((st->cull & 4u) >> 1);    /* Pinedra (local, ct_gouraud.py): the strip's Gouraud flag */
        g[1] = (isp & ~(3u << 27)) | (cull << 27);
        memcpy(out, g, hdr);
        out += hdr;
        struct strip_in in = { mesh + st->off, end, st->nv, amb, shading, vcol };
        uint32_t pe;
        if (strip_vertices(q, &in, model_sv, &pe))
            pnd_models_count(1);
        strip_only = 1;
        emit_strip(0, pcw, model_sv, st->nv);
        strip_only = 0;
        if (st->tri)                            /* triangles in front of the near plane: three vertices each, the third
                                                   an end (emit_tri's, with nothing to clip) */
            for (uint32_t k = 2; k < st->nv; k += 3)
                strip_words[k * (unit / 4)] |= 0x10000000u;
        memcpy(out, strip_words, (uint32_t)st->nv * unit);
        out += (uint32_t)st->nv * unit;
    }
}

/* a mesh of strips in front of the near plane to the worker, by its layout: 1 when its place is taken (0: the old
   way) */
static int mesh_put(const struct pnd_mparam *q, const struct pnd_layout *lay, const struct pnd_lmesh *lm)
{
    uint32_t w[16] = {0};
    uint32_t pcw = lm->pcw | q->pcw_or;
    int list = (int)((pcw >> 24) & 7);
    const int vcol = lm->shading == -3;
    if (q->alpha < 1.0f) {
        list = 2;
        pcw = (pcw & ~0x07000000u) | 0x02000000u;
    }
    if (vcol)
        pcw = (pcw & ~0x35u) | 0x10u;
    else
        pcw = (pcw & ~0x31u) | 0x24u;
    const uint32_t hdr = vcol ? 32u : 64u, unit = (vcol && (pcw & 8)) ? 64u : 32u;
    struct pnd_meshjob j;
    j.bytes = lm->n * hdr + lm->nv * unit;
    if (!j.bytes)
        return 1;
    w[0] = pcw, w[1] = lm->isp, w[2] = lm->tsp | q->tsp_or, w[3] = lm->tcw;
    uint32_t fit, ta_lo;
    if (!ta_reserve(list, j.bytes, j.bytes, w, &j.at, &fit, &ta_lo))
        return 0;
    if (!j.at)                                  /* nowhere to go: counted where it was to be, nothing to fill */
        return 1;
    j.q = q;
    j.lm = lm;
    j.ls = lay->strip + lm->first;
    j.mesh = q->obj + lm->off;
    j.expect = 0;
    if (pnd_models_checking()) {                /* its bytes here too */
        j.expect = malloc(j.bytes);
        if (j.expect)
            mesh_fill(&j, j.expect);
    }
    pnd_models_job(1, &j, sizeof j, ta_lo, ta_lo == ~0u ? ~0u : ta_lo + j.bytes);
    return 1;
}

/* the worker: a queued mesh into its place */
void pnd_mesh_run(const void *job)
{
    struct pnd_meshjob j;
    memcpy(&j, job, sizeof j);
    if (j.expect) {
        uint8_t *mine = malloc(j.bytes);
        if (mine) {
            mesh_fill(&j, mine);
            pnd_models_count(memcmp(j.expect, mine, j.bytes) != 0 ? 2 : 3);
            memcpy(j.at, mine, j.bytes);
            free(mine);
            free(j.expect);
            return;
        }
        free(j.expect);
    }
    mesh_fill(&j, j.at);
}

static void mesh_run(const struct pnd_mparam *q, uint32_t mesh, int defer, const float *len);
static void model_run(const struct pnd_mparam *q, int defer, const struct pnd_layout *lay);

static void draw_model(uint32_t obj, uint32_t ctx, float alpha)
{
    uint32_t fmt = U32(obj);
    if (model_dump) {
        fprintf(model_dump, "model %08X fmt %u alpha %g\n  M", obj, fmt, alpha);
        for (int i = 0; i < 16; i++)
            fprintf(model_dump, " %g", port_xmtrx[i]);
        void *bt[10];
        int n = backtrace(bt, 10);
        fprintf(model_dump, "\n  callers");
        for (int i = 1; i < n; i++)
            fprintf(model_dump, " %p", bt[i]);
        fprintf(model_dump, "\n");
    }
    if (fmt > 1)
        return;
    if (list_debug < 0)
        list_debug = getenv("PORT_DEBUG_LISTS") != 0;
    cur_use = 0;
    if (list_debug > 0) {
        for (int i = 0; i < nuses; i++)
            if (uses[i].obj == obj) {
                cur_use = &uses[i];
                break;
            }
        if (!cur_use && nuses < 512) {
            cur_use = &uses[nuses++];
            memset(cur_use, 0, sizeof *cur_use);
            cur_use->obj = obj;
            cur_use->nbt = backtrace(cur_use->bt, 6);
        }
        if (cur_use) {
            cur_use->calls++;
            cur_use->alpha = alpha;
        }
    }
    /* the lighting context; the light's scale is used once and set back to 1 */
    float scale = F32(0x8C2B7BE8u);
    float inv = scale != 0.0f ? 1.0f / (scale < 0 ? -scale : scale) : 1.0f;
    F32(0x8C2B7BE8u) = 1.0f;
    float near = fbits(U32(ctx + 12) & ~1u);
    if (!(near > 1e-4f))                        /* no near W in the context: the library's near plane, as nlPerspective
                                                   and nlFrustum set it. Clipped at 1e-4 instead, a strip crossing the
                                                   camera came out with points 10^10 pixels away: triangles over the screen */
#ifdef GAME_NL_NEAR
        near = F32(GAME_NL_NEAR);
#endif
    if (!(near > 1e-4f))
        near = 1e-4f;
    /* Pinedra (local, ct_models.py): what the kernel reads of the game's state, taken here; the kernel (model_run)
       on these, with the strips' sums on the second core when the model is kept for it (pnd_models.c) */
    struct pnd_mparam q;
    q.obj = obj;
    q.alpha = alpha;
    q.near = near;
    q.lx = F32(ctx + 16) * inv, q.ly = F32(ctx + 20) * inv, q.lz = F32(ctx + 24) * inv;
    q.ex = F32(ctx + 0), q.ey = F32(ctx + 4), q.ez = F32(ctx + 8); /* the eye vector, for the specular */
    q.amb_scale = F32(ctx + 28);
    q.fade[0] = F32(0x8C14A948u), q.fade[1] = F32(0x8C14A94Cu), q.fade[2] = F32(0x8C14A950u);
    q.fade_ofs[0] = F32(0x8C14A958u), q.fade_ofs[1] = F32(0x8C14A95Cu), q.fade_ofs[2] = F32(0x8C14A960u);
    q.pcw_or = U32(0x8C2B7948u), q.tsp_or = U32(0x8C2B794Cu);
    memcpy(q.m, port_xmtrx, sizeof q.m);
    const struct pnd_mparam *kept = 0;
    const struct pnd_layout *lay = 0;
    if (!model_dump && list_debug <= 0 && pnd_models_active()) {
        /* Pinedra (local, ct_models2.py): a small model copied and walked as it is now, a larger one by its layout */
        const uint32_t small = pnd_models_copy_max();
        uint32_t bytes;
        if (pnd_models_layouts())
            lay = layout_get(obj, small, &bytes);
        else
            bytes = pnd_model_bytes(obj);
        kept = pnd_models_keep(&q, sizeof q, bytes, bytes <= small);
        if (!kept)
            lay = 0;
        else if (lay)
            pnd_models_count(12);
    } else
        pnd_models_direct();
    model_run(kept ? kept : &q, kept != 0, lay);
}

/* a mesh the way ct_models.py left it: its values read here, each strip's header sent here, its vertices to the
   worker (defer, the mesh in front of the near plane) or summed here */
static void mesh_run(const struct pnd_mparam *q, uint32_t mesh, int defer, const float *len)
{
    const float alpha = q->alpha, near = q->near;
    const float amb_scale = q->amb_scale;
    const float *fade = q->fade, *fade_ofs = q->fade_ofs;
    const uint32_t pcw_or = q->pcw_or, tsp_or = q->tsp_or;
    const int mirror = (int32_t)pcw_or < 0;
    const float *m = q->m;
    struct mvert *sv = model_sv;
    uint32_t pcw = U32(mesh) | pcw_or, isp = U32(mesh + 4), tsp = U32(mesh + 8) | tsp_or, tcw = U32(mesh + 0xC);
    uint32_t size = U32(mesh + 0x4C);
    int front = defer && sphere_front(m, len, F32(mesh + 0x10), F32(mesh + 0x14), F32(mesh + 0x18), F32(mesh + 0x1C), near);
    int list = (int)((pcw >> 24) & 7);
    if (alpha < 1.0f) {                     /* see-through: the translucent list, blended by alpha */
        list = 2;
        pcw = (pcw & ~0x07000000u) | 0x02000000u;
        tsp = (tsp & 0x03FFFFFFu) | (4u << 29) | (5u << 26) | (1u << 20);
        tsp |= 3u << 6;                     /* modulate alpha */
    }
    float amb = F32(mesh + 0x28) * amb_scale;
    int8_t shading = (int8_t)U8(mesh + 0x24);
    int vcol = shading == -3;               /* vertex colours (nlObjPut_vtxcolbridge): float colours per vertex */
    if (vcol)
        pcw = (pcw & ~0x35u) | 0x10u;       /* colour kind 1, no offset, float u v */
    else
        pcw = (pcw & ~0x31u) | 0x24u;       /* intensity colours with offset (the global parameter of kind 2) */
    float face[4] = {F32(mesh + 0x2C) * alpha, F32(mesh + 0x30) * fade[0], F32(mesh + 0x34) * fade[1], F32(mesh + 0x38) * fade[2]};
    float ofs[4] = {F32(mesh + 0x3C), F32(mesh + 0x40) * fade_ofs[0], F32(mesh + 0x44) * fade_ofs[1], F32(mesh + 0x48) * fade_ofs[2]};
    uint32_t p = mesh + 0x50, end = p + size;
    while (p + 8 <= end) {
        uint32_t flags = U32(p);
        int32_t count = (int32_t)U32(p + 4);
        p += 8;
        if ((int32_t)flags <= 0)
            break;
        int strip = (flags & 0x10) != 0;
        int nv = strip ? count : count * 3;
        if (nv <= 0 || nv > 8192)
            break;
        /* the strip's header: the mesh's words, the cull mode from the strip's flags (flipped when mirrored) */
        uint32_t cull = (flags & 3) ^ (mirror && (flags & 2) ? 1u : 0u);
        uint32_t g[16];
        g[0] = (pcw & ~2u) | ((flags & 0x40u) >> 5);    /* Pinedra (local, ct_gouraud.py): the strip's Gouraud flag,
                                                           as displaypolygondata_sidx at 0x0C081930 */
        g[1] = (isp & ~(3u << 27)) | (cull << 27);
        g[2] = tsp;
        g[3] = tcw;
        g[4] = g[5] = g[6] = g[7] = 0;
        for (int k = 0; k < 4; k++) {
            g[8 + k] = ubits(face[k]);
            g[12 + k] = ubits(ofs[k]);
        }
        ta_emit(list, g, vcol ? 32 : 64);
        struct strip_in in = { p, end, nv, amb, shading, vcol };
        if (front && strip) {               /* Pinedra (local, ct_models.py): its sums on the second core */
            uint32_t pe = p;
            int k = 0;
            while (k < nv && pe < end) {    /* the strip's end, without its sums */
                pe += (U32(pe) & 1) ? 32 : 8;
                k++;
            }
            if (k == nv && strip_put(q, &in, pcw, list)) {
                p = pe;
                continue;
            }
        }
        if (defer)
            pnd_models_count(4);
        int need_clip = strip_vertices(q, &in, sv, &p);
        if (!need_clip && strip) {           /* the strip as it is */
            emit_strip(list, pcw, sv, nv);
        } else {
            for (int k = 0; k + 2 < nv; k += strip ? 1 : 3) {
                if (strip && (k & 1))
                    emit_tri(list, pcw, &sv[k + 1], &sv[k], &sv[k + 2], near);
                else
                    emit_tri(list, pcw, &sv[k], &sv[k + 1], &sv[k + 2], near);
            }
        }
    }
}

static void model_run(const struct pnd_mparam *q, int defer, const struct pnd_layout *lay)
{
    const uint32_t obj = q->obj;
    const float near = q->near;
    const float *m = q->m;
    const float len[3] = {sqrtf(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]), sqrtf(m[1] * m[1] + m[5] * m[5] + m[9] * m[9]),
                          sqrtf(m[2] * m[2] + m[6] * m[6] + m[10] * m[10])};
    if (lay) {                                  /* Pinedra (local, ct_models2.py): by its layout, nothing of it read here */
        if (sphere_unseen(m, len, lay->c[0], lay->c[1], lay->c[2], lay->c[3], near))
            return;
        for (uint32_t i = 0; i < lay->nmesh; i++) {
            const struct pnd_lmesh *lm = &lay->mesh[i];
            if (sphere_unseen(m, len, lm->c[0], lm->c[1], lm->c[2], lm->c[3], near))
                continue;
            if (!lm->whole)
                pnd_models_count(14);
            else if (!sphere_front(m, len, lm->c[0], lm->c[1], lm->c[2], lm->c[3], near))
                pnd_models_count(15);
            else if (mesh_put(q, lay, lm))
                continue;
            else
                pnd_models_count(13);
            mesh_run(q, obj + lm->off, defer, len);
        }
        return;
    }
    if (sphere_unseen(m, len, F32(obj + 8), F32(obj + 0xC), F32(obj + 0x10), F32(obj + 0x14), near))
        return;

    uint32_t mesh = obj + 0x18;
    for (int guard = 0; guard < 4096 && U32(mesh) != 0; guard++) {
        uint32_t size = U32(mesh + 0x4C);
        if (!sphere_unseen(m, len, F32(mesh + 0x10), F32(mesh + 0x14), F32(mesh + 0x18), F32(mesh + 0x1C), near))
            mesh_run(q, mesh, defer, len);
        mesh = mesh + 0x50 + size;
    }
}

void nl_objput_sub(uint32_t obj) __asm__("nlobjput_sub");
void nl_objput_sub(uint32_t obj)
{
    draw_model(obj, 0x8C2B3150u, 1.0f);
    nlPopMatrix(1);
}

void nl_objput_sub_trnsl(uint32_t obj, float alpha) __asm__("nlobjput_sub_trnsl");
void nl_objput_sub_trnsl(uint32_t obj, float alpha)
{
    draw_model(obj, 0x8C2B3150u, alpha);
    nlPopMatrix(1);
}

/* displaypolygondata_sidx_trnsl(model, context, alpha): the kernel itself (the model's meshes, not its header) */
void nl_display_polygon_trnsl(uint32_t obj, uint32_t ctx, float alpha) __asm__("displaypolygondata_sidx_trnsl");
void nl_display_polygon_trnsl(uint32_t obj, uint32_t ctx, float alpha) { draw_model(obj, ctx ? ctx : 0x8C2B3150u, alpha); }

/* nlObjPutMVAsm(model, context, ...): the model as a modifier volume. Pinedra (local, ct_shadow.py): no function here,
   so that the build has the library's own code run by the interpreter (sh4.c): a VR2 core draws the volumes */

/* --- the picture's shape ---------------------------------------------------------------------------------------------

   nlPerspective(field of view, aspect, near, far): the game gives the console's 4:3 (1.333). For a wider picture (PORT_WIDESCREEN)
   the aspect is scaled by PORT_WIDE, so the game itself draws and culls the wider view into its 640 pixels, and the renderer
   (draw.c) spreads them over the wider screen. The build links the game's calls here (--wrap: native_build.py); the game's
   own function is __real_nlPerspective */
int32_t __real_nlPerspective(int32_t fov, float aspect, float near_z, float far_z);
int32_t __wrap_nlPerspective(int32_t fov, float aspect, float near_z, float far_z);
int32_t __wrap_nlPerspective(int32_t fov, float aspect, float near_z, float far_z)
{
    return __real_nlPerspective(fov, aspect * PORT_WIDE, near_z, far_z);
}

/* nlPerspectiveX(field of view, aspect, near, far), the race camera's: its field of view is the horizontal one and its aspect
   sets the vertical scale. Wider: the horizontal angle with tan(fov / 2) times PORT_WIDE, and the aspect times PORT_WIDE, so
   the vertical stays the console's. Angles: 65536 to a turn */
int32_t __real_nlPerspectiveX(int32_t fov, float aspect, float near_z, float far_z);
int32_t __wrap_nlPerspectiveX(int32_t fov, float aspect, float near_z, float far_z);
int32_t __wrap_nlPerspectiveX(int32_t fov, float aspect, float near_z, float far_z)
{
    if (PORT_WIDE != 1.0f) {
        double half = (double)(fov & 0xFFFF) * 3.14159265358979 / 65536.0;
        fov = (int32_t)(atan(tan(half) * PORT_WIDE) * 65536.0 / 3.14159265358979 + 0.5) & 0xFFFF;
        aspect *= PORT_WIDE;
    }
    return __real_nlPerspectiveX(fov, aspect, near_z, far_z);
}

/* --- the matrix stack and the "8" matrix functions ------------------------------------------------------------------

   The library moves XMTRX to and from memory with pair moves (fschg, fmov DRn/XDn), which keep the singles' order:
   XF(2n) at the lower address (the console's behaviour, and the simulator's the decomp is proven in). The decomp's C
   of nlPushMatrix, nlPopMatrix and nlGetMatrix8 writes each pair the other way round; their round trips hide it, but
   every other reader of the stack or of the matrices nlGetMatrix8 stores (nlMultiPushedMatrix, nlLoadMatrix(0),
   gNlObjectMatrix through nlMultiMatrix8) saw the pairs swapped: the player-select screen's model lay on its side.
   These are the functions from their assembly, in the singles' order. The stack's descriptor (0x8C2B31DC): the depth
   (16 bits), the limit (16 bits), its base, its top. */
#define NL_STACK 0x8C2B31DCu

void nl_push_matrix(uint32_t m) __asm__("nlPushMatrix");
void nl_push_matrix(uint32_t m)
{
    uint32_t top = U32(NL_STACK + 8);
    memcpy((void *)(uintptr_t)top, port_xmtrx, 64);
    U32(NL_STACK + 8) = top + 64;
    *(volatile uint16_t *)(uintptr_t)NL_STACK = (uint16_t)(*(volatile int16_t *)(uintptr_t)NL_STACK + 1);
    if (m)
        memcpy(port_xmtrx, (const void *)(uintptr_t)m, 64);
}

int32_t nl_pop_matrix(int32_t n) __asm__("nlPopMatrix");
int32_t nl_pop_matrix(int32_t n)
{
    if (n <= 0)
        n = 1;
    int32_t depth = *(volatile int16_t *)(uintptr_t)NL_STACK, limit = *(volatile int16_t *)(uintptr_t)(NL_STACK + 2);
    int32_t ok = depth >= n;
    int32_t nd = ok ? depth - n : 0;
    uint32_t p = U32(NL_STACK + 4) + (uint32_t)nd * 64;
    *(volatile uint16_t *)(uintptr_t)NL_STACK = (uint16_t)nd;
    if (!(nd >= limit))
        U32(NL_STACK + 8) = p;
    memcpy(port_xmtrx, (const void *)(uintptr_t)p, 64);
    return ok;
}

uint32_t nl_get_matrix8(uint32_t dst) __asm__("nlGetMatrix8");
uint32_t nl_get_matrix8(uint32_t dst)
{
    if (!dst)
        dst = U32(NL_STACK + 8);
    memcpy((void *)(uintptr_t)dst, port_xmtrx, 64);
    return dst;
}

void nl_load_matrix8(uint32_t src) __asm__("nlLoadMatrix8");
void nl_load_matrix8(uint32_t src)
{
    if (!src)
        src = U32(NL_STACK + 8);
    memcpy(port_xmtrx, (const void *)(uintptr_t)src, 64);
}

/* nlMultiMatrixRevOrder8(m): XMTRX = M . XMTRX (each column of the old XMTRX through M) */
void nl_multi_matrix_rev8(uint32_t m) __asm__("nlMultiMatrixRevOrder8");
void nl_multi_matrix_rev8(uint32_t m)
{
    float mm[16], r[16];
    memcpy(mm, (const void *)(uintptr_t)m, 64);
    extern void pnd_sa_ftrv4(const float m[16], const float v[16], float out[16]);   /* Pinedra (local, ct_speed9.py) */
    if (PND_FAST)                               /* Pinedra (local, ct_speed12.py) */
        pnd_mul4_fast(mm, port_xmtrx, r);
    else
        pnd_sa_ftrv4(mm, port_xmtrx, r);
    memcpy(port_xmtrx, r, sizeof r);
}

/* nlPow(x, y): the library's power function. Its result travels in fr0, which the decomp's C (typed void) leaves to
   the registers: on the host the callers read garbage (the run animation's speed in playerMoveToTarget, among eight
   files). From its assembly: x == 0 gives 0 when y > 0, else 1; an integral y, x multiplied out (1/x for y < 0); a
   negative x, 0; otherwise nlExp(y * nlLog(x)) */
extern float nlLog(float) __asm__("nlLog");
extern float nlExp(float) __asm__("nlExp");

float nl_pow(float x, float y) __asm__("nlPow");
float nl_pow(float x, float y)
{
    if (x == 0.0f)
        return y > 0.0f ? 0.0f : 1.0f;
    /* ftrc: out of range (and NaN) saturates, as on the SH-4 */
    int32_t n = y != y ? INT32_MIN : y >= 2147483648.0f ? INT32_MAX : y < -2147483648.0f ? INT32_MIN : (int32_t)y;
    if (y == (float)n) {
        float b = x, r = 1.0f;
        if (n < 0) {
            n = (int32_t)(0u - (uint32_t)n);            /* neg: INT32_MIN stays INT32_MIN */
            b = 1.0f / x;
        }
        for (;;) {
            if (n & 1)
                r *= b;
            /* cmp/gt, addc, shar: halve toward zero, so a negative n ends at 0 too */
            int64_t v = (int64_t)n + (n < 0 ? 1 : 0);
            n = (int32_t)(v >= 0 ? v / 2 : -((-v + 1) / 2));   /* shar: v >> 1, rounding down */
            if (!n)
                break;
            b *= b;
        }
        return r;
    }
    if (0.0f > x)
        return 0.0f;
    return nlExp(y * nlLog(x));
}
