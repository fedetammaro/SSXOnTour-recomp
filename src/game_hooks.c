/**
 * Game-state hooks the shared code (renderer, logs, thread dumps) asks for.
 *
 * SSX3-recomp answers these from SSX 3's own memory (game_state.c, the
 * overrides). For SSX On Tour, "in game" and "menu up" come from the game's
 * state (below); every other hook gives the neutral answer: no rider
 * positions, nothing to dump. The ssx3_ names stay as the shared code uses them.
 */
#include <stdint.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>

/* The target's shape (width / height; 4/3 = no widescreen). Starts as
 * RECOMP_ASPECT; the Vulkan backend changes it at a flip when the window is
 * resized (ssx3_SetAspect). */
static volatile float s_aspect = -1.0f;

float ssx3_Aspect(void)
{
    if (s_aspect < 0.0f) {
        const char *e = getenv("RECOMP_ASPECT");
        double a = e ? atof(e) : 0;
        s_aspect = a > 4.0 / 3.0 + 0.01 ? (float)a : 4.0f / 3.0f;
    }
    return s_aspect;
}

void ssx3_SetAspect(float a)
{
    s_aspect = a > 4.0f / 3.0f + 0.01f ? a : 4.0f / 3.0f;
}

/* RECOMP_WIDESCREEN's value as width / height: "auto" = auto_a, "W:H" = that,
 * "1" = 16:9; 0 = no widescreen ("0", 4:3 or narrower, 8:1 or wider). */
double ssx3_ParseAspect(const char *ws, double auto_a)
{
    double a = 0;
    if (ws && !strcmp(ws, "auto")) {
        a = auto_a;
    } else if (ws && strchr(ws, ':')) {
        double w = atof(ws), h = atof(strchr(ws, ':') + 1);
        a = h > 0 ? w / h : 0;
    } else if (ws && *ws && *ws != '0') {
        a = 16.0 / 9.0;
    }
    return a > 4.0 / 3.0 + 0.01 && a < 8.0 ? a : 0;
}

/* SSX On Tour's game state (docs/BRINGUP.md, found by diffing .data
 * snapshots with tools/snap_data.py):
 *  - 0x0036E71C: 1 while an event runs, from the briefing to the loading
 *    screen after it; set by sub_000C8380, cleared by sub_000D7390 and
 *    sub_000D4E70 (with 0x003859EC and 0x00385A28, always the same value).
 *  - 0x003A4078: depth of the in-race overlay stack (briefing, pause, quit
 *    dialog); pushed by sub_000C9070. 0 while racing and in the front end. */
extern ptrdiff_t g_xbox_mem_offset;

static uint32_t guest32(uint32_t va)
{
    /* 0 until guest memory is mapped. */
    return g_xbox_mem_offset ? *(volatile uint32_t *)((uintptr_t)va + g_xbox_mem_offset) : 0;
}

int ssx3_InGame(void) { return guest32(0x0036E71Cu) != 0; }
int ssx3_InGameNow(void) { return ssx3_InGame(); }
int ssx3_InGameMenuUp(void) { return ssx3_InGame() && guest32(0x003A4078u) != 0; }
int ssx3_WidescreenNow(void) { return ssx3_Aspect() > 4.0f / 3.0f + 0.01f && ssx3_InGame(); }
int ssx3_PlayerPos(float out[3]) { (void)out; return 0; }
int ssx3_RiderPos(int i, float out[3]) { (void)i; (void)out; return 0; }
const char *ssx3_ScreenNow(void) { return "unknown"; }
void ssx3_WhereNow(char *out, size_t n) { if (n) out[0] = 0; }
void ssx3_JobTraceDump(void) {}
void ssx3_StreamDump(void) {}
void ssx3_StrmTraceDump(void) {}
void *ssx3_lookup_trace(uint32_t va) { (void)va; return NULL; }
int ssx3_lensfx_nowait;
/* Counters SSX 3 kept for the session summary and the race-briefing trace. */
volatile int g_ssx3_events_started, g_ssx3_events_finished;
volatile int g_ssx3_at_briefing;
