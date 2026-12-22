/* The launcher's "Auto" aspect ratio: the monitor's shape, handed to the game
 * as RECOMP_ASPECT (main.c reads the monitor itself only on Windows). */
#ifndef SSXOT_MONITOR_ASPECT_H
#define SSXOT_MONITOR_ASPECT_H

#include <stddef.h>

/* Writes w/h ("1.7778") to buf and returns 1 when the monitor is wider than
 * 4:3; otherwise writes "" and returns 0 (unknown size, 4:3, 5:4, portrait). */
int monitor_aspect(int w, int h, char *buf, size_t n);

/* The launcher window's height: its form's, at most the screen's usable height (<= 0: unknown). */
int window_fit(int form, int usable);

/* scroll kept between the form's top and its end in a view this high; 0 when it all fits. */
int scroll_clamp(int scroll, int form, int view);

#endif
