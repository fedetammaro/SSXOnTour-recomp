/* src/game_hooks.c: "in game" is SSX On Tour's event-running flag, "menu up"
 * its in-race overlay stack, and widescreen needs a wide target and being in
 * game. Guest memory is faked: g_xbox_mem_offset points at a buffer. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int ssx3_InGame(void);
int ssx3_InGameMenuUp(void);
int ssx3_WidescreenNow(void);
void ssx3_SetAspect(float a);
double ssx3_ParseAspect(const char *ws, double auto_a);

#define LO        0x0036E000u       /* the buffer covers both addresses */
#define EVENT_ON  0x0036E71Cu
#define OVERLAYS  0x003A4078u
static uint8_t s_ram[OVERLAYS + 4 - LO];
ptrdiff_t g_xbox_mem_offset;

static void poke(uint32_t va, uint32_t v) { memcpy(&s_ram[va - LO], &v, 4); }

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    /* Before guest memory exists: nothing. */
    ssx3_SetAspect(16.0f / 9.0f);
    CHECK(!ssx3_InGame());
    CHECK(!ssx3_InGameMenuUp());
    CHECK(!ssx3_WidescreenNow());

    g_xbox_mem_offset = (ptrdiff_t)((uintptr_t)s_ram - LO);

    /* Front end: no event. */
    CHECK(!ssx3_InGame());
    CHECK(!ssx3_WidescreenNow());

    /* Racing. */
    poke(EVENT_ON, 1);
    CHECK(ssx3_InGame());
    CHECK(!ssx3_InGameMenuUp());
    CHECK(ssx3_WidescreenNow());

    /* Briefing, pause or quit dialog over the race: still in game. */
    poke(OVERLAYS, 1);
    CHECK(ssx3_InGame());
    CHECK(ssx3_InGameMenuUp());
    CHECK(ssx3_WidescreenNow());

    /* A stale overlay depth outside an event is not a menu over a race. */
    poke(EVENT_ON, 0);
    CHECK(!ssx3_InGameMenuUp());

    /* 4:3 target: never widescreen. */
    poke(EVENT_ON, 1);
    ssx3_SetAspect(4.0f / 3.0f);
    CHECK(!ssx3_WidescreenNow());

    /* RECOMP_WIDESCREEN's values: width / height, 0 = no widescreen. */
    CHECK(ssx3_ParseAspect("16:9", 0) == 16.0 / 9.0);
    CHECK(ssx3_ParseAspect("32:9", 0) == 32.0 / 9.0);
    CHECK(ssx3_ParseAspect("1", 0) == 16.0 / 9.0);
    CHECK(ssx3_ParseAspect("auto", 1.6) == 1.6);
    CHECK(ssx3_ParseAspect("auto", 0) == 0);
    CHECK(ssx3_ParseAspect("0", 1.6) == 0);
    CHECK(ssx3_ParseAspect("4:3", 1.6) == 0);
    CHECK(ssx3_ParseAspect("16:0", 1.6) == 0);
    CHECK(ssx3_ParseAspect("80:9", 1.6) == 0);      /* wider than 8:1 */
    CHECK(ssx3_ParseAspect("", 1.6) == 0);
    CHECK(ssx3_ParseAspect(NULL, 1.6) == 0);

    if (fails) return 1;
    puts("ingame_hooks_test: ok");
    return 0;
}
