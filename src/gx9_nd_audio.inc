/* GX9 V1.5. Cumulative counters for the USB test, not the number of photos. */
volatile struct {
    uint32_t first, suppressed, auto_electronic;
} gx9_nd_audio_trace;

/* 04000632 bypasses this call for an explicit shutter or an AE restriction.
 * For AUTO with both choices, decline mechanical for this exposure only.
 * Keep the original Tv calculation and final mechanical veto at 040007F8. */
__attribute__((used)) static uint32_t gx9_nd_auto_mechanical(uint32_t mask,
    const uint8_t *request, uint32_t veto, int32_t tv)
{
    uint32_t frames = gx9_nd_capture_frames();
    if (mask == 3u && !veto && tv >= 0 && (uintptr_t)request == 0x05f62888u &&
        request[2] == 4u && frames &&
        *(volatile uint32_t *)0x05ec75d0u == 0x700u &&
        *(volatile uint32_t *)0x06144438u == 0x700u &&
        *(volatile uint32_t *)0x05ec985cu - 1u < frames) {
        ++gx9_nd_audio_trace.auto_electronic;
        return 0;
    }
    return ((uint32_t (*)(uint32_t))0x04003a13u)(mask);
}

/* Match 0400063C, 04000646 and the signed Tv read at 040007EA. */
__attribute__((naked)) static void gx9_nd_auto_hook(void)
{
    __asm__("mov r1, r5\n\tmov r2, r6\n\tldrsh r3, [sp, #0x70]\n\t"
            "b.w gx9_nd_auto_mechanical");
}

/* 0402D6BC still chooses the tone, volume and silent mode. Its burst-start
 * test at 0402D6F6 uses the same slot and zero-based index. */
__attribute__((used)) static void gx9_nd_play_shutter(uint32_t tone, uint32_t volume,
                                                     const volatile uint32_t *seq)
{
    if (seq[0] == 0x700u && tone >= 0x14u && tone <= 0x16u && gx9_nd_group_frames()) {
        uint32_t slot = seq[0x60 / 4];
        if (slot < 16u) {
            if (*(volatile uint32_t *)(0x072c7394u + slot * 64u + 0x28u)) {
                ++gx9_nd_audio_trace.suppressed;
                return;
            }
            ++gx9_nd_audio_trace.first;
        }
    }
    ((void (*)(uint32_t, uint32_t))0x0408dd27u)(tone, volume);
}

/* At this BL r5 holds the sequence, r0/r1 the original tone and volume. */
__attribute__((naked)) static void gx9_nd_audio_hook(void)
{
    __asm__("mov r2, r5\n\tb.w gx9_nd_play_shutter");
}

static int gx9_nd_audio_install(void)
{
    return gx9_hook_bl(0x0402d73cu, (void *)gx9_nd_audio_hook, 0xf060u, 0xfaf3u) &&
           gx9_hook_bl(0x04000674u, (void *)gx9_nd_auto_hook, 0xf003u, 0xf9cdu);
}
