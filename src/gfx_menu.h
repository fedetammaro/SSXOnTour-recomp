/* The port's functions for the game's menus (docs/superpowers/specs/2026-12-10-ingame-graphics-menu-design.md). */
#ifndef SSXOT_GFX_MENU_H
#define SSXOT_GFX_MENU_H

#include <stdint.h>

typedef void (*recomp_func_t)(void);

/* Adds our functions to the menus' `Options` object, after the game's own. */
void gfx_menu_register(uint32_t options_obj);
/* The function behind one of our addresses; NULL for any other address. */
recomp_func_t gfx_menu_lookup(uint32_t va);

/* ---- the rows (gfx_rows.c; no guest memory) ----
 * Page 0: resolution, aspect ratio, fullscreen, HUD at edges, anti-aliasing,
 * texture filter, effects (no text: it opens page 1). Page 1: CRT, Ink & Color,
 * colour, sharpen, lines. They show what is in use, or what was just asked for.
 * Call from one thread. */
typedef struct { const char *text; int disabled; } GfxRow;
int  gfx_rows(int page, GfxRow out[7]);     /* number of rows; 0 = no such page */
int  gfx_step(int page, int row, int how);  /* how: 0 Left, 1 Right, 2 A (wraps round); 1 = changed */
int  gfx_waiting(void);                     /* the renderer has not answered yet: rows may change back */
void gfx_save(void);                        /* what the player changed and the renderer took */

#endif
