/* The offscreen GPU targets over a long session (vkr_offscreen_use): every
 * event brings new ones, so old ones have to make room. Needs a Vulkan GPU;
 * without one the test is skipped (77). */
#include "../src/vk/vkr.h"
#include <stdio.h>

static int fails;
#define CHECK(c, n) do { if (!(c)) { printf("FAIL %s:%d target %d: %s\n", __FILE__, __LINE__, n, #c); fails++; } } while (0)

static int draw_into(VkrContext *c, uint32_t key, uint32_t size)
{
    static const float grey[4] = {0.5f, 0.5f, 0.5f, 1.0f};
    if (!vkr_offscreen_use(c, key, size, size, 4.0f, 16777215.0f))
        return 0;
    vkr_clear(c, grey, 1, 1.0f);
    vkr_offscreen_done(c);
    return vkr_offscreen_tex(c, key) != NULL;
}

int main(void)
{
    enum { KEPT = 0x82000000, SHOWN = 0x82100000 };
    VkrContext *c = vkr_create();
    int i, slot;
    if (!c || !vkr_set_target(c, 640, 480, 16777215.0f)) {
        printf("vkr_offscreen: no Vulkan GPU, skipped\n");
        return 77;
    }
    CHECK(draw_into(c, SHOWN, 256), -1);
    for (i = 0; i < 40; i++) {
        CHECK(draw_into(c, KEPT, 128), i);                          /* drawn every frame */
        CHECK(vkr_offscreen_tex(c, SHOWN) != NULL, i);              /* drawn once, shown every frame */
        CHECK(draw_into(c, 0x83000000u + (uint32_t)i * 0x40000u, i & 1 ? 256 : 128), i);
        CHECK(vkr_offscreen_tex(c, KEPT) != NULL, i);
        slot = vkr_flip_submit(c);
        CHECK(slot >= 0 && vkr_frame_pixels(c, slot), i);
        if (slot >= 0)
            vkr_frame_release(c, slot);
    }
    vkr_destroy(c);
    if (!fails)
        printf("vkr_offscreen: all checks passed\n");
    return fails != 0;
}
