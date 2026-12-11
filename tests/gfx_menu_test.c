/* src/gfx_rows.c: the rows of the graphics pages, with stand-ins for the renderer and the window. */
#include "../src/gfx_menu.h"
#include "../src/live_settings.h"
#include "../src/settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

enum { RES, ASPECT, FULL, HUD, MSAA, ANISO, EFFECTS };
enum { CRT, INK, COLOR, SHARPEN, LINES };
enum { LEFT, RIGHT, A };

/* ---- the renderer and the window ---- */

static VkrSettings now, asked;
static int waiting, refuse, slow, last = 1, requests, max_msaa = 8, window_full, hud = -1;
static float max_aniso = 16.0f;
static char aspect[16];

static void renderer_turn(void)         /* what the flip does */
{
    if (!waiting) return;
    waiting = 0;
    last = refuse ? -1 : 1;
    if (!refuse) now = asked;
}

void live_request(const VkrSettings *s) { asked = *s; waiting = 1; requests++; if (!slow) renderer_turn(); }
int live_result(VkrSettings *s) { *s = now; return waiting ? 0 : last; }
int live_msaa_ok(int samples) { return samples <= max_msaa; }
float live_max_aniso(void) { return max_aniso; }
void live_set_aspect(const char *v) { snprintf(aspect, sizeof aspect, "%s", v); }
void live_set_hud_edges(int on) { hud = on; }
void xbox_FramebufferSetFullscreen(int on) { window_full = on; }
int xbox_FramebufferIsFullscreen(void) { return window_full; }

/* ---- */

static char ini[256];

static const char *text(int page, int row)
{
    static GfxRow r[7];
    int n = gfx_rows(page, r);
    return row < n ? r[row].text : "(none)";
}

static int disabled(int page, int row)
{
    GfxRow r[7];
    return row < gfx_rows(page, r) && r[row].disabled;
}

#define IS(page, row, want) do { if (strcmp(text(page, row), want)) { \
    fprintf(stderr, "FAIL %s:%d row %d/%d is \"%s\", not \"%s\"\n", __FILE__, __LINE__, page, row, \
            text(page, row), want); fails++; } } while (0)

/* A game started by the launcher with this file; the renderer runs its values. */
static void begin(const char *keys, int msaa)
{
    FILE *f;
    gfx_save();                         /* nothing left over from the test before */
    f = fopen(ini, "w");
    if (!f) { perror(ini); exit(2); }
    fprintf(f, "[launcher]\n%s", keys);
    fclose(f);
    settings_load(ini);
    now = (VkrSettings){2.25f, msaa, 16.0f, 0, 0, {1.0f, 1.0f, 1.0f}};
    waiting = refuse = slow = requests = 0;
    last = 1; max_msaa = 8; max_aniso = 16.0f; window_full = 1; hud = -1;
    aspect[0] = 0;
}

static int file_has(const char *line)
{
    static char got[4096];
    size_t n;
    FILE *f = fopen(ini, "r");
    if (!f) return 0;
    n = fread(got, 1, sizeof got - 1, f);
    fclose(f);
    got[n] = 0;
    return strstr(got, line) != NULL;
}

static void test_pages(void)
{
    GfxRow r[7];
    begin("", 4);
    CHECK(gfx_rows(0, r) == 7);
    CHECK(gfx_rows(1, r) == 5);
    CHECK(gfx_rows(2, r) == 0);
    CHECK(gfx_rows(-1, r) == 0);
    IS(0, RES, "AUTO"); IS(0, ASPECT, "AUTO"); IS(0, FULL, "ON"); IS(0, HUD, "ON");
    IS(0, MSAA, "4X"); IS(0, ANISO, "16X"); IS(0, EFFECTS, "");
    IS(1, CRT, "OFF"); IS(1, INK, "OFF"); IS(1, COLOR, "100%");
    CHECK(gfx_step(0, 7, RIGHT) == 0);
    CHECK(gfx_step(0, -1, RIGHT) == 0);
    CHECK(gfx_step(0, RES, 3) == 0);
    CHECK(gfx_step(0, RES, -1) == 0);
    CHECK(gfx_step(1, 5, RIGHT) == 0);
    CHECK(gfx_step(2, 0, RIGHT) == 0);
    CHECK(gfx_step(0, EFFECTS, A) == 0);
    CHECK(requests == 0);
}

static void test_resolution(void)
{
    begin("resolution=5\n", 4);
    IS(0, RES, "2160P");
    CHECK(gfx_step(0, RES, RIGHT) == 0);
    IS(0, RES, "2160P");
    setenv("RECOMP_RES_AUTO", "1440", 1);
    CHECK(gfx_step(0, RES, A) == 1);
    IS(0, RES, "AUTO");
    CHECK(asked.scale == 3.0f);
    CHECK(asked.msaa == 4 && asked.aniso == 16.0f);     /* the rest stays */
    CHECK(gfx_step(0, RES, LEFT) == 0);
    IS(0, RES, "AUTO");
    CHECK(gfx_step(0, RES, RIGHT) == 1);
    IS(0, RES, "480P");
    unsetenv("RECOMP_RES_AUTO");
    CHECK(gfx_step(0, RES, LEFT) == 1);
    CHECK(asked.scale == 1.0f);         /* Auto without the launcher's height: 480 */
}

static void test_limits(void)
{
    begin("msaa=3\n", 4);               /* 8X saved, the GPU does 4X */
    max_msaa = 4;
    IS(0, MSAA, "4X");
    CHECK(gfx_step(0, MSAA, RIGHT) == 0);
    IS(0, MSAA, "4X");
    CHECK(gfx_step(0, MSAA, A) == 1);
    IS(0, MSAA, "OFF");
    CHECK(asked.msaa == 1);
    max_aniso = 8.0f;
    now.aniso = 8.0f;
    IS(0, ANISO, "8X");
    CHECK(gfx_step(0, ANISO, RIGHT) == 0);
    CHECK(gfx_step(0, ANISO, A) == 1);
    IS(0, ANISO, "TRILINEAR");
    max_aniso = 1.0f;
    CHECK(gfx_step(0, ANISO, A) == 0);  /* nothing else to go to */
    IS(0, ANISO, "TRILINEAR");
}

static void test_ink(void)
{
    begin("ink_color=2\n", 4);          /* 50 % saved with Ink off: the launcher passes no strengths */
    IS(1, COLOR, "50%");
    CHECK(disabled(1, COLOR) && disabled(1, SHARPEN) && disabled(1, LINES));
    CHECK(!disabled(1, CRT) && !disabled(1, INK));
    CHECK(gfx_step(1, COLOR, RIGHT) == 0);
    IS(1, COLOR, "50%");
    CHECK(gfx_step(1, INK, RIGHT) == 1);
    CHECK(asked.ink == 1 && asked.ink_p[0] == 0.5f && asked.ink_p[1] == 1.0f && asked.ink_p[2] == 1.0f);
    CHECK(!disabled(1, COLOR) && !disabled(1, SHARPEN) && !disabled(1, LINES));
    CHECK(gfx_step(1, LINES, LEFT) == 1);
    IS(1, LINES, "75%");
    CHECK(asked.ink_p[2] == 0.75f && asked.ink_p[0] == 0.5f);
    CHECK(gfx_step(1, CRT, A) == 1 && now.crt == 1);
    IS(1, CRT, "ON");
    CHECK(gfx_step(1, CRT, A) == 1 && now.crt == 0);
    IS(1, CRT, "OFF");
}

static void test_window(void)
{
    begin("", 4);
    window_full = 0;                    /* F11 in the game */
    IS(0, FULL, "OFF");
    CHECK(gfx_step(0, FULL, LEFT) == 0);
    CHECK(gfx_step(0, FULL, RIGHT) == 1 && window_full == 1);
    IS(0, FULL, "ON");
    CHECK(gfx_step(0, ASPECT, RIGHT) == 1 && !strcmp(aspect, "16:9"));
    IS(0, ASPECT, "16:9");
    CHECK(gfx_step(0, HUD, LEFT) == 1 && hud == 0);
    IS(0, HUD, "OFF");
    CHECK(requests == 0);
}

static void test_refused(void)
{
    begin("resolution=4\nmsaa=2\n", 4);
    refuse = 1;
    gfx_step(0, RES, RIGHT);
    IS(0, RES, "1440P");
    gfx_step(0, MSAA, RIGHT);
    IS(0, MSAA, "4X");
    unlink(ini);
    gfx_save();
    CHECK(access(ini, F_OK) != 0);      /* nothing changed: nothing written */
    refuse = 0;
    CHECK(gfx_step(0, RES, RIGHT) == 1);
    IS(0, RES, "2160P");
}

/* Steps faster than the renderer; leaving the page before it has answered. */
static void test_waiting(void)
{
    begin("resolution=1\nmsaa=2\n", 4);
    slow = 1;
    CHECK(gfx_step(0, RES, RIGHT) == 1 && gfx_step(0, RES, RIGHT) == 1 && gfx_step(0, MSAA, LEFT) == 1);
    IS(0, RES, "1080P"); IS(0, MSAA, "2X");
    CHECK(gfx_waiting());
    CHECK(asked.scale == 2.25f && asked.msaa == 2);     /* both in the last request */
    gfx_save();
    CHECK(file_has("resolution=1\n"));  /* not known to work yet */
    renderer_turn();
    CHECK(!gfx_waiting());
    gfx_save();                         /* the Options page saves again when it opens */
    CHECK(file_has("resolution=3\n") && file_has("msaa=1\n"));

    CHECK(gfx_step(0, RES, RIGHT) == 1);
    refuse = 1;
    renderer_turn();
    IS(0, RES, "1080P");
}

static void test_save(void)
{
    begin("msaa=3\naniso=1\n", 4);
    gfx_step(0, ASPECT, RIGHT);
    gfx_step(0, FULL, LEFT);
    gfx_save();
    CHECK(file_has("aspect=1\n") && file_has("fullscreen=0\n"));
    CHECK(file_has("msaa=3\n") && file_has("aniso=1\n"));   /* not touched by the player */
    CHECK(!file_has("crt=") && !file_has("resolution="));
}

int main(void)
{
    snprintf(ini, sizeof ini, "%s/gfx_menu_test.%d.ini", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    test_pages();
    test_resolution();
    test_limits();
    test_ink();
    test_window();
    test_refused();
    test_waiting();
    test_save();
    unlink(ini);
    if (fails) return 1;
    puts("gfx_menu_test: ok");
    return 0;
}
