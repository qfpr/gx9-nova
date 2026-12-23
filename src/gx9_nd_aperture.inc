/* GX9 V1.5. Only change the type returned to the normal still preparer.
 * 04239050 itself fills both capture records, subtype and frame index. */
static volatile uint32_t g_nd_aperture_group;

/* Per A-mode group. Count actual lens requests, not mechanical movements. */
volatile struct {
    uint32_t drive, reset, target, checks, held;
} gx9_nd_iris_trace;

/* 0411C932 only dispatches a nonempty script command. Observe the aperture
 * commands of capture (27) and return (29), preserving the entire transaction. */
static void gx9_nd_lens_submit(volatile uint16_t *packet)
{
    if (g_nd_aperture_group && (uintptr_t)packet == 0x06219478u) {
        uint32_t op = *(volatile uint32_t *)0x0621a400u;
        uint16_t cmd = packet[2];
        if (op == 0x27u && (cmd == 0xb0d2u || cmd == 0xb2d2u)) {
            gx9_nd_iris_trace.target = packet[3];
            ++gx9_nd_iris_trace.drive;
        }
        if (op == 0x29u && (cmd == 0xb0d7u || cmd == 0xb2d7u))
            ++gx9_nd_iris_trace.reset;
    }
    ((void (*)(volatile uint16_t *))0x04038467u)(packet);
}

/* Use the stock burst hold decision only after one valid stop-down.
 * 04063162 latches +445. 04063106 clears it and schedules the full return
 * script when +5E0 falls, including on early stop. Never own either flag. */
static uint32_t gx9_nd_iris_hold(const uint32_t *seq)
{
    uint32_t stock = ((uint32_t (*)(const uint32_t *))0x04062e73u)(seq);
    if (stock || !g_nd_aperture_group || !seq || seq[0] != 0x700u ||
        seq[1] != 3u || seq[2] != 1u) return stock;

    ++gx9_nd_iris_trace.checks;
    volatile uint8_t *lens = (volatile uint8_t *)0x0634fcb8u;
    uint32_t target = gx9_nd_iris_trace.target;
    if (gx9_nd_iris_trace.drive != 1u || gx9_nd_iris_trace.reset ||
        target != *(volatile uint16_t *)(lens + 0x438) || target >= 0x8000u ||
        target <= *(volatile uint16_t *)(lens + 0xac6) ||
        *(volatile uint32_t *)(lens + 0x5e0) != 1u || lens[0x446] ||
        *(volatile uint32_t *)0x05ec985cu - 1u >= gx9_nd_capture_frames())
        return 0;

    /* Match 0411DD42. Only D6A8 and D932 implement both halves of hold.
     * The 14-42 II switches out of the packed protocol after B189. */
    if (*(volatile uint32_t *)0x05ecb2c4u == 1u) {
        if (*(volatile uint8_t *)0x05ecb4c7u) return 0;
    } else if (*(volatile uint32_t *)0x05ecb4dcu == 1u &&
               ((lens[0x45d] & 1u) || lens[0xc44] == 1u)) return 0;
    ++gx9_nd_iris_trace.held;
    return 1;
}

/* Keep the transport choice paired with the stock latch. During final
 * restoration +445 is already clear even though the group is still latched. */
static uint32_t gx9_nd_iris_return(const uint32_t *seq)
{
    if (g_nd_aperture_group && gx9_nd_iris_trace.held && seq &&
        seq[0] == 0x700u && seq[1] == 3u && seq[2] == 1u &&
        *(volatile uint8_t *)0x063500fdu == 1u) return 1;
    return ((uint32_t (*)(const uint32_t *))0x04062e73u)(seq);
}

static uint32_t gx9_nd_capture_type(void)
{
    uint32_t type = ((uint32_t (*)(void))0x04238ebfu)();
    g_nd_aperture_group = 0;
    if (type == 0x100u && GX9_MODE == 0x10u &&
        /* Leave the possible 0x100 -> 0x101 conversion at 04239068 alone. */
        !(*(volatile uint8_t *)0x05ec6952u && (*(volatile uint16_t *)0x0613b598u & 0x100u))) {
        gx9_nd_group_start(0x700u);
        if (gx9_nd_group_frames()) {
            gx9_nd_iris_trace.drive = gx9_nd_iris_trace.reset = 0;
            gx9_nd_iris_trace.target = gx9_nd_iris_trace.checks = gx9_nd_iris_trace.held = 0;
            g_nd_aperture_group = 1;
            return 0x700u;
        }
    } else {
        gx9_nd_group_start(type);
    }
    return type;
}

/* The alternate preparer explicitly demotes several bursts to single.
 * Latch a native SCN 17 group here, never start a new burst in A. */
static uint32_t gx9_nd_alternate_type(void)
{
    uint32_t type = ((uint32_t (*)(void))0x04238ebfu)();
    g_nd_aperture_group = 0;
    gx9_nd_group_start(type);
    return type;
}

/* Motion tracking has a separate scene predicate. Scope its override to
 * these M5 calls while the shutter task has queued frames (+0x18) or the
 * tracker is live (041BB408 sets the flag, 041BB320 clears it). */
static uint32_t gx9_nd_motion(void)
{
    if (((uint32_t (*)(void))0x03ff547bu)()) return 1;
    return g_nd_aperture_group &&
           *(volatile uint32_t *)0x05ec75d0u == 0x700u &&
           *(volatile uint32_t *)0x06144438u == 0x700u &&
           (*(volatile uint32_t *)0x05ec985cu || *(volatile uint32_t *)0x05ecdf8cu);
}

static int gx9_nd_aperture_install(void)
{
    return gx9_hook_bl(0x0411c932u, (void *)gx9_nd_lens_submit, 0xf71bu, 0xfd98u) &&
           gx9_hook_bl(0x040e2116u, (void *)gx9_nd_iris_return, 0xf780u, 0xfeacu) &&
           gx9_hook_bl(0x0406315au, (void *)gx9_nd_iris_hold, 0xf7ffu, 0xfe8au) &&
           gx9_hook_bl(0x040ae064u, (void *)gx9_nd_motion, 0xf747u, 0xfa09u) && /* init */
           gx9_hook_bl(0x0402d4ccu, (void *)gx9_nd_motion, 0xf7c7u, 0xffd5u) && /* inputs */
           gx9_hook_bl(0x040d4de6u, (void *)gx9_nd_motion, 0xf720u, 0xfb48u) && /* submit */
           gx9_hook_bl(0x040a6502u, (void *)gx9_nd_motion, 0xf74eu, 0xffbau) && /* scale */
           gx9_hook_bl(0x041bb25eu, (void *)gx9_nd_motion, 0xf63au, 0xf90cu) &&
           gx9_hook_bl(0x0423928au, (void *)gx9_nd_alternate_type, 0xf7ffu, 0xfe18u) &&
           gx9_hook_bl(0x04239056u, (void *)gx9_nd_capture_type, 0xf7ffu, 0xff32u);
}
