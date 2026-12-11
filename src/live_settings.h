/* Settings changed while the game runs, from any thread. The renderer takes
 * them between two frames (vkr_backend.c, live_flip), once no new request has
 * come for a moment: stepping quickly through a row rebuilds the picture once. */
#ifndef SSXOT_LIVE_SETTINGS_H
#define SSXOT_LIVE_SETTINGS_H

#include "vk/vkr.h"

#ifdef SSX3_VULKAN
void live_request(const VkrSettings *s);   /* a newer request replaces a waiting one */
/* The last request: 0 waiting, 1 applied, -1 refused. *now = what is in use.
 * Before any request 1; always -1 without the Vulkan renderer. */
int  live_result(VkrSettings *now);
void live_set_aspect(const char *value);   /* "auto" (the window's shape), "16:9", "21:9", "32:9", "0" */
void live_set_hud_edges(int on);
int  live_msaa_ok(int samples);             /* what the GPU can do */
float live_max_aniso(void);                 /* 1 = none */
#else                                       /* only the software renderer: nothing can change */
static inline void live_request(const VkrSettings *s) { (void)s; }
static inline int live_result(VkrSettings *now) { *now = (VkrSettings){0}; return -1; }
static inline void live_set_aspect(const char *value) { (void)value; }
static inline void live_set_hud_edges(int on) { (void)on; }
static inline int live_msaa_ok(int samples) { return samples == 1; }
static inline float live_max_aniso(void) { return 1.0f; }
#endif

#endif
