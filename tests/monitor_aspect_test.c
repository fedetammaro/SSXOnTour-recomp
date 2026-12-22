/* src/launcher/monitor_aspect.c: "Auto" aspect from the monitor's size, as
 * the game's RECOMP_ASPECT; nothing when the shape is unknown or not wide.
 * The launcher window's height on that monitor, and how far its form scrolls. */
#include "../src/launcher/monitor_aspect.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    char buf[32];

    /* Wide monitors: their shape. */
    CHECK(monitor_aspect(1920, 1080, buf, sizeof buf) && !strcmp(buf, "1.7778"));
    CHECK(monitor_aspect(3440, 1440, buf, sizeof buf) && !strcmp(buf, "2.3889"));
    CHECK(monitor_aspect(5120, 1440, buf, sizeof buf) && !strcmp(buf, "3.5556"));

    /* 4:3, 5:4 and portrait: the game stays 4:3. */
    CHECK(!monitor_aspect(1024, 768, buf, sizeof buf) && !*buf);
    CHECK(!monitor_aspect(1280, 1024, buf, sizeof buf) && !*buf);
    CHECK(!monitor_aspect(1080, 1920, buf, sizeof buf) && !*buf);

    /* Unknown size. */
    CHECK(!monitor_aspect(0, 0, buf, sizeof buf) && !*buf);
    CHECK(!monitor_aspect(1920, -1, buf, sizeof buf) && !*buf);

    /* The window: as high as its form, at most the usable screen. */
    CHECK(window_fit(870, 1040) == 870);
    CHECK(window_fit(870, 870) == 870);
    CHECK(window_fit(870, 724) == 724);
    CHECK(window_fit(870, 0) == 870);           /* unknown screen */
    CHECK(window_fit(870, -5) == 870);

    /* Scrolling stops at the form's two ends; a form that fits does not scroll. */
    CHECK(scroll_clamp(100, 870, 724) == 100);
    CHECK(scroll_clamp(-40, 870, 724) == 0);
    CHECK(scroll_clamp(500, 870, 724) == 146);
    CHECK(scroll_clamp(40, 870, 870) == 0);
    CHECK(scroll_clamp(40, 400, 724) == 0);

    if (fails) return 1;
    puts("monitor_aspect_test: ok");
    return 0;
}
