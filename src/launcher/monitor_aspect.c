/* The launcher's "Auto" aspect ratio and window height (monitor_aspect.h). */
#include "monitor_aspect.h"

#include <stdio.h>

int monitor_aspect(int w, int h, char *buf, size_t n)
{
    /* The range main.c accepts for RECOMP_ASPECT. */
    double a = w > 0 && h > 0 ? (double)w / h : 0;
    int wide = a > 4.0 / 3.0 + 0.01 && a < 8.0;
    if (n)
        snprintf(buf, n, "%s", "");
    if (wide && n)
        snprintf(buf, n, "%.4f", a);
    return wide;
}

int window_fit(int form, int usable)
{
    return usable > 0 && usable < form ? usable : form;
}

int scroll_clamp(int scroll, int form, int view)
{
    int max = form > view ? form - view : 0;
    return scroll < 0 ? 0 : scroll > max ? max : scroll;
}
