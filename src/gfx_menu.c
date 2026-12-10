/**
 * Graphics settings in the game's own menus.
 *
 * The menus are scripts; the game gives them functions by name
 * (sub_0009D060 fills the `Options` object). Three more are added here:
 *
 *   Options.GfxState(page)           -> object: n, t0..t6 (text), d0..d6 (1 = greyed out)
 *   Options.GfxStep(page, row, how)  how: 0 Left, 1 Right, 2 A
 *   Options.GfxSave()
 *
 * A menu function is cdecl without arguments: it reads the call's arguments
 * with sub_00087A30(index) and returns a script object in eax.
 */
#include "gfx_menu.h"
#include "log.h"
#include "recomp/gen/recomp_types.h"

#include <stdio.h>
#include <string.h>

extern void sub_00251786(void); /* cdecl (address) -> script function */
extern void sub_00251FF6(void); /* thiscall (name, value), pops both: set a member */
extern void sub_00251764(void); /* cdecl (size) -> new script object */
extern void sub_00087A30(void); /* cdecl (index) -> argument of the menu call, as a number */
extern void sub_00087AE0(void); /* cdecl (object, name, text): set a text member */
extern void sub_00087BE0(void); /* cdecl (object, name, number): set a number member */
extern void sub_0024EF70(void); /* -> "undefined" */

/* Our functions' guest addresses: int3 padding after sub_00094EB0, never code. */
#define GFX_STATE_VA VA(0x00094ED4)
#define GFX_STEP_VA  VA(0x00094ED5)
#define GFX_SAVE_VA  VA(0x00094ED6)

/* Task 1: one fixed row, to prove that the menus reach us. */
static const char *const s_choices[] = { "1080P", "1440P", "2160P" };
enum { CHOICES = sizeof s_choices / sizeof s_choices[0] };
static int s_choice;

/* A copy of `s` on the guest stack; the caller restores g_esp. The game copies names and texts. */
static uint32_t push_str(const char *s)
{
    uint32_t n = (uint32_t)strlen(s) + 1;
    g_esp -= (n + 3) & ~3u;
    memcpy((void *)XBOX_PTR(g_esp), s, n);
    return g_esp;
}

/* Calls never return to a guest address: any value will do as return address. */
#define GUEST_CALL(fn) do { PUSH32(g_esp, 0); fn(); } while (0)

static int menu_arg(int index)
{
    PUSH32(g_esp, index);
    GUEST_CALL(sub_00087A30);
    g_esp += 4;
    return (int)g_eax;
}

static void set_text(uint32_t obj, const char *name, const char *text)
{
    uint32_t esp = g_esp, n = push_str(name), t = push_str(text);
    PUSH32(g_esp, t);
    PUSH32(g_esp, n);
    PUSH32(g_esp, obj);
    GUEST_CALL(sub_00087AE0);
    g_esp = esp;
}

static void set_number(uint32_t obj, const char *name, int value)
{
    uint32_t esp = g_esp, n = push_str(name);
    PUSH32(g_esp, value);
    PUSH32(g_esp, n);
    PUSH32(g_esp, obj);
    GUEST_CALL(sub_00087BE0);
    g_esp = esp;
}

static void return_undefined(void)
{
    GUEST_CALL(sub_0024EF70);
    g_esp += 4;
}

static void menu_GfxState(void)
{
    int page = menu_arg(0);
    uint32_t obj;

    log_msg(LOG_DEBUG, "MENU", "GfxState(%d)", page);
    if (page != 0) {
        log_msg(LOG_WARN, "MENU", "GfxState: no page %d", page);
        return_undefined();
        return;
    }
    PUSH32(g_esp, 17); /* the size the game uses for its own options object */
    GUEST_CALL(sub_00251764);
    g_esp += 4;
    obj = g_eax;
    set_number(obj, "n", 1);
    set_text(obj, "t0", s_choices[s_choice]);
    set_number(obj, "d0", 0);
    g_eax = obj;
    g_esp += 4;
}

static void menu_GfxStep(void)
{
    int page = menu_arg(0), row = menu_arg(1), how = menu_arg(2);

    log_msg(LOG_DEBUG, "MENU", "GfxStep(%d, %d, %d)", page, row, how);
    if (page != 0 || row != 0 || how < 0 || how > 2)
        log_msg(LOG_WARN, "MENU", "GfxStep: bad arguments (%d, %d, %d)", page, row, how);
    else if (how == 2)
        s_choice = (s_choice + 1) % CHOICES;
    else if (how == 1 && s_choice < CHOICES - 1)
        s_choice++;
    else if (how == 0 && s_choice > 0)
        s_choice--;
    return_undefined();
}

static void menu_GfxSave(void)
{
    log_msg(LOG_DEBUG, "MENU", "GfxSave()");
    return_undefined();
}

void gfx_menu_register(uint32_t options_obj)
{
    static const struct { uint32_t va; const char *name; } fn[] = {
        { GFX_STATE_VA, "GfxState" }, { GFX_STEP_VA, "GfxStep" }, { GFX_SAVE_VA, "GfxSave" },
    };
    uint32_t esp = g_esp;
    size_t i;

    for (i = 0; i < sizeof fn / sizeof fn[0]; i++) {
        uint32_t name = push_str(fn[i].name);
        PUSH32(g_esp, fn[i].va);
        GUEST_CALL(sub_00251786);
        PUSH32(g_esp, g_eax);
        PUSH32(g_esp, name);
        g_ecx = options_obj;
        GUEST_CALL(sub_00251FF6);
        g_esp = esp;
    }
    log_msg(LOG_DEBUG, "MENU", "graphics functions registered");
}

recomp_func_t gfx_menu_lookup(uint32_t va)
{
    switch (va) {
    case GFX_STATE_VA: return menu_GfxState;
    case GFX_STEP_VA:  return menu_GfxStep;
    case GFX_SAVE_VA:  return menu_GfxSave;
    default:           return NULL;
    }
}
