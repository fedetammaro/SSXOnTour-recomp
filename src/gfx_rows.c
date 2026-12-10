/* The rows of the graphics pages (gfx_menu.h): which values they show, how they
 * step, and what is saved. */
#include "gfx_menu.h"
#include "live_settings.h"
#include "log.h"
#include "settings.h"

#include <stdlib.h>
#include <string.h>

extern void xbox_FramebufferSetFullscreen(int on);
extern int  xbox_FramebufferIsFullscreen(void);

#define EFFECTS SET_COUNT               /* the row that opens the second page */
static const int k_page0[] = {SET_RESOLUTION, SET_ASPECT, SET_FULLSCREEN, SET_HUD_EDGES, SET_MSAA, SET_ANISO, EFFECTS};
static const int k_page1[] = {SET_CRT, SET_INK, SET_INK_COLOR, SET_INK_SHARPEN, SET_INK_LINES};
static const struct { const int *id; int n; } k_pages[] = {{k_page0, 7}, {k_page1, 5}};

/* Choices sent to the renderer and not answered yet, + 1 (0 = none): they count
 * as the player's only when it has taken them. */
static int s_asked[SET_COUNT];
static VkrSettings s_request, s_now;    /* the last one sent; what is in use */
static int s_unsaved;

static void keep(int id, int index)
{
    settings_set((SettingId)id, index);
    s_unsaved = 1;
}

/* Takes the renderer's answer, if there is one. 0 = still waiting. */
static int settle(void)
{
    int r = live_result(&s_now);
    if (!r)
        return 0;
    for (int id = 0; id < SET_COUNT; id++) {
        if (s_asked[id] && r > 0)
            keep(id, s_asked[id] - 1);
        s_asked[id] = 0;
    }
    return 1;
}

static double value(int id, int index) { return atof(settings_def((SettingId)id)->choices[index].value); }

/* The last choice that is not above what is in use. */
static int at_most(int id, double used)
{
    int i = settings_def((SettingId)id)->n - 1;
    while (i > 0 && value(id, i) > used)
        i--;
    return i;
}

static int shown(int id)
{
    if (s_asked[id])
        return s_asked[id] - 1;
    switch (id) {
    case SET_MSAA:       return at_most(id, s_now.msaa);
    case SET_ANISO:      return at_most(id, s_now.aniso);
    case SET_CRT:        return s_now.crt != 0;
    case SET_INK:        return s_now.ink != 0;
    case SET_FULLSCREEN: return xbox_FramebufferIsFullscreen() != 0;
    default:             return settings_get((SettingId)id);
    }
}

static int supported(int id, int index)
{
    double v = value(id, index);
    if (id == SET_MSAA)
        return v <= 1 || live_msaa_ok((int)v);
    return id != SET_ANISO || v <= 1 || v <= live_max_aniso();
}

static int is_strength(int id) { return id == SET_INK_COLOR || id == SET_INK_SHARPEN || id == SET_INK_LINES; }

static void ask(int id, int index)
{
    const char *res;
    int k;
    for (k = 0; k < SET_COUNT && !s_asked[k]; k++)
        ;
    if (k == SET_COUNT)                 /* nothing is waiting: start from what is in use */
        s_request = s_now;
    s_asked[id] = index + 1;
    switch (id) {
    case SET_RESOLUTION:
        res = settings_def(SET_RESOLUTION)->choices[index].value;
        if (!*res)                      /* Auto: the display's height, from the launcher */
            res = getenv("RECOMP_RES_AUTO");
        s_request.scale = (float)((res && atof(res) > 0 ? atof(res) : 480.0) / 480.0);
        break;
    case SET_MSAA:  s_request.msaa = index ? (int)value(id, index) : 1; break;
    case SET_ANISO: s_request.aniso = index ? (float)value(id, index) : 1.0f; break;
    case SET_CRT:   s_request.crt = index; break;
    default:                            /* Ink: the launcher passes no strengths while it is off */
        s_request.ink = shown(SET_INK);
        for (k = 0; k < 3; k++)
            s_request.ink_p[k] = (float)value(SET_INK_COLOR + k, shown(SET_INK_COLOR + k)) / 100.0f;
        break;
    }
    live_request(&s_request);
}

int gfx_waiting(void) { return !settle(); }

int gfx_rows(int page, GfxRow out[7])
{
    if (page < 0 || page > 1)
        return 0;
    settle();
    for (int i = 0; i < k_pages[page].n; i++) {
        int id = k_pages[page].id[i];
        out[i].text = id == EFFECTS ? "" : settings_def((SettingId)id)->choices[shown(id)].menu;
        out[i].disabled = is_strength(id) && !shown(SET_INK);
    }
    return k_pages[page].n;
}

int gfx_step(int page, int row, int how)
{
    int id, n, i, from, step = how == 0 ? -1 : 1;
    if (page < 0 || page > 1 || row < 0 || row >= k_pages[page].n || how < 0 || how > 2) {
        log_msg(LOG_WARN, "MENU", "graphics: no such step (page %d, row %d, how %d)", page, row, how);
        return 0;
    }
    id = k_pages[page].id[row];
    settle();
    if (id == EFFECTS || (is_strength(id) && !shown(SET_INK)))
        return 0;
    n = settings_def((SettingId)id)->n;
    i = from = shown(id);
    do {
        i += step;
        if (how == 2)
            i %= n;
        if (i < 0 || i >= n || i == from)
            return 0;
    } while (!supported(id, i));
    switch (id) {
    case SET_ASPECT:     live_set_aspect(settings_def(SET_ASPECT)->choices[i].value); keep(id, i); break;
    case SET_HUD_EDGES:  live_set_hud_edges(i); keep(id, i); break;
    case SET_FULLSCREEN: xbox_FramebufferSetFullscreen(i); keep(id, i); break;
    default:             ask(id, i); break;
    }
    return 1;
}

void gfx_save(void)
{
    static int said;
    const char *ini = getenv("RECOMP_SETTINGS_INI");
    settle();
    if (!s_unsaved)
        return;
    if (settings_save())
        s_unsaved = said = 0;
    else if (!said++)
        log_msg(LOG_WARN, "MENU", "graphics settings not saved, they last until the game ends: %s",
                ini && *ini ? ini : "the game was not started by the launcher");
}
