/* vkr_apply: a setting changed on a running renderer gives the same pixels as a
 * renderer started with it, frees what it replaces, and is undone when it fails.
 * Exit code 77 = no Vulkan device (skipped). */
#define _GNU_SOURCE                     /* RTLD_NEXT */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "vkr.h"

#define W 640
#define H 480
#define ZM 16777215.0f

static int fails;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); fails++; } } while (0)

/* Device memory: these two stand in front of the loader's for vkr.c, count what
 * is allocated, and refuse allocation number fail_at from now (-1: every one). */
static struct { VkDeviceMemory m; VkDeviceSize n; } live[4096];
static VkDeviceSize live_bytes;
static int fail_at;

VKAPI_ATTR VkResult VKAPI_CALL vkAllocateMemory(VkDevice d, const VkMemoryAllocateInfo *ai,
                                                const VkAllocationCallbacks *cb, VkDeviceMemory *m)
{
    PFN_vkAllocateMemory real = (PFN_vkAllocateMemory)dlsym(RTLD_NEXT, "vkAllocateMemory");
    VkResult r;
    int i;
    if (fail_at < 0 || (fail_at > 0 && --fail_at == 0))
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if ((r = real(d, ai, cb, m)) != VK_SUCCESS)
        return r;
    for (i = 0; i < 4096 && live[i].m; i++)
        ;
    if (i == 4096) { fprintf(stderr, "too many allocations\n"); exit(2); }
    live[i].m = *m; live[i].n = ai->allocationSize;
    live_bytes += ai->allocationSize;
    return r;
}

VKAPI_ATTR void VKAPI_CALL vkFreeMemory(VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *cb)
{
    PFN_vkFreeMemory real = (PFN_vkFreeMemory)dlsym(RTLD_NEXT, "vkFreeMemory");
    int i;
    for (i = 0; m && i < 4096; i++)
        if (live[i].m == m) {
            live_bytes -= live[i].n;
            live[i].m = VK_NULL_HANDLE;
            break;
        }
    CHECK(!m || i < 4096);              /* freed twice */
    real(d, m, cb);
}

static VkrVertex vtx(float x, float y, float z, float w, float r, float g, float b, float u, float v)
{
    VkrVertex p;
    memset(&p, 0, sizeof p);
    p.pos[0] = x; p.pos[1] = y; p.pos[2] = z; p.pos[3] = w;
    p.d0[0] = r; p.d0[1] = g; p.d0[2] = b; p.d0[3] = 1.0f;
    p.tex[0][0] = u; p.tex[0][1] = v; p.tex[0][3] = 1.0f;
    return p;
}

typedef struct { uint32_t w, h; uint8_t *full, guest[W * H * 4]; } Shot;

/* A textured floor seen at a grazing angle (anisotropy), the self-test's two
 * triangles (edges for MSAA, depth steps for Ink) and a line (its width follows
 * the scale and is fixed in the pipeline). */
static int frame(VkrContext *c, Shot *s)
{
    static uint32_t tex[256 * 256];
    static const uint32_t tri[6] = {0, 1, 2, 3, 4, 5}, quad[6] = {0, 1, 2, 0, 2, 3}, line[2] = {0, 1};
    const float sky[4] = {0.1f, 0.1f, 0.2f, 1.0f};
    VkrVertex fl[4] = {
        vtx(0, 480, 0.1f * ZM, 1.5f, 1, 1, 1, 0, 0), vtx(640, 480, 0.1f * ZM, 1.5f, 1, 1, 1, 8, 0),
        vtx(640, 200, 0.95f * ZM, 60, 1, 1, 1, 8, 60), vtx(0, 200, 0.95f * ZM, 60, 1, 1, 1, 0, 60),
    };
    VkrVertex v[6] = {
        vtx(100, 80, 0.2f * ZM, 2, 1, 0, 0, 0, 0), vtx(500, 120, 0.2f * ZM, 2, 0, 1, 0, 0, 0),
        vtx(300, 420, 0.2f * ZM, 2, 0, 0, 1, 0, 0),
        vtx(200, 60, 0.8f * ZM, 2, 1, 1, 0, 0, 0), vtx(560, 300, 0.8f * ZM, 2, 1, 1, 0, 0, 0),
        vtx(120, 440, 0.8f * ZM, 2, 1, 1, 0, 0, 0),
    };
    VkrVertex ln[2] = {vtx(20, 30, 0, 1, 1, 1, 1, 0, 0), vtx(620, 90, 0, 1, 1, 1, 1, 0, 0)};
    VkrDrawState st;
    VkrScene cam;
    const uint8_t *px, *full;
    uint32_t i;
    int slot, ok = 1;

    memset(&st, 0, sizeof st);
    st.depth_test = st.depth_write = 1; st.depth_func = 0x203; st.write_mask = 0xF;
    vkr_set_scissor(c, 0, 0, W, H);
    vkr_clear(c, sky, 1, 1.0f);
    ok &= vkr_draw(c, v, 6, tri, 6, &st);
    for (i = 0; i < 256 * 256; i++)
        tex[i] = ((i >> 4) ^ (i >> 12)) & 1 ? 0xFFFFFFFFu : 0xFF204060u;
    if (!(st.tex[0] = vkr_tex_find(c, 0x7E57)))
        st.tex[0] = vkr_tex_create_ex(c, 0x7E57, 256, 256, tex, 1);
    st.u.stage_program = 1; st.u.tex_scale[0][0] = st.u.tex_scale[0][1] = 1.0f;
    st.addr_u[0] = st.addr_v[0] = 1; st.linear[0] = 1;
    ok &= st.tex[0] && vkr_draw(c, fl, 4, quad, 6, &st);
    st.tex[0] = NULL; st.u.stage_program = 0; st.topology = VKR_TOPO_LINES;
    ok &= vkr_draw(c, ln, 2, line, 2, &st);
    /* a camera, or the Ink pass does not run: depth units / 1000 in front of the eye */
    memset(&cam, 0, sizeof cam);
    for (i = 0; i < 4; i++)
        cam.inv_m[i * 5] = cam.prev_m[i * 5] = 1.0f;
    cam.inv_m[10] = 1e-3f;
    vkr_scene_set(c, &cam);
    if ((slot = vkr_flip_submit(c)) < 0)
        return 0;
    px = vkr_frame_pixels(c, slot);
    s->w = s->h = 0;
    full = px ? vkr_frame_pixels_full(c, slot, &s->w, &s->h) : NULL;
    if (px)
        memcpy(s->guest, px, sizeof s->guest);
    if (full && (s->full = realloc(s->full, (size_t)s->w * s->h * 4)))
        memcpy(s->full, full, (size_t)s->w * s->h * 4);
    vkr_frame_release(c, slot);
    return ok && px;
}

static int same(const Shot *a, const Shot *b)
{
    return !memcmp(a->guest, b->guest, sizeof a->guest) && a->w == b->w && a->h == b->h
        && (!a->w || !memcmp(a->full, b->full, (size_t)a->w * a->h * 4));
}

static void setenv_f(const char *name, float v)
{
    char s[32];
    snprintf(s, sizeof s, "%g", v);
    setenv(name, s, 1);
}

/* A renderer started with these settings, the way the launcher does it. */
static VkrContext *start(const VkrSettings *s)
{
    VkrContext *c;
    setenv_f("RECOMP_RES", s->scale);
    setenv_f("RECOMP_MSAA", (float)s->msaa);
    setenv_f("RECOMP_ANISO", s->aniso);
    setenv_f("RECOMP_CRT", (float)s->crt);
    setenv_f("RECOMP_INK", (float)s->ink);
    setenv_f("RECOMP_INK_COLOR", s->ink_p[0] * 100.0f);
    setenv_f("RECOMP_INK_SHARPEN", s->ink_p[1] * 100.0f);
    setenv_f("RECOMP_INK_LINES", s->ink_p[2] * 100.0f);
    if ((c = vkr_create()) && !vkr_set_target(c, W, H, ZM)) {
        fprintf(stderr, "no target at scale %g\n", s->scale);
        exit(2);
    }
    return c;
}

static int settings_eq(const VkrSettings *a, const VkrSettings *b)
{
    return a->scale == b->scale && a->msaa == b->msaa && a->aniso == b->aniso && a->crt == b->crt
        && a->ink == b->ink && !memcmp(a->ink_p, b->ink_p, sizeof a->ink_p);
}

static Shot sa, sb, sc;

/* from -> to on a running renderer = a fresh one at `to`, and it shows */
static void change(const char *what, const VkrSettings *from, const VkrSettings *to)
{
    VkrContext *c = start(from), *f;
    VkrSettings now;
    int before = fails;
    CHECK(c != NULL);
    if (!c) return;
    CHECK(frame(c, &sa));
    CHECK(vkr_apply(c, to) == 1);
    vkr_get_settings(c, &now);
    CHECK(settings_eq(&now, to));
    CHECK(frame(c, &sb));
    CHECK(frame(c, &sb));                /* the other frame slot too */
    vkr_destroy(c);
    f = start(to);
    CHECK(f && frame(f, &sc));
    vkr_destroy(f);
    CHECK(same(&sb, &sc));
    CHECK(!same(&sa, &sb));
    printf("%s: %s\n", what, fails == before ? "ok" : "FAIL");
}

static void test_changes(int msaa)
{
    const VkrSettings base = {1.0f, 1, 1.0f, 0, 0, {1.0f, 1.0f, 1.0f}};
    VkrSettings a = base, b = base;
    b.scale = 2.25f;
    change("scale 1 -> 2.25", &a, &b);
    change("scale 2.25 -> 1", &b, &a);
    setenv("RECOMP_ASPECT", "1.7778", 1);
    change("scale 1 -> 2.25, 16:9", &a, &b);
    unsetenv("RECOMP_ASPECT");
    if (msaa > 1) {
        b = base; b.msaa = msaa;
        change("MSAA on", &a, &b);
        change("MSAA off", &b, &a);
        a.ink = b.ink = 1;              /* the scene pass reads the multisampled depth */
        change("MSAA on with Ink", &a, &b);
        change("MSAA off with Ink", &b, &a);
    }
    a = b = base; b.aniso = 16.0f;
    change("anisotropy on", &a, &b);
    change("anisotropy off", &b, &a);
    a = base; a.scale = 2.25f; b = a; b.crt = 1;    /* CRT is in the full-size image only */
    change("CRT on", &a, &b);
    change("CRT off", &b, &a);
    a = b = base; b.ink = 1;
    change("Ink on", &a, &b);
    change("Ink off", &b, &a);
    a = b; b.ink_p[0] = 0.25f; b.ink_p[1] = 0.0f; b.ink_p[2] = 0.5f;
    change("Ink amounts", &a, &b);
    setenv("RECOMP_MBLUR", "1", 1);     /* Ink off must leave the motion blur's pass on */
    a.ink = 1; b = a; b.ink = 0;
    change("Ink off with motion blur", &a, &b);
    unsetenv("RECOMP_MBLUR");
    a = base; b = base;
    b.scale = 2.0f; b.msaa = msaa; b.aniso = 16.0f; b.crt = b.ink = 1;
    change("everything on", &a, &b);
    change("everything off", &b, &a);
}

static void test_memory(int msaa)
{
    const int before = fails;
    const VkrSettings lo = {1.0f, 1, 1.0f, 0, 0, {1.0f, 1.0f, 1.0f}};
    VkrSettings hi = lo;
    VkrContext *c = start(&lo);
    VkDeviceSize was;
    int i, ok;
    hi.scale = 2.25f; hi.msaa = msaa; hi.crt = hi.ink = 1;
    CHECK(c && frame(c, &sa));
    was = live_bytes;
    for (i = 0, ok = 1; i < 50 && ok; i++) {
        ok = vkr_apply(c, &hi) && frame(c, &sb);
        if (ok && !i)
            CHECK(live_bytes > was);
        ok = ok && vkr_apply(c, &lo) && frame(c, &sb);
    }
    CHECK(ok);
    CHECK(live_bytes == was);
    CHECK(same(&sa, &sb));
    vkr_destroy(c);
    CHECK(live_bytes == 0);
    printf("50 switches: %s\n", fails == before ? "ok" : "FAIL");
}

static void test_refused(int msaa)
{
    const int before = fails;
    const VkrSettings lo = {1.0f, 1, 1.0f, 0, 0, {1.0f, 1.0f, 1.0f}};
    VkrSettings bad, now, hi = lo;
    VkrContext *c = start(&lo);
    VkDeviceSize was;
    int n;
    CHECK(c && frame(c, &sa));
    was = live_bytes;
#define REFUSED(field, v) do { bad = lo; bad.field = (v); CHECK(vkr_apply(c, &bad) == 0); \
        vkr_get_settings(c, &now); CHECK(settings_eq(&now, &lo)); } while (0)
    REFUSED(scale, 1000.0f);
    REFUSED(scale, 0.0f);
    REFUSED(scale, -1.0f);
    REFUSED(scale, __builtin_nanf(""));
    REFUSED(msaa, 3);
    REFUSED(msaa, 0);
    REFUSED(msaa, 1024);
    CHECK(frame(c, &sb) && same(&sa, &sb) && live_bytes == was);

    /* out of memory at each allocation of the change in turn */
    hi.scale = 2.25f; hi.msaa = msaa; hi.crt = hi.ink = 1;
    for (n = 1; n < 64; n++) {
        fail_at = n;
        if (vkr_apply(c, &hi))
            break;
        CHECK(fail_at == 0);
        vkr_get_settings(c, &now);
        CHECK(settings_eq(&now, &lo));
        CHECK(live_bytes == was);
        CHECK(frame(c, &sb) && same(&sa, &sb));
    }
    CHECK(n > 5 && n < 64);             /* it did fail, and went through in the end */
    fail_at = 0;

    /* the way back fails too: no target, nothing crashes, and a new one works */
    CHECK(vkr_apply(c, &lo));
    fail_at = -1;
    CHECK(vkr_apply(c, &hi) == 0);
    CHECK(vkr_width(c) == 0);
    CHECK(!frame(c, &sb));
    fail_at = 0;
    vkr_get_settings(c, &now);
    CHECK(settings_eq(&now, &lo));
    CHECK(vkr_set_target(c, W, H, ZM) && frame(c, &sb) && same(&sa, &sb));

    /* with a shadow map current: the settings are the main target's */
    CHECK(vkr_offscreen_use(c, 0x1000, 128, 128, 4.0f, 0.0f));
    vkr_get_settings(c, &now);
    CHECK(settings_eq(&now, &lo));
    CHECK(vkr_apply(c, &hi) && frame(c, &sb));
    CHECK(vkr_apply(c, &lo) && frame(c, &sb) && same(&sa, &sb));
    vkr_destroy(c);
    CHECK(live_bytes == 0);
    printf("refused changes: %s\n", fails == before ? "ok" : "FAIL");
}

int main(void)
{
    const VkrSettings lo = {1.0f, 1, 1.0f, 0, 0, {1.0f, 1.0f, 1.0f}};
    VkrContext *c;
    int msaa;
    setenv("RECOMP_CRT_PARAMS", "noise=0,flicker=0", 1);    /* those two move with the clock */
    if (!(c = start(&lo)))
        return 77;
    msaa = vkr_msaa_ok(c, 4) ? 4 : 1;
    CHECK(vkr_msaa_ok(c, 1) && !vkr_msaa_ok(c, 3) && !vkr_msaa_ok(c, 0));
    if (vkr_max_aniso(c) < 16.0f)
        printf("note: this GPU has anisotropy up to %g\n", vkr_max_aniso(c));
    vkr_destroy(c);
    setenv("RECOMP_VKR_SPEC_SYNC", "1", 1);     /* one pipeline per draw, not whichever is ready */
    test_changes(msaa);
    unsetenv("RECOMP_VKR_SPEC_SYNC");           /* here the compiling thread runs as in the game */
    test_memory(msaa);
    test_refused(msaa);
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
