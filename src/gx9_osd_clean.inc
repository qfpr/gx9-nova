/*
 * GX9 V1.5 Clean OSD Patches (Clean-Room Implementation)
 *
 * Targets postboot1 (0x047F0000..0x04C30000):
 *   1. gx9_clean_level  : Remove black background boxes behind stock level gauge
 *   2. gx9_compact_hist : Half-height (64 px) compact stock live histogram
 *
 * Every patch pass verifies range bounds, alignment, per-site values
 * (orig or patched), and the full-function FNV-1a-32 signature before writing.
 */

#include <stdint.h>

#define GX9_PB1_BASE            0x047F0000u
#define GX9_PB1_END             0x04C30000u

#define GX9_FNV1A_OFFSET        2166136261u
#define GX9_FNV1A_PRIME         16777619u

#define GX9_LEVEL_FN_START      0x048A4FD4u
#define GX9_LEVEL_FN_WORDS      1151u
#define GX9_LEVEL_FN_FNV1A      0x5ee91756u

#define GX9_HIST_FN_START       0x048C2E68u
#define GX9_HIST_FN_WORDS       2676u
#define GX9_HIST_FN_FNV1A       0x26d481adu

#define GX9_OSD_CLEAN_POLL_DIV  100u

int gx9_clean_level = 0;
int gx9_compact_hist = 0;

typedef struct {
    uint16_t word_off;
    uint16_t orig;
    uint16_t patched;
} gx9_pb1_site_t;

typedef struct {
    uint32_t start_addr;
    uint32_t word_count;
    uint32_t expected_fnv1a;
    const gx9_pb1_site_t *sites;
    uint32_t site_count;
} gx9_pb1_patch_desc_t;

static const gx9_pb1_site_t g_gx9_level_sites[] = {
    { (uint16_t)((0x048A5120u - GX9_LEVEL_FN_START) / 2u), 0xf02au, 0xe000u },
    { (uint16_t)((0x048A513Cu - GX9_LEVEL_FN_START) / 2u), 0xf02au, 0xe000u },
    { (uint16_t)((0x048A51C2u - GX9_LEVEL_FN_START) / 2u), 0xf02au, 0xe000u },
    { (uint16_t)((0x048A51E0u - GX9_LEVEL_FN_START) / 2u), 0xf02au, 0xe000u },
    { (uint16_t)((0x048A558Au - GX9_LEVEL_FN_START) / 2u), 0x9803u, 0xe029u },
    { (uint16_t)((0x048A562Eu - GX9_LEVEL_FN_START) / 2u), 0x9802u, 0xe032u },
};

static const gx9_pb1_patch_desc_t g_gx9_level_desc = {
    .start_addr     = GX9_LEVEL_FN_START,
    .word_count     = GX9_LEVEL_FN_WORDS,
    .expected_fnv1a = GX9_LEVEL_FN_FNV1A,
    .sites          = g_gx9_level_sites,
    .site_count     = (uint32_t)(sizeof(g_gx9_level_sites) / sizeof(g_gx9_level_sites[0])),
};

static const gx9_pb1_site_t g_gx9_hist_sites[] = {
    { (uint16_t)((0x048C2E92u - GX9_HIST_FN_START) / 2u), 0x38fau, 0x3881u },
    { (uint16_t)((0x048C3C0Cu - GX9_HIST_FN_START) / 2u), 0x900cu, 0x2040u },
    { (uint16_t)((0x048C3C0Eu - GX9_HIST_FN_START) / 2u), 0x2040u, 0x900cu },
    { (uint16_t)((0x048C3D14u - GX9_HIST_FN_START) / 2u), 0x38fau, 0x3881u },
    { (uint16_t)((0x048C3D3Eu - GX9_HIST_FN_START) / 2u), 0x38c9u, 0x3850u },
    { (uint16_t)((0x048C3E56u - GX9_HIST_FN_START) / 2u), 0x0180u, 0x0140u },
    { (uint16_t)((0x048C3E5Eu - GX9_HIST_FN_START) / 2u), 0x3886u, 0x3846u },
    { (uint16_t)((0x048C3E84u - GX9_HIST_FN_START) / 2u), 0x0180u, 0x0140u },
    { (uint16_t)((0x048C3E8Cu - GX9_HIST_FN_START) / 2u), 0x3886u, 0x3846u },
    { (uint16_t)((0x048C3EB2u - GX9_HIST_FN_START) / 2u), 0x0180u, 0x0140u },
    { (uint16_t)((0x048C3EC0u - GX9_HIST_FN_START) / 2u), 0x3886u, 0x3846u },
    { (uint16_t)((0x048C3FC2u - GX9_HIST_FN_START) / 2u), 0x0144u, 0x0124u },
    { (uint16_t)((0x048C4006u - GX9_HIST_FN_START) / 2u), 0x3040u, 0x3020u },
    { (uint16_t)((0x048C404Cu - GX9_HIST_FN_START) / 2u), 0x3040u, 0x3020u },
    { (uint16_t)((0x048C40B8u - GX9_HIST_FN_START) / 2u), 0x2040u, 0x2020u },
    { (uint16_t)((0x048C40CEu - GX9_HIST_FN_START) / 2u), 0x2040u, 0x2020u },
    { (uint16_t)((0x048C4294u - GX9_HIST_FN_START) / 2u), 0x2040u, 0x2020u },
    { (uint16_t)((0x048C42A8u - GX9_HIST_FN_START) / 2u), 0x2080u, 0x2040u },
    { (uint16_t)((0x048C42BEu - GX9_HIST_FN_START) / 2u), 0x2c01u, 0x0840u },
    { (uint16_t)((0x048C42C2u - GX9_HIST_FN_START) / 2u), 0xd005u, 0x1e60u },
    { (uint16_t)((0x048C42C4u - GX9_HIST_FN_START) / 2u), 0x2c02u, 0x2801u },
    { (uint16_t)((0x048C42C6u - GX9_HIST_FN_START) / 2u), 0xd003u, 0xd903u },
};

static const gx9_pb1_patch_desc_t g_gx9_hist_desc = {
    .start_addr     = GX9_HIST_FN_START,
    .word_count     = GX9_HIST_FN_WORDS,
    .expected_fnv1a = GX9_HIST_FN_FNV1A,
    .sites          = g_gx9_hist_sites,
    .site_count     = (uint32_t)(sizeof(g_gx9_hist_sites) / sizeof(g_gx9_hist_sites[0])),
};

static void gx9_pb1_sync_icache(uint32_t addr, uint32_t len)
{
    uint32_t line;
    uint32_t end;

    if (len == 0u) {
        return;
    }

    line = addr & ~31u;
    end = addr + len;
    while (line < end) {
        __asm__ volatile ("mcr p15, 0, %0, c7, c11, 1" :: "r"(line) : "memory"); /* DCCMVAU */
        line += 32u;
    }

    __asm__ volatile ("dsb ish" ::: "memory");
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory"); /* ICIALLUIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 0" :: "r"(0u) : "memory"); /* ICIALLU */
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory"); /* BPIALLIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 6" :: "r"(0u) : "memory"); /* BPIALL */
    __asm__ volatile ("dsb ish\n\tisb" ::: "memory");
}

static void gx9_pb1_apply_desc(const gx9_pb1_patch_desc_t *desc, int enable)
{
    volatile uint16_t *code;
    uint32_t h = GX9_FNV1A_OFFSET;
    uint32_t site_idx = 0u;
    uint32_t i;
    uint32_t min_addr = 0u;
    uint32_t max_end = 0u;
    int changed = 0;

    if (!desc || !desc->sites || desc->site_count == 0u || desc->word_count == 0u) {
        return;
    }
    if ((desc->start_addr & 1u) != 0u ||
        desc->start_addr < GX9_PB1_BASE ||
        desc->start_addr >= GX9_PB1_END ||
        desc->word_count > (GX9_PB1_END - desc->start_addr) / 2u) {
        return;
    }

    code = (volatile uint16_t *)(uintptr_t)desc->start_addr;

    for (i = 0u; i < desc->word_count; i++) {
        uint16_t w = code[i];
        if (site_idx < desc->site_count && desc->sites[site_idx].word_off == i) {
            const gx9_pb1_site_t *s = &desc->sites[site_idx];
            if (w != s->orig && w != s->patched) {
                return;
            }
            w = s->orig;
            site_idx++;
        }
        h ^= (uint32_t)w;
        h *= GX9_FNV1A_PRIME;
    }

    if (site_idx != desc->site_count || h != desc->expected_fnv1a) {
        return;
    }

    for (i = 0u; i < desc->site_count; i++) {
        const gx9_pb1_site_t *s = &desc->sites[i];
        uint16_t want = enable ? s->patched : s->orig;
        if (code[s->word_off] != want) {
            uint32_t site_addr = desc->start_addr + (uint32_t)s->word_off * 2u;
            code[s->word_off] = want;
            if (!changed) {
                min_addr = site_addr;
                max_end = site_addr + 2u;
                changed = 1;
            } else {
                if (site_addr < min_addr) {
                    min_addr = site_addr;
                }
                if (site_addr + 2u > max_end) {
                    max_end = site_addr + 2u;
                }
            }
        }
    }

    if (changed) {
        gx9_pb1_sync_icache(min_addr, max_end - min_addr);
    }
}

void gx9_osd_clean_apply(void)
{
    gx9_pb1_apply_desc(&g_gx9_level_desc, gx9_clean_level != 0);
    gx9_pb1_apply_desc(&g_gx9_hist_desc, gx9_compact_hist != 0);
}

void gx9_osd_clean_poll(void)
{
    static uint32_t poll_div = 0u;

    if (!gx9_clean_level && !gx9_compact_hist) {
        poll_div = 0u;
        return;
    }

    if (poll_div == 0u) {
        gx9_osd_clean_apply();
    }

    poll_div++;
    if (poll_div >= GX9_OSD_CLEAN_POLL_DIV) {
        poll_div = 0u;
    }
}
