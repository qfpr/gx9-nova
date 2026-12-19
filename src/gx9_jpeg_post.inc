/*
 * GX9 Direct-Out JPEG Post-Processing (Clean-Room Implementation)
 *   - CineStill-style Red-Orange Halation (0=Off, 1=Light, 2=Standard, 3=Strong)
 *   - Zero-Crop Gallery Frame & M43 EXIF Watermark (0=Off, 1=Fuji White, 2=Hasselblad Center, 3=Classic Black, 4=Corner Overlay)
 *   - Coexists cleanly with native kind=9 film grain: all kind=2 hooks are
 *     completely unhooked whenever halation==0 && watermark==0 (or g_ab_bypass).
 *
 * #included by nova/gx9_plat.c
 */

#ifndef GX9_JPEG_POST_INC
#define GX9_JPEG_POST_INC

int gx9_halation  = 0; /* 0=Off, 1=Light, 2=Standard, 3=Strong */
int gx9_watermark = 0; /* 0=Off, 1=Fuji White, 2=Hasselblad Center, 3=Classic Black, 4=Corner */

static inline int gx9_jpeg_post_active(void)
{
    return (!g_ab_bypass && (gx9_halation > 0 || gx9_watermark > 0));
}

/* ---- Firmware hook addresses (GX9 V1.5) ---- */
#define GX9_JP_IS_EFF_ADDR      0x040FC72Cu
#define GX9_JP_BLUR_ADDR        0x0403BD70u
#define GX9_JP_BLEND_ADDR       0x0403BAEEu
#define GX9_JP_DCACHE_CLEANINV  0x04326778u /* ARM32: bit0 = 0 */

#define GX9_JP_VEN_IS_EFF       0x04760D30u
#define GX9_JP_VEN_BLUR         0x04760D38u
#define GX9_JP_VEN_BLEND        0x04760D40u

typedef struct {
    uint32_t addr;
    uint8_t  orig[4];
} gx9_jp_site_t;

static const gx9_jp_site_t g_jp_iseff_sites[6] = {
    { 0x040FA398u, { 0x02u, 0xf0u, 0xc8u, 0xf9u } },
    { 0x040FAF2Au, { 0x01u, 0xf0u, 0xffu, 0xfbu } },
    { 0x040FB114u, { 0x01u, 0xf0u, 0x0au, 0xfbu } },
    { 0x040FB22Au, { 0x01u, 0xf0u, 0x7fu, 0xfau } },
    { 0x040FB4DCu, { 0x01u, 0xf0u, 0x26u, 0xf9u } },
    { 0x040FB602u, { 0x01u, 0xf0u, 0x93u, 0xf8u } },
};

static const gx9_jp_site_t g_jp_blur_sites[4] = {
    { 0x0403B696u, { 0x00u, 0xf0u, 0x6bu, 0xfbu } },
    { 0x0403B7B2u, { 0x00u, 0xf0u, 0xddu, 0xfau } },
    { 0x0403B852u, { 0x00u, 0xf0u, 0x8du, 0xfau } },
    { 0x0403B9D4u, { 0x00u, 0xf0u, 0xccu, 0xf9u } },
};

static const gx9_jp_site_t g_jp_blend_site = {
    0x0403B9FAu, { 0x00u, 0xf0u, 0x78u, 0xf8u }
};

static uint8_t  g_jp_hooked = 0;
static volatile uint8_t g_post_armed = 0;

/* Live EXIF + orientation sampled at is_effect_needed */
static volatile int16_t  g_jp_av       = 768;  /* F2.8 */
static volatile int16_t  g_jp_tv       = 1792; /* 1/125s */
static volatile uint32_t g_jp_iso      = 200;
static volatile uint16_t g_jp_focal_mm = 20;
static volatile uint8_t  g_jp_orient   = 0;    /* 0=Landscape, 1=Portrait CW, 2=Portrait CCW */

/* 20MP 2-band tracker */
static uint32_t g_jp_band_y    = 0;
static uint32_t g_jp_full_h    = 0;
static uint32_t g_jp_last_w    = 0;
static uint32_t g_jp_last_tick = 0;

static inline uint8_t *jp_cpu_ptr(uint32_t a)
{
    uint32_t p;
    if (a - 0x20000000u < 0x10000000u) p = a;
    else if (a < 0x50000000u) p = a & 0x0FFFFFFFu;
    else p = (a & 0x0FFFFFFFu) - 0x40000000u;
    if (p < 0x04000000u || p >= 0x3F000000u) return (uint8_t *)0;
    return (uint8_t *)(unsigned long)p;
}

/* ---- Helpers ---- */
static inline uint8_t jp_clamp_u8(int32_t v)
{
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint8_t)v;
}

static inline int8_t jp_clamp_s8(int32_t v)
{
    if (v < -128) return -128;
    if (v > 127) return 127;
    return (int8_t)v;
}

static void jp_dcache_flush(uint32_t addr, uint32_t len)
{
    if (!addr || !len) return;
    uint32_t lo = addr & ~31u;
    uint32_t hi = (addr + len + 31u) & ~31u;
    ((void (*)(void *, uint32_t))GX9_JP_DCACHE_CLEANINV)((void *)(unsigned long)lo, hi - lo);
}

static void jp_patch_veneer_bl(uint32_t ven, uint32_t callsite, void *fn)
{
    uint32_t t = ((uint32_t)(unsigned long)fn) | 1u;
    uint8_t vbuf[8] = {
        0xdfu, 0xf8u, 0x00u, 0xf0u,
        (uint8_t)(t & 0xffu), (uint8_t)((t >> 8) & 0xffu),
        (uint8_t)((t >> 16) & 0xffu), (uint8_t)((t >> 24) & 0xffu)
    };
    p_code_patch(ven, vbuf, 8u);

    int32_t off = (int32_t)ven - (int32_t)(callsite + 4u);
    uint32_t s  = ((uint32_t)off >> 24) & 1u;
    uint32_t i1 = ((uint32_t)off >> 23) & 1u;
    uint32_t i2 = ((uint32_t)off >> 22) & 1u;
    uint16_t h1 = (uint16_t)(0xf000u | (s << 10) | (((uint32_t)off >> 12) & 0x3ffu));
    uint16_t h2 = (uint16_t)(0xd000u | (((~(i1 ^ s)) & 1u) << 13) |
                             (((~(i2 ^ s)) & 1u) << 11) | (((uint32_t)off >> 1) & 0x7ffu));
    uint8_t bbuf[4] = { (uint8_t)h1, (uint8_t)(h1 >> 8), (uint8_t)h2, (uint8_t)(h2 >> 8) };
    p_code_patch(callsite, bbuf, 4u);
}

static const char *gx9_active_look_label(void)
{
    static const char *const rcp_en[9] = {
        "LUMIX GX9",
        "FUJI CLASSIC NEG",
        "PORTRA WARM",
        "CINESTILL 800T",
        "FUJI PROVIA",
        "KODACHROME 64",
        "LEICA MONOCHROM",
        "CUSTOM RECIPE 1",
        "CUSTOM RECIPE 2",
    };
    if (gx9_recipe_idx > 0 && gx9_recipe_idx <= 8) {
        return rcp_en[gx9_recipe_idx];
    }
    if (cfg.look > 0) {
        const look *lk = look_get(cfg.look);
        if (lk && lk->name && lk->name[0]) return lk->name;
    }
    if (cfg.lut > 0 && cfg.lut <= n_luts && lut_name[cfg.lut - 1][0]) {
        return lut_name[cfg.lut - 1];
    }
    return "LUMIX GX9";
}

/* ---- EXIF Formatting (Zero-FPU, 1/3-stop APEX * 256 tables) ---- */
static void jp_format_exif(char *out, int max_len, int16_t av, int16_t tv, uint32_t iso, uint16_t focal_mm)
{
    static const char *const av_tab[] = {
        "1.0", "1.1", "1.2", "1.4", "1.6", "1.8", "2.0", "2.2", "2.5",
        "2.8", "3.2", "3.5", "4.0", "4.5", "5.0", "5.6", "6.3", "7.1",
        "8.0", "9.0", "10",  "11",  "13",  "14",  "16",  "18",  "20", "22"
    };
    static const char *const tv_pos_tab[] = {
        "1s", "1.3", "1.6", "1/2", "1/2.5", "1/3", "1/4", "1/5", "1/6",
        "1/8", "1/10", "1/13", "1/15", "1/20", "1/25", "1/30", "1/40", "1/50",
        "1/60", "1/80", "1/100", "1/125", "1/160", "1/200", "1/250", "1/320", "1/400",
        "1/500", "1/640", "1/800", "1/1000", "1/1250", "1/1600", "1/2000", "1/2500",
        "1/3200", "1/4000", "1/5000", "1/6400", "1/8000", "1/10000", "1/12800", "1/16000"
    };
    static const char *const tv_neg_tab[] = {
        "1s", "1.3s", "1.6s", "2s", "2.5s", "3.2s", "4s", "5s", "6s",
        "8s", "10s", "13s", "15s", "20s", "25s", "30s"
    };

    int av_idx = (av * 3 + 128) / 256;
    if (av_idx < 0) av_idx = 0;
    if (av_idx >= (int)(sizeof(av_tab) / sizeof(av_tab[0]))) {
        av_idx = (int)(sizeof(av_tab) / sizeof(av_tab[0])) - 1;
    }

    const char *tv_str;
    if (tv >= 0) {
        int ti = (tv * 3 + 128) / 256;
        if (ti >= (int)(sizeof(tv_pos_tab) / sizeof(tv_pos_tab[0]))) {
            ti = (int)(sizeof(tv_pos_tab) / sizeof(tv_pos_tab[0])) - 1;
        }
        tv_str = tv_pos_tab[ti];
    } else {
        int ti = ((-tv) * 3 + 128) / 256;
        if (ti >= (int)(sizeof(tv_neg_tab) / sizeof(tv_neg_tab[0]))) {
            ti = (int)(sizeof(tv_neg_tab) / sizeof(tv_neg_tab[0])) - 1;
        }
        tv_str = tv_neg_tab[ti];
    }

    if (iso < 50u) iso = 200u;
    if (focal_mm < 1u || focal_mm > 2000u) focal_mm = 20u;

    int pos = 0;
    #define JP_PUTC(ch) do { if (pos + 1 < max_len) out[pos++] = (ch); } while (0)
    #define JP_PUTS(s)  do { const char *p_ = (s); while (*p_) { JP_PUTC(*p_); p_++; } } while (0)
    #define JP_PUTU(v)  do { \
        char tmp_[12]; int n_ = 0; uint32_t u_ = (v); \
        if (u_ == 0u) tmp_[n_++] = '0'; \
        else { while (u_ > 0u && n_ < 11) { tmp_[n_++] = (char)('0' + (u_ % 10u)); u_ /= 10u; } } \
        while (n_ > 0) JP_PUTC(tmp_[--n_]); \
    } while (0)

    JP_PUTC('F');
    JP_PUTS(av_tab[av_idx]);
    JP_PUTS("  ");
    JP_PUTS(tv_str);
    if (tv >= 256) JP_PUTC('s');
    JP_PUTS("  ISO ");
    JP_PUTU(iso);
    JP_PUTS("  ");
    JP_PUTU((uint32_t)focal_mm);
    JP_PUTS("mm");
    out[pos] = '\0';

    #undef JP_PUTC
    #undef JP_PUTS
    #undef JP_PUTU
}

/* ---- Original 5x7 Geometric Sans-Serif Glyph Table ---- */
static void jp_glyph_5x7(char c, uint8_t rows[7])
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    for (int i = 0; i < 7; i++) rows[i] = 0;

    switch (c) {
    case '0': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x13; rows[3]=0x15; rows[4]=0x19; rows[5]=0x11; rows[6]=0x0E; break;
    case '1': rows[0]=0x04; rows[1]=0x0C; rows[2]=0x04; rows[3]=0x04; rows[4]=0x04; rows[5]=0x04; rows[6]=0x0E; break;
    case '2': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x01; rows[3]=0x06; rows[4]=0x08; rows[5]=0x10; rows[6]=0x1F; break;
    case '3': rows[0]=0x1F; rows[1]=0x02; rows[2]=0x04; rows[3]=0x06; rows[4]=0x01; rows[5]=0x11; rows[6]=0x0E; break;
    case '4': rows[0]=0x02; rows[1]=0x06; rows[2]=0x0A; rows[3]=0x12; rows[4]=0x1F; rows[5]=0x02; rows[6]=0x02; break;
    case '5': rows[0]=0x1F; rows[1]=0x10; rows[2]=0x1E; rows[3]=0x01; rows[4]=0x01; rows[5]=0x11; rows[6]=0x0E; break;
    case '6': rows[0]=0x06; rows[1]=0x08; rows[2]=0x10; rows[3]=0x1E; rows[4]=0x11; rows[5]=0x11; rows[6]=0x0E; break;
    case '7': rows[0]=0x1F; rows[1]=0x01; rows[2]=0x02; rows[3]=0x04; rows[4]=0x08; rows[5]=0x08; rows[6]=0x08; break;
    case '8': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x0E; rows[4]=0x11; rows[5]=0x11; rows[6]=0x0E; break;
    case '9': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x0F; rows[4]=0x01; rows[5]=0x02; rows[6]=0x0C; break;
    case 'A': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x1F; rows[4]=0x11; rows[5]=0x11; rows[6]=0x11; break;
    case 'B': rows[0]=0x1E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x1E; rows[4]=0x11; rows[5]=0x11; rows[6]=0x1E; break;
    case 'C': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x10; rows[3]=0x10; rows[4]=0x10; rows[5]=0x11; rows[6]=0x0E; break;
    case 'D': rows[0]=0x1C; rows[1]=0x12; rows[2]=0x11; rows[3]=0x11; rows[4]=0x11; rows[5]=0x12; rows[6]=0x1C; break;
    case 'E': rows[0]=0x1F; rows[1]=0x10; rows[2]=0x10; rows[3]=0x1E; rows[4]=0x10; rows[5]=0x10; rows[6]=0x1F; break;
    case 'F': rows[0]=0x1F; rows[1]=0x10; rows[2]=0x10; rows[3]=0x1E; rows[4]=0x10; rows[5]=0x10; rows[6]=0x10; break;
    case 'G': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x10; rows[3]=0x17; rows[4]=0x11; rows[5]=0x11; rows[6]=0x0F; break;
    case 'H': rows[0]=0x11; rows[1]=0x11; rows[2]=0x11; rows[3]=0x1F; rows[4]=0x11; rows[5]=0x11; rows[6]=0x11; break;
    case 'I': rows[0]=0x0E; rows[1]=0x04; rows[2]=0x04; rows[3]=0x04; rows[4]=0x04; rows[5]=0x04; rows[6]=0x0E; break;
    case 'J': rows[0]=0x07; rows[1]=0x02; rows[2]=0x02; rows[3]=0x02; rows[4]=0x02; rows[5]=0x12; rows[6]=0x0C; break;
    case 'K': rows[0]=0x11; rows[1]=0x12; rows[2]=0x14; rows[3]=0x18; rows[4]=0x14; rows[5]=0x12; rows[6]=0x11; break;
    case 'L': rows[0]=0x10; rows[1]=0x10; rows[2]=0x10; rows[3]=0x10; rows[4]=0x10; rows[5]=0x10; rows[6]=0x1F; break;
    case 'M': rows[0]=0x11; rows[1]=0x1B; rows[2]=0x15; rows[3]=0x15; rows[4]=0x11; rows[5]=0x11; rows[6]=0x11; break;
    case 'N': rows[0]=0x11; rows[1]=0x19; rows[2]=0x15; rows[3]=0x13; rows[4]=0x11; rows[5]=0x11; rows[6]=0x11; break;
    case 'O': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x11; rows[4]=0x11; rows[5]=0x11; rows[6]=0x0E; break;
    case 'P': rows[0]=0x1E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x1E; rows[4]=0x10; rows[5]=0x10; rows[6]=0x10; break;
    case 'Q': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x11; rows[4]=0x15; rows[5]=0x12; rows[6]=0x0D; break;
    case 'R': rows[0]=0x1E; rows[1]=0x11; rows[2]=0x11; rows[3]=0x1E; rows[4]=0x14; rows[5]=0x12; rows[6]=0x11; break;
    case 'S': rows[0]=0x0F; rows[1]=0x10; rows[2]=0x10; rows[3]=0x0E; rows[4]=0x01; rows[5]=0x01; rows[6]=0x1E; break;
    case 'T': rows[0]=0x1F; rows[1]=0x04; rows[2]=0x04; rows[3]=0x04; rows[4]=0x04; rows[5]=0x04; rows[6]=0x04; break;
    case 'U': rows[0]=0x11; rows[1]=0x11; rows[2]=0x11; rows[3]=0x11; rows[4]=0x11; rows[5]=0x11; rows[6]=0x0E; break;
    case 'V': rows[0]=0x11; rows[1]=0x11; rows[2]=0x11; rows[3]=0x11; rows[4]=0x11; rows[5]=0x0A; rows[6]=0x04; break;
    case 'W': rows[0]=0x11; rows[1]=0x11; rows[2]=0x11; rows[3]=0x15; rows[4]=0x15; rows[5]=0x1B; rows[6]=0x11; break;
    case 'X': rows[0]=0x11; rows[1]=0x11; rows[2]=0x0A; rows[3]=0x04; rows[4]=0x0A; rows[5]=0x11; rows[6]=0x11; break;
    case 'Y': rows[0]=0x11; rows[1]=0x11; rows[2]=0x0A; rows[3]=0x04; rows[4]=0x04; rows[5]=0x04; rows[6]=0x04; break;
    case 'Z': rows[0]=0x1F; rows[1]=0x01; rows[2]=0x02; rows[3]=0x04; rows[4]=0x08; rows[5]=0x10; rows[6]=0x1F; break;
    case '.': rows[5]=0x0C; rows[6]=0x0C; break;
    case ',': rows[4]=0x04; rows[5]=0x04; rows[6]=0x08; break;
    case ':': rows[1]=0x0C; rows[2]=0x0C; rows[4]=0x0C; rows[5]=0x0C; break;
    case '/': rows[0]=0x01; rows[1]=0x02; rows[2]=0x02; rows[3]=0x04; rows[4]=0x08; rows[5]=0x08; rows[6]=0x10; break;
    case '-': rows[3]=0x1F; break;
    case '+': rows[1]=0x04; rows[2]=0x04; rows[3]=0x1F; rows[4]=0x04; rows[5]=0x04; break;
    case '(': rows[0]=0x02; rows[1]=0x04; rows[2]=0x08; rows[3]=0x08; rows[4]=0x08; rows[5]=0x04; rows[6]=0x02; break;
    case ')': rows[0]=0x08; rows[1]=0x04; rows[2]=0x02; rows[3]=0x02; rows[4]=0x02; rows[5]=0x04; rows[6]=0x08; break;
    case '_': rows[6]=0x1F; break;
    default:  break;
    }
}

/* Plot an alpha-blended pixel into YUV422/YUV420 band buffer */
static inline void jp_blend_yuv_px(uint8_t *dy, int8_t *dc, uint32_t y_stride, uint32_t c_stride,
                                   int fmt_420, int x, int ly, int w, int h,
                                   uint8_t fg_y, int8_t fg_cb, int8_t fg_cr, uint8_t alpha)
{
    if (x < 0 || x >= w || ly < 0 || ly >= h || alpha == 0u) return;
    uint8_t *py = dy + (uint32_t)ly * y_stride + (uint32_t)x;
    uint32_t inv = 255u - (uint32_t)alpha;
    *py = (uint8_t)(((uint32_t)(*py) * inv + (uint32_t)fg_y * (uint32_t)alpha) / 255u);
    if ((x & 1) == 0 && (!fmt_420 || (ly & 1) == 0)) {
        int cy = fmt_420 ? (ly >> 1) : ly;
        int8_t *pc = dc + (uint32_t)cy * c_stride + (uint32_t)x;
        pc[0] = (int8_t)(((int32_t)pc[0] * (int32_t)inv + (int32_t)fg_cb * (int32_t)alpha) / 255);
        pc[1] = (int8_t)(((int32_t)pc[1] * (int32_t)inv + (int32_t)fg_cr * (int32_t)alpha) / 255);
    }
}

/* Draw oriented text string in YUV band with 2x2 smooth edge anti-aliasing */
static void jp_draw_text_yuv(uint8_t *dy, int8_t *dc, uint32_t y_stride, uint32_t c_stride,
                             int fmt_420, int w, int band_h, int cur_y, uint8_t orient,
                             int vx, int vy, const char *str, int scale,
                             uint8_t fg_y, int8_t fg_cb, int8_t fg_cr, uint8_t alpha, int shadow)
{
    if (!str || scale < 1) return;
    int adv = 6 * scale;
    for (int i = 0; str[i]; i++) {
        uint8_t rows[7];
        jp_glyph_5x7(str[i], rows);
        int gx0 = vx + i * adv;
        for (int gy = 0; gy < 7 * scale; gy++) {
            int sy = gy / scale;
            int fy = (gy % scale);
            uint8_t r_cur = rows[sy];
            uint8_t r_nxt = (sy + 1 < 7) ? rows[sy + 1] : 0;
            for (int gx = 0; gx < 5 * scale; gx++) {
                int sx = gx / scale;
                int fx = (gx % scale);
                int bit00 = (r_cur >> (4 - sx)) & 1;
                int cov = bit00 ? 255 : 0;
                if (scale >= 2 && !bit00) {
                    int bit10 = (sx + 1 < 5) ? ((r_cur >> (3 - sx)) & 1) : 0;
                    int bit01 = (r_nxt >> (4 - sx)) & 1;
                    if (bit10 && fx * 2 >= scale) cov += 96;
                    if (bit01 && fy * 2 >= scale) cov += 96;
                }
                if (cov == 0) continue;
                uint8_t a = (uint8_t)((cov * (int)alpha) / 255);
                int px, py;
                int uvx = gx0 + gx;
                int uvy = vy + gy;
                if (orient == 1u) {
                    /* Portrait CW: visual (uvx, uvy) -> sensor (uvy, full_h-1-uvx) */
                    px = uvy;
                    py = (int)g_jp_full_h - 1 - uvx;
                } else if (orient == 2u) {
                    /* Portrait CCW: visual (uvx, uvy) -> sensor (w-1-uvy, uvx) */
                    px = w - 1 - uvy;
                    py = uvx;
                } else {
                    px = uvx;
                    py = uvy;
                }
                if (shadow) {
                    jp_blend_yuv_px(dy, dc, y_stride, c_stride, fmt_420,
                                    px + 1, (py + 1) - cur_y, w, band_h, 12, 0, 0, (uint8_t)(a >> 1));
                }
                jp_blend_yuv_px(dy, dc, y_stride, c_stride, fmt_420,
                                px, py - cur_y, w, band_h, fg_y, fg_cb, fg_cr, a);
            }
        }
    }
}

/* Draw geometric M43/LUMIX crest in YUV band */
static void jp_draw_crest_yuv(uint8_t *dy, int8_t *dc, uint32_t y_stride, uint32_t c_stride,
                              int fmt_420, int w, int band_h, int cur_y, uint8_t orient,
                              int vcx, int vcy, int rad, uint8_t fg_y, int8_t fg_cb, int8_t fg_cr)
{
    int r2_out = rad * rad;
    int r2_in  = (rad - (rad / 4 + 1)) * (rad - (rad / 4 + 1));
    int r2_dot = (rad / 3) * (rad / 3);
    for (int dyi = -rad; dyi <= rad; dyi++) {
        for (int dxi = -rad; dxi <= rad; dxi++) {
            int d2 = dxi * dxi + dyi * dyi;
            uint8_t py_c = fg_y;
            int8_t  pcb  = fg_cb, pcr = fg_cr;
            uint8_t a = 0;
            if (d2 <= r2_out && d2 >= r2_in) {
                a = 235;
            } else if (d2 <= r2_dot) {
                /* Warm crimson M43 lens dot */
                py_c = 82; pcb = -24; pcr = 98;
                a = 250;
            }
            if (!a) continue;
            int uvx = vcx + dxi;
            int uvy = vcy + dyi;
            int px, py;
            if (orient == 1u) {
                px = uvy; py = (int)g_jp_full_h - 1 - uvx;
            } else if (orient == 2u) {
                px = w - 1 - uvy; py = uvx;
            } else {
                px = uvx; py = uvy;
            }
            jp_blend_yuv_px(dy, dc, y_stride, c_stride, fmt_420,
                            px, py - cur_y, w, band_h, py_c, pcb, pcr, a);
        }
    }
}

/* ---- Halation (Integer 1/8-res separable box/tent bloom, rolling ring) ---- */
#define JP_HAL_MAX_DW 768
static uint16_t g_hal_hbuf[JP_HAL_MAX_DW];
static uint16_t g_hal_ring[17][JP_HAL_MAX_DW];

static void jp_apply_halation_yuv(uint8_t *dy, int8_t *dc, uint32_t y_stride, uint32_t c_stride,
                                  int fmt_420, int w, int band_h,
                                  int ix0, int iy0, int iw, int ih, int level)
{
    int thr = 228 - level * 12; /* 1->216, 2->204, 3->192 */
    int gain_num = level * 3 + 2; /* 1->5, 2->8, 3->11 */
    int dw = (iw + 7) >> 3;
    int dh = (ih + 7) >> 3;
    if (dw <= 2 || dh <= 2) return;
    if (dw > JP_HAL_MAX_DW) dw = JP_HAL_MAX_DW;

    int rad = (dw / 64) + 1;
    if (rad > 6) rad = 6;
    int kwin = 2 * rad + 1;
    int ring_n = kwin;
    if (ring_n > 17) ring_n = 17;

    for (int r = 0; r < ring_n; r++) {
        for (int x = 0; x < dw; x++) g_hal_ring[r][x] = 0;
    }

    /* Pass 1: Sample highlight energy at 1/8 resolution with fast 8-px block skip */
    for (int by = 0; by < dh + rad; by++) {
        if (by < dh) {
            int sy0 = iy0 + (by << 3);
            int sy1 = sy0 + 8;
            if (sy1 > iy0 + ih) sy1 = iy0 + ih;
            if (sy1 > band_h) sy1 = band_h;
            for (int bx = 0; bx < dw; bx++) {
                int sx0 = ix0 + (bx << 3);
                uint32_t acc = 0;
                for (int sy = sy0; sy < sy1; sy += 2) {
                    const uint8_t *row = dy + (uint32_t)sy * y_stride + (uint32_t)sx0;
                    for (int k = 0; k < 8 && (sx0 + k) < ix0 + iw; k += 2) {
                        int yv = (int)row[k];
                        if (yv > thr) acc += (uint32_t)(yv - thr);
                    }
                }
                g_hal_hbuf[bx] = (uint16_t)(acc >> 2);
            }
            /* Horizontal box blur into ring slot */
            int slot = by % ring_n;
            uint32_t run = 0;
            for (int x = 0; x < rad && x < dw; x++) run += g_hal_hbuf[x];
            for (int x = 0; x < dw; x++) {
                if (x + rad < dw) run += g_hal_hbuf[x + rad];
                if (x - rad - 1 >= 0) run -= g_hal_hbuf[x - rad - 1];
                g_hal_ring[slot][x] = (uint16_t)(run / (uint32_t)kwin);
            }
        }

        int out_by = by - rad;
        if (out_by < 0 || out_by >= dh) continue;

        int py0 = iy0 + (out_by << 3);
        int py1 = py0 + 8;
        if (py1 > iy0 + ih) py1 = iy0 + ih;
        if (py1 > band_h) py1 = band_h;

        for (int bx = 0; bx < dw; bx++) {
            uint32_t vsum = 0;
            int cnt = 0;
            for (int ky = -rad; ky <= rad; ky++) {
                int rby = out_by + ky;
                if (rby >= 0 && rby < dh) {
                    vsum += g_hal_ring[rby % ring_n][bx];
                    cnt++;
                }
            }
            int glow = cnt ? (int)((vsum / (uint32_t)cnt) * (uint32_t)gain_num / 4u) : 0;
            if (glow <= 1) continue;
            if (glow > 140) glow = 140;

            int px0 = ix0 + (bx << 3);
            int px1 = px0 + 8;
            if (px1 > ix0 + iw) px1 = ix0 + iw;

            int add_y  = glow >> 3;
            int add_cr = (glow * 3) >> 2;
            int sub_cb = glow >> 2;

            for (int py = py0; py < py1; py++) {
                uint8_t *prow = dy + (uint32_t)py * y_stride;
                for (int px = px0; px < px1; px++) {
                    prow[px] = jp_clamp_u8((int32_t)prow[px] + add_y);
                }
                if (!fmt_420 || (py & 1) == 0) {
                    int cy = fmt_420 ? (py >> 1) : py;
                    int8_t *crow = dc + (uint32_t)cy * c_stride;
                    for (int px = (px0 & ~1); px < px1; px += 2) {
                        crow[px]     = jp_clamp_s8((int32_t)crow[px]     - sub_cb);
                        crow[px + 1] = jp_clamp_s8((int32_t)crow[px + 1] + add_cr);
                    }
                }
            }
        }
    }
}

/* ---- Inner-Photo Fast Strip Grain (only when kind=2 replaced kind=9) ---- */
static void jp_apply_inner_grain(uint8_t *dy, uint32_t y_stride,
                                 int ix0, int iy0, int iw, int ih, int lv)
{
    if (lv <= 0) return;
    int amp = (lv == 1) ? 7 : (lv == 2) ? 12 : 18;
    uint32_t rng = 0x9E3779B9u ^ ((uint32_t)iy0 << 16) ^ (uint32_t)iw;
    for (int y = iy0; y < iy0 + ih; y++) {
        uint8_t *row = dy + (uint32_t)y * y_stride;
        for (int x = ix0; x < ix0 + iw; x++) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            int n = (int)((rng & 0xffu) + ((rng >> 8) & 0xffu)) - 255;
            int yv = (int)row[x];
            /* Midtone weighting */
            int w_mid = 256 - (((yv - 128) * (yv - 128)) >> 6);
            if (w_mid < 64) w_mid = 64;
            int delta = (n * amp * w_mid) >> 16;
            row[x] = jp_clamp_u8(yv + delta);
        }
    }
}

/* ---- Firmware Hooks ---- */
uint32_t gx9_is_effect_needed_hook(uint8_t *req)
{
    if (req) {
        uint32_t iso = *(const volatile uint32_t *)(req + 0x8Cu);
        if (iso < 50u || iso > 102400u) iso = GX9_CUR_ISO;
        g_jp_iso = iso;

        uint32_t fl100 = *(const volatile uint32_t *)(req + 0x11Cu);
        if (fl100 >= 100u && fl100 <= 200000u) {
            g_jp_focal_mm = (uint16_t)(fl100 / 100u);
        } else {
            uint32_t lens_ptr = *(const volatile uint32_t *)0x06291CD8u;
            if (lens_ptr >= 0x03000000u && lens_ptr < 0x20000000u) {
                uint16_t mm = *(const volatile uint16_t *)(lens_ptr + 8u);
                if (mm >= 1u && mm <= 2000u) g_jp_focal_mm = mm;
            }
        }

        int16_t tv = *(const volatile int16_t *)(0x05F7DB14u + 0x10u);
        int16_t av = *(const volatile int16_t *)(0x05F7DB14u + 0x18u);
        g_jp_tv = (tv != 0) ? tv : GX9_TV_CUR;
        g_jp_av = (av != 0) ? av : GX9_AV_CUR;

        int16_t acc_rec[16];
        memset(acc_rec, 0, sizeof(acc_rec));
        if (*(const volatile uint16_t *)0x04030EDCu == 0x497Du) {
            ((void (*)(void *))0x04030EDDu)(acc_rec);
            uint8_t is_p = ((const uint8_t *)acc_rec)[0];
            int16_t roll10 = acc_rec[2];
            if (is_p || roll10 > 550 || roll10 < -550) {
                g_jp_orient = (roll10 >= 0) ? 1u : 2u;
            } else {
                g_jp_orient = 0u;
            }
        } else {
            uint8_t is_p = *(const volatile uint8_t *)0x062E7CACu;
            int16_t roll10 = *(const volatile int16_t *)(0x062E7CACu + 4u);
            g_jp_orient = is_p ? ((roll10 >= 0) ? 1u : 2u) : 0u;
        }

        if (gx9_jpeg_post_active() &&
            *(volatile uint32_t *)(req + 0x158u) == 0u &&
            *(volatile uint32_t *)(req + 0x23Cu) == 0u) {
            *(volatile uint32_t *)(req + 0x158u) = 2u;
            *(volatile uint32_t *)(req + 0x15Cu) = 1u;
            *(volatile uint32_t *)(req + 0x160u) = 0u;
            g_post_armed = 1u;
        }
    }
    return ((uint32_t (*)(uint8_t *))0x040FC72Du)(req);
}

int gx9_blur_skip_hook(void *a, void *b, void *c, void *d)
{
    if (g_post_armed && gx9_jpeg_post_active()) return 0;
    return ((int (*)(void *, void *, void *, void *))0x0403BD71u)(a, b, c, d);
}

int gx9_jpeg_blend_hook(uint32_t *rq)
{
    if (!rq || !g_post_armed || !gx9_jpeg_post_active()) {
        return ((int (*)(uint32_t *))0x0403BAEFu)(rq);
    }

    uint32_t fmt = rq[0];
    int w        = (int)rq[1];
    int h        = (int)rq[2];
    uint32_t stride = rq[10];
    if (fmt == 2u) {
        stride <<= 1;
        fmt = 0u;
    }
    int fmt_420  = (fmt == 1u) ? 1 : 0;
    int is_thumb = (rq[19] != 0u) ? 1 : 0;

    uint8_t *src_y = jp_cpu_ptr(rq[5]);
    int8_t  *src_c = (int8_t  *)jp_cpu_ptr(rq[6]);
    uint8_t *dst_y = jp_cpu_ptr(rq[12]);
    int8_t  *dst_c = (int8_t  *)jp_cpu_ptr(rq[13]);

    if (w <= 0 || h <= 0 || w > 6000 || stride < (uint32_t)w ||
        !src_y || !src_c || !dst_y || !dst_c) {
        return ((int (*)(uint32_t *))0x0403BAEFu)(rq);
    }

    uint32_t ys = stride;
    uint32_t cs = stride;
    uint32_t ay = (uint32_t)(unsigned long)src_y;
    uint32_t ac = (uint32_t)(unsigned long)src_c;
    uint32_t dy = (uint32_t)(unsigned long)dst_y;
    uint32_t dc = (uint32_t)(unsigned long)dst_c;

    uint32_t y_bytes = ys * (uint32_t)h;
    uint32_t c_bytes = cs * (uint32_t)(fmt_420 ? ((h + 1) >> 1) : h);
    jp_dcache_flush(ay, y_bytes);
    jp_dcache_flush(ac, c_bytes);
    jp_dcache_flush(dy, y_bytes);
    jp_dcache_flush(dc, c_bytes);

    /* Detect 20MP 2-band height & full_req on stack */
    uint32_t now_ms = p_ticks();
    uint32_t full_h = (uint32_t)h;
    const uint8_t *full_y = (const uint8_t *)0;
    const int8_t  *full_c = (const int8_t  *)0;
    uint32_t full_s = stride;
    if (!is_thumb) {
        for (int off = 4; off <= 200; off++) {
            const uint32_t *p = rq - off;
            if (p[1] == (uint32_t)w && p[2] >= (uint32_t)h && p[2] <= 5000u &&
                (p[2] * 4u >= (uint32_t)w * 2u) && (p[2] * 2u <= (uint32_t)w * 3u)) {
                full_h = p[2];
                const uint8_t *fy = jp_cpu_ptr(p[5]);
                const int8_t  *fc = (const int8_t *)jp_cpu_ptr(p[6]);
                uint32_t fs = (p[0] == 2u) ? (p[10] << 1) : p[10];
                if (fy && fc && fs >= (uint32_t)w && fs <= 8192u) {
                    full_y = fy;
                    full_c = fc;
                    full_s = fs;
                }
                break;
            }
        }
    }
    if ((uint32_t)w != g_jp_last_w || (now_ms - g_jp_last_tick) > 8000u || g_jp_band_y >= full_h) {
        g_jp_band_y = 0;
        g_jp_last_w = (uint32_t)w;
    }
    uint32_t cur_y = is_thumb ? 0u : g_jp_band_y;
    g_jp_full_h = full_h;

    int wm = gx9_watermark;
    uint8_t orient = g_jp_orient;

    /* Inner photo rectangle in full-image coordinates */
    int ix0 = 0, iy0 = 0, iw = w, ih = (int)full_h;
    int bar_h = 0, pad_side = 0;

    if (wm >= 1 && wm <= 3) {
        int mdim = (w < (int)full_h) ? w : (int)full_h;
        pad_side = (mdim / 36) & ~1;
        if (pad_side < 2) pad_side = 2;
        bar_h = (mdim / 10) & ~1;
        if (bar_h < 16) bar_h = 16;

        uint8_t bg_y = (wm == 3) ? 18u : 248u;

        if (orient == 1u || orient == 2u) {
            int max_iw = w - pad_side - bar_h;
            int max_ih = (int)full_h - 2 * pad_side;
            if (w * max_ih <= (int)full_h * max_iw) {
                ih = max_ih & ~1;
                iw = ((w * ih) / (int)full_h) & ~1;
            } else {
                iw = max_iw & ~1;
                ih = (((int)full_h * iw) / w) & ~1;
            }
            iy0 = (((int)full_h - ih) / 2) & ~1;
            ix0 = (orient == 1u)
                ? (bar_h + (((w - bar_h - iw) / 2) & ~1))
                : (((w - bar_h - iw) / 2) & ~1);
        } else {
            int max_iw = w - 2 * pad_side;
            int max_ih = (int)full_h - pad_side - bar_h;
            if (w * max_ih <= (int)full_h * max_iw) {
                ih = max_ih & ~1;
                iw = ((w * ih) / (int)full_h) & ~1;
            } else {
                iw = max_iw & ~1;
                ih = (((int)full_h * iw) / w) & ~1;
            }
            ix0 = ((w - iw) / 2) & ~1;
            iy0 = pad_side;
        }

        int use_full = (!is_thumb && cur_y == 0u && full_h > (uint32_t)h &&
                        full_y && full_c && dst_y != src_y) ? 1 : 0;
        if (use_full) {
            uint32_t fy_bytes = full_h * full_s;
            uint32_t fc_bytes = (fmt_420 ? ((full_h + 1u) >> 1) : full_h) * full_s;
            jp_dcache_flush((uint32_t)(unsigned long)full_y, fy_bytes);
            jp_dcache_flush((uint32_t)(unsigned long)full_c, fc_bytes);
        }

        /* Step 1: Zero-Crop downscale into inner rect + neutral border fill */
        for (int ly = 0; ly < h; ly++) {
            int gy = (int)cur_y + ly;
            uint8_t *dy_row = dst_y + (uint32_t)ly * ys;
            int do_c = (!fmt_420 || (ly & 1) == 0);
            int8_t  *dc_row = do_c ? (dst_c + (uint32_t)(fmt_420 ? (ly >> 1) : ly) * cs) : NULL;

            if (gy < iy0 || gy >= iy0 + ih) {
                for (int x = 0; x < w; x++) dy_row[x] = bg_y;
                if (dc_row) {
                    for (int x = 0; x < w; x += 2) { dc_row[x] = 0; dc_row[x + 1] = 0; }
                }
                continue;
            }

            int sy_full = ((gy - iy0) * (int)full_h) / ih;
            if (sy_full < 0) sy_full = 0;
            if (sy_full >= (int)full_h) sy_full = (int)full_h - 1;
            const uint8_t *sy_row;
            const int8_t  *sc_row;
            if (use_full) {
                sy_row = full_y + (uint32_t)sy_full * full_s;
                sc_row = full_c + (uint32_t)(fmt_420 ? (sy_full >> 1) : sy_full) * full_s;
            } else {
                int sy_loc = sy_full - (int)cur_y;
                if (sy_loc < 0) sy_loc = 0;
                if (sy_loc >= h) sy_loc = h - 1;
                sy_row = src_y + (uint32_t)sy_loc * ys;
                sc_row = src_c + (uint32_t)(fmt_420 ? (sy_loc >> 1) : sy_loc) * cs;
            }

            for (int x = 0; x < ix0; x++) dy_row[x] = bg_y;
            for (int x = ix0; x < ix0 + iw; x++) {
                int sx = ((x - ix0) * w) / iw;
                dy_row[x] = sy_row[sx];
            }
            for (int x = ix0 + iw; x < w; x++) dy_row[x] = bg_y;

            if (dc_row) {
                for (int x = 0; x < ix0; x += 2) { dc_row[x] = 0; dc_row[x + 1] = 0; }
                for (int x = ix0; x < ix0 + iw; x += 2) {
                    int sx = (((x - ix0) * w) / iw) & ~1;
                    dc_row[x]     = sc_row[sx];
                    dc_row[x + 1] = sc_row[sx + 1];
                }
                for (int x = (ix0 + iw) & ~1; x < w; x += 2) { dc_row[x] = 0; dc_row[x + 1] = 0; }
            }
        }
    } else {
        /* No border: copy src -> dst */
        for (int ly = 0; ly < h; ly++) {
            memcpy(dst_y + (uint32_t)ly * ys, src_y + (uint32_t)ly * ys, (size_t)w);
            if (!fmt_420 || (ly & 1) == 0) {
                int cy = fmt_420 ? (ly >> 1) : ly;
                memcpy(dst_c + (uint32_t)cy * cs, src_c + (uint32_t)cy * cs, (size_t)w);
            }
        }
    }

    /* Clip inner rect to current band */
    int b_iy0 = iy0 - (int)cur_y;
    int b_iy1 = (iy0 + ih) - (int)cur_y;
    if (b_iy0 < 0) b_iy0 = 0;
    if (b_iy1 > h) b_iy1 = h;
    int b_ih = b_iy1 - b_iy0;

    /* Step 2: CineStill Red-Orange Halation */
    if (!is_thumb && gx9_halation > 0 && b_ih > 4) {
        jp_apply_halation_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h,
                              ix0, b_iy0, iw, b_ih, gx9_halation);
    }

    /* Step 3: Inner-Photo Fast Strip Grain */
    if (!is_thumb && b_ih > 0) {
        int glv = gx9_effective_grain_level(feat_grain_level());
        if (glv > 0) {
            jp_apply_inner_grain(dst_y, ys, ix0, b_iy0, iw, b_ih, glv);
        }
    }

    /* Step 4: Anti-Aliased EXIF + M43 Crest Watermark */
    if (wm > 0) {
        char exif[64];
        jp_format_exif(exif, sizeof(exif), g_jp_av, g_jp_tv, g_jp_iso, g_jp_focal_mm);
        const char *look_str = gx9_active_look_label();

        int vw = (orient == 1u || orient == 2u) ? (int)full_h : w;
        int vh = (orient == 1u || orient == 2u) ? w : (int)full_h;
        int mdim = (vw < vh) ? vw : vh;
        int scale = mdim / 320;
        if (scale < 1) scale = 1;
        if (scale > 12) scale = 12;

        uint8_t fg_y  = (wm == 3 || wm == 4) ? 242u : 28u;
        uint8_t sub_y = (wm == 3 || wm == 4) ? 185u : 95u;
        int shadow = (wm == 4) ? 1 : 0;

        int look_len = 0; while (look_str[look_len]) look_len++;
        int exif_len = 0; while (exif[exif_len]) exif_len++;

        if (wm == 4) {
            int tx = mdim / 24;
            int ty = vh - (mdim / 24) - 16 * scale;
            jp_draw_crest_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                              tx + 4 * scale, ty + 4 * scale, 4 * scale, fg_y, 0, 0);
            jp_draw_text_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                             tx + 11 * scale, ty, look_str, scale, fg_y, 0, 0, 240, shadow);
            jp_draw_text_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                             tx + 11 * scale, ty + 9 * scale, exif, scale, sub_y, 0, 0, 225, shadow);
        } else if (wm == 2) {
            /* Hasselblad Centered */
            int bar_top = vh - bar_h;
            int cy1 = bar_top + (bar_h / 2) - 8 * scale;
            int cy2 = bar_top + (bar_h / 2) + 2 * scale;
            int w1 = look_len * 6 * scale;
            int w2 = exif_len * 6 * scale;
            jp_draw_crest_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                              (vw - w1) / 2 - 7 * scale, cy1 + 3 * scale, 4 * scale, fg_y, 0, 0);
            jp_draw_text_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                             (vw - w1) / 2, cy1, look_str, scale, fg_y, 0, 0, 245, 0);
            jp_draw_text_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                             (vw - w2) / 2, cy2, exif, scale, sub_y, 0, 0, 230, 0);
        } else {
            /* 1=Fuji White, 3=Classic Black */
            int bar_top = vh - bar_h;
            int ty = bar_top + (bar_h - 7 * scale) / 2;
            int lx = pad_side + 12 * scale;
            int rx = vw - pad_side - exif_len * 6 * scale;
            jp_draw_crest_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                              pad_side + 5 * scale, ty + 3 * scale, 4 * scale, fg_y, 0, 0);
            jp_draw_text_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                             lx, ty, look_str, scale, fg_y, 0, 0, 245, 0);
            jp_draw_text_yuv(dst_y, dst_c, ys, cs, fmt_420, w, h, (int)cur_y, orient,
                             rx, ty, exif, scale, sub_y, 0, 0, 235, 0);
        }
    }

    if (!is_thumb) {
        g_jp_band_y += (uint32_t)h;
        if (g_jp_band_y >= full_h) {
            g_jp_band_y = 0;
        }
        g_jp_last_tick = p_ticks();
    }

    jp_dcache_flush(dy, y_bytes);
    jp_dcache_flush(dc, c_bytes);
    return 1;
}

void gx9_jpeg_post_sync(void)
{
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (io->magic == NOVA_IO_MAGIC) {
        /* QEMU virtual camera uses host-side pvc02v_jpeg_post.inc */
        return;
    }

    int want = gx9_jpeg_post_active();
    if (want && !g_jp_hooked) {
        for (int i = 0; i < 6; i++) {
            if (memcmp((const void *)g_jp_iseff_sites[i].addr, g_jp_iseff_sites[i].orig, 4u) == 0) {
                jp_patch_veneer_bl(GX9_JP_VEN_IS_EFF, g_jp_iseff_sites[i].addr, (void *)gx9_is_effect_needed_hook);
            }
        }
        for (int i = 0; i < 4; i++) {
            if (memcmp((const void *)g_jp_blur_sites[i].addr, g_jp_blur_sites[i].orig, 4u) == 0) {
                jp_patch_veneer_bl(GX9_JP_VEN_BLUR, g_jp_blur_sites[i].addr, (void *)gx9_blur_skip_hook);
            }
        }
        if (memcmp((const void *)g_jp_blend_site.addr, g_jp_blend_site.orig, 4u) == 0) {
            jp_patch_veneer_bl(GX9_JP_VEN_BLEND, g_jp_blend_site.addr, (void *)gx9_jpeg_blend_hook);
        }
        g_jp_hooked = 1u;
    } else if (!want && g_jp_hooked) {
        for (int i = 0; i < 6; i++) {
            p_code_patch(g_jp_iseff_sites[i].addr, g_jp_iseff_sites[i].orig, 4u);
        }
        for (int i = 0; i < 4; i++) {
            p_code_patch(g_jp_blur_sites[i].addr, g_jp_blur_sites[i].orig, 4u);
        }
        p_code_patch(g_jp_blend_site.addr, g_jp_blend_site.orig, 4u);
        g_jp_hooked = 0u;
        g_post_armed = 0u;
    }
}

#endif /* GX9_JPEG_POST_INC */
