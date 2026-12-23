/* GX9 V1.5. The menu selects a target count, not an optical density. */
int gx9_nd_choice;
static volatile uint32_t g_nd_frames;
static uint8_t g_nd_ready;
static uint8_t g_nd_mtx_on;

/* Readable in the test build via obj/nova.map. Counts submissions, not images. */
volatile struct {
    uint32_t groups, frames, seen, changed;
} gx9_nd_trace;

void gx9_nd_select(void)
{
    if (!g_nd_ready) {
        gx9_nd_choice = 0;
        gx9_set_status("ND unavailable");
    }
    g_nd_frames = (unsigned)gx9_nd_choice <= 4u ? 2u * gx9_nd_choice : 0u;
}

/* Read settings only before starting a group. Never set the user's drive,
 * image quality or exposure mode. SCN 17 retains the stock self-timer. */
static uint32_t gx9_nd_requested_frames(void)
{
    uint32_t n = g_nd_frames;
    if (!n || p_recording()) return 0;
    uint8_t mode = GX9_MODE;
    if (mode == 0x64u) return n;
    if (mode != 0x10u || *(volatile uint8_t *)0x0613811eu != 0u ||
        *(volatile uint8_t *)0x06138114u > 1u ||
        *(volatile uint8_t *)0x06138220u != 0u) return 0;
    return n;
}

#include "gx9_nd_frames.inc"
#include "gx9_nd_audio.inc"
#include "gx9_nd_aperture.inc"

/* 040EB176 builds six 12-byte descriptors. At 040EB238 the +8 pointer
 * refers to 0x84 bytes initialized by 040EB250 then filled by 040EB000.
 * Never modify the source calibration, plane addresses, strides or callbacks. */
static void gx9_nd_blend(volatile uint32_t *p)
{
    static const uint8_t weights[] = {128, 171, 192, 205, 214, 220, 224};
    uint32_t i = 0;
    while (i < sizeof(weights) && weights[i] != p[10]) ++i;
    if (i == sizeof(weights)) return;
    if (i == 0) {
        ++gx9_nd_trace.groups;
        gx9_nd_trace.frames = gx9_nd_group_frames();
        gx9_nd_trace.seen = gx9_nd_trace.changed = 0;
    }
    gx9_nd_trace.seen |= 1u << i;
    if (i + 2u > gx9_nd_trace.frames || gx9_nd_trace.changed != (1u << i) - 1u) return;
    if (p[9] != 256u || p[11] != 4u || p[31] != 0u || p[32] != 1u) return;
    for (uint32_t j = 0; j < 18; ++j) {
        if (p[12+j] != (j < 8 ? j * 32u : 256u)) return;
    }
    /* The ninth point is already 256. Leave the second curve untouched. */
    for (uint32_t j = 0; j < 8; ++j) p[12+j] = 256u;
    gx9_nd_trace.changed |= 1u << i;
}

uint32_t gx9_nd_submit(uint32_t *job, void *queue, void *callback)
{
    typedef uint32_t (*submit_fn)(uint32_t *, void *, void *);
    uint32_t slot = (uint32_t)(uintptr_t)job - 0x061e5274u;
    if (slot < 6u * 12u && slot % 12u == 0 &&
        (uintptr_t)queue == 0x061e52bcu + (slot / 12u) * 32u &&
        (uintptr_t)callback == 0x061e537cu + (slot / 12u) * 8u && job[1] &&
        job[2] && !(job[2] & 3u)) {
        gx9_nd_blend((uint32_t *)(uintptr_t)job[2]);
    }
    return ((submit_fn)0x040eeb51u)(job, queue, callback);
}

void gx9_nd_install(void)
{
    g_nd_ready = gx9_hook_bl(0x040EB238u, (void *)gx9_nd_submit, 0xf003u, 0xfc8au) &&
                 gx9_nd_frames_install() && gx9_nd_audio_install() && gx9_nd_aperture_install();
}

int gx9_float_is_open(void);
static int gx9_nd_preview(void)
{
    if (g_night_on || g_ab_bypass || menu_is_open() || gx9_float_is_open() ||
        !p_plain_shooting()) return 0;
    return gx9_nd_requested_frames();
}

/* Display cue for 2/4/6/8 requested frames, round(256 * n^(-1/2.2)). */
static void gx9_nd_channel(uint32_t *dst, uint32_t out, uint32_t ch, int frames)
{
    uint32_t gain = frames == 2 ? 187u : frames == 4 ? 136u : frames == 6 ? 113u : 99u;
    const uint32_t *src = &g_night_orig[ch * 2u + out];
    dst[0] = 1;
    dst[1] = src[0] ? src[2] : 0x44444444u;
    dst[2] = src[0] ? src[4] : 0x44444444u;
    uint32_t total = 0, prev = 0;
    for (uint32_t i = 0; i < 16; ++i) {
        uint32_t shift = (i & 1u) * 16u;
        uint32_t k = 3u + (i >> 1);
        total += src[0] ? (src[k * 2u] >> shift) & 0xffffu : 16u;
        uint32_t scaled = (total * gain + 128u) >> 8;
        if (scaled > 255u) scaled = 255u;
        if (!shift) dst[k] = 0;
        dst[k] |= (scaled - prev) << shift;
        prev = scaled;
    }
}
