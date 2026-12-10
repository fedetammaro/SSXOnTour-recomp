/* The port's functions for the game's menus (docs/superpowers/specs/2026-12-10-ingame-graphics-menu-design.md). */
#ifndef SSXOT_GFX_MENU_H
#define SSXOT_GFX_MENU_H

#include <stdint.h>

typedef void (*recomp_func_t)(void);

/* Adds our functions to the menus' `Options` object, after the game's own. */
void gfx_menu_register(uint32_t options_obj);
/* The function behind one of our addresses; NULL for any other address. */
recomp_func_t gfx_menu_lookup(uint32_t va);

#endif
