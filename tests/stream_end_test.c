/* src/ssxot_overrides.c, sub_0021ED94: the disk thread's block scan must see a
 * request's end marker even when the loader is waiting for the guest CPU.
 * The generated body is faked with the one step that matters: publish the
 * block, unlock, then read its tag again. Guest memory is a buffer. */
#include "recomp/gen/recomp_types.h"
#include <stdio.h>

#define BASE      0x00010000u
#define BLOCK     (BASE + 0x100u)
#define END_TAG   0x6C454353u
#define FREE_TAG  0xFFFFFFFEu

static uint32_t s_ram[0x100];
ptrdiff_t g_xbox_mem_offset;
RECOMP_TLS uint32_t g_eax, g_ecx, g_esp;
RECOMP_TLS double g_fp_stack[8];
RECOMP_TLS int g_fp_top;

void sub_0021ED94(void);

static int s_no_preempt, s_loader_waits;
void xbox_NoPreemptEnter(void) { s_no_preempt++; }
void xbox_NoPreemptLeave(void) { s_no_preempt--; }

/* Leaving the lock gives the CPU to a waiting loader, which uses the block and
 * frees it, unless the thread may not be preempted (the toolkit's rule). */
static void unlock(void)
{
    if (s_loader_waits && !s_no_preempt)
        ST32(BLOCK, FREE_TAG);
}

void sub_0021ED94_gen(void)
{
    unlock();
    g_eax = MEM32(BLOCK) == END_TAG;
}

/* The rest of what ssxot_overrides.c links to; never called here. */
#define UNUSED(name) void name(void) { fprintf(stderr, "unexpected call: " #name "\n"); abort(); }
UNUSED(sub_00094560_gen) UNUSED(sub_00094680_gen) UNUSED(sub_00094EB0_gen) UNUSED(sub_00095210_gen)
UNUSED(sub_0009D060_gen) UNUSED(sub_0021E575_gen) UNUSED(sub_00221F4C_gen) UNUSED(sub_00225DEE_gen)
UNUSED(sub_00226C8E_gen) UNUSED(sub_0022CF1C_gen) UNUSED(sub_002C0886_gen) UNUSED(sub_002C2730_gen)
UNUSED(sub_002D5733_gen) UNUSED(sub_002E2AA1_gen) UNUSED(gfx_menu_register) UNUSED(ssx3_Aspect)
UNUSED(ssx3_WidescreenNow) UNUSED(xbox_DspAckAdd) UNUSED(xbox_FramebufferSetGammaRamp)
UNUSED(xbox_Nv2aSwmHandled) UNUSED(GetTickCount)

static int fails;
static void check(const char *what, uint32_t tag, int loader_waits, uint32_t want)
{
    ST32(BLOCK, tag);
    s_loader_waits = loader_waits;
    g_eax = BASE;
    sub_0021ED94();
    if (g_eax != want) {
        fprintf(stderr, "FAIL %s: end %u, want %u\n", what, g_eax, want);
        fails++;
    }
    if (s_no_preempt != 0) {
        fprintf(stderr, "FAIL %s: the thread stays non-preemptible (%d)\n", what, s_no_preempt);
        fails++;
    }
}

int main(void)
{
    g_xbox_mem_offset = (ptrdiff_t)((uintptr_t)s_ram - BASE);
    check("end marker, nobody waiting", END_TAG, 0, 1);
    check("end marker, the loader waiting", END_TAG, 1, 1);
    check("ordinary block, the loader waiting", 0x12345678u, 1, 0);
    if (!fails)
        printf("stream_end: all checks passed\n");
    return fails != 0;
}
