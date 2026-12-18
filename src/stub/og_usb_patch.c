/*
 * GX9 Live-USB Open Gate 30p CPU-Cache-Synced Patch Trampoline (0x04760A00)
 *
 * Reads mode at 0x047609F0 (1 = apply 9 Approach-A Open Gate 30p patches, 0 = restore stock),
 * restores the 0-Hz cold touch entry 0x03F6D3E8 (bl 0x0427FEAA = 0xFD5FF312),
 * writes all 9 sites from the Cortex-A7 CPU with full D/I-cache & branch predictor
 * maintenance, and tail-jumps to 0x0427FEAB preserving r0..r3 and lr.
 */
#include <stdint.h>

#define OG_USB_MODE_ADDR  0x047609F0u
#define COLD_HOOK_ADDR    0x03F6D3E8u
#define COLD_ORIG_WORD    0xFD5FF312u
#define COLD_ORIG_TARGET  0x0427FEABu

typedef struct {
    uint32_t addr;
    uint8_t  n;
    uint8_t  orig[4];
    uint8_t  val[4];
} og_usb_patch_t;

static const og_usb_patch_t g_og_usb_patches[] = {
    { 0x04445F30u, 4, { 8,0,0,0 },      { 6,0,0,0 } },
    { 0x04445F3Cu, 4, { 32,0,0,0 },     { 36,0,0,0 } },
    { 0x04445F40u, 4, { 33,0,0,0 },     { 37,0,0,0 } },
    { 0x041AE94Eu, 2, { 0x2du, 0x27u }, { 0x33u, 0x27u } },
    { 0x041AE952u, 2, { 0x0bu, 0x27u }, { 0x11u, 0x27u } },
    { 0x041AEC4Cu, 2, { 0x34u, 0x28u }, { 0x33u, 0x28u } },
    { 0x041AEC52u, 2, { 0x13u, 0x28u }, { 0x11u, 0x28u } },
    { 0x04030662u, 2, { 0x02u, 0x20u }, { 0x00u, 0x20u } },
    { 0x0402F70Cu, 2, { 0x80u, 0xb3u }, { 0x00u, 0xbfu } },
};
#define OG_USB_NPATCH (sizeof(g_og_usb_patches) / sizeof(g_og_usb_patches[0]))

static inline void dcache_clean_line(uint32_t addr)
{
    uint32_t a = addr & ~31u;
    __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" :: "r"(a) : "memory");
}

void og_usb_patch_apply(void)
{
    uint32_t mode = *(volatile uint32_t *)OG_USB_MODE_ADDR;

    /* Restore cold touch entry first */
    *(volatile uint32_t *)COLD_HOOK_ADDR = COLD_ORIG_WORD;
    dcache_clean_line(COLD_HOOK_ADDR);

    for (uint32_t i = 0; i < OG_USB_NPATCH; i++) {
        const og_usb_patch_t *p = &g_og_usb_patches[i];
        const uint8_t *src = (mode != 0u) ? p->val : p->orig;
        if (p->n == 2u) {
            uint16_t v = (uint16_t)src[0] | ((uint16_t)src[1] << 8);
            *(volatile uint16_t *)(unsigned long)p->addr = v;
        } else {
            uint32_t v = (uint32_t)src[0] |
                         ((uint32_t)src[1] << 8) |
                         ((uint32_t)src[2] << 16) |
                         ((uint32_t)src[3] << 24);
            *(volatile uint32_t *)(unsigned long)p->addr = v;
        }
        dcache_clean_line(p->addr);
        dcache_clean_line(p->addr + (uint32_t)p->n - 1u);
    }

    __asm__ volatile ("dsb ish" ::: "memory");
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 0" :: "r"(0u) : "memory"); /* ICIALLUIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 0" :: "r"(0u) : "memory"); /* ICIALLU */
    __asm__ volatile ("mcr p15, 0, %0, c7, c1, 6" :: "r"(0u) : "memory"); /* BPIALLIS */
    __asm__ volatile ("mcr p15, 0, %0, c7, c5, 6" :: "r"(0u) : "memory"); /* BPIALL */
    __asm__ volatile ("dsb ish\n\tisb" ::: "memory");
}

__attribute__((naked, section(".text.entry")))
void og_usb_patch_entry(void)
{
    __asm__ volatile (
        "push {r0-r7, lr}\n\t"
        "bl og_usb_patch_apply\n\t"
        "pop {r0-r7, lr}\n\t"
        "movw r12, #0xfeab\n\t"
        "movt r12, #0x0427\n\t"
        "bx r12\n\t"
    );
}
