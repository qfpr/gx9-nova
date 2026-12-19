/*
 * QEMU Virtual Camera (pvc02v) Direct-Out JPEG Post-Processing (Clean-Room)
 *   - CineStill-style Red-Orange Halation (XRGB8888)
 *   - Zero-Crop 4-Style Gallery Frame & M43 EXIF Watermark
 *
 * Included by vcam/pvc02v_capture.inc right before pvc02v_codec_stream_encode_kick().
 */

#ifndef PVC02V_JPEG_POST_INC
#define PVC02V_JPEG_POST_INC

#define PVC02V_NLUT_MBOX_OFF      0x01510000u
#define PVC02V_NLUT_MAGIC         0x54554C4Eu /* "NLUT" */
#define PVC02V_NLUT_POST_EXT_OFF  0x8ECu      /* 2284 = sizeof(nova_isp_mbox_t) */

typedef struct __attribute__((packed)) {
    uint8_t  halation;
    uint8_t  watermark;
    uint16_t focal_mm;
    char     look_label[32];
} pvc02v_jpeg_post_ext_t;

static inline uint8_t pvc_jp_clamp8(int32_t v)
{
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint8_t)v;
}

static void pvc_jp_format_exif(char *out, int max_len, int16_t av, int16_t tv, uint32_t iso, uint16_t focal_mm)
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

    snprintf(out, (size_t)max_len, "F%s  %s%s  ISO %u  %umm",
             av_tab[av_idx], tv_str, (tv >= 256) ? "s" : "",
             (unsigned)iso, (unsigned)focal_mm);
}

static void pvc_jp_glyph_5x7(char c, uint8_t rows[7])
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

static inline void pvc_jp_blend_xrgb(uint32_t *xrgb, int w, int h, int x, int y,
                                     uint32_t fg, uint8_t alpha)
{
    if (x < 0 || x >= w || y < 0 || y >= h || alpha == 0u) return;
    uint32_t bg = xrgb[(size_t)y * (size_t)w + (size_t)x];
    uint32_t inv = 255u - (uint32_t)alpha;
    uint32_t r = (((bg >> 16) & 0xFFu) * inv + ((fg >> 16) & 0xFFu) * (uint32_t)alpha) / 255u;
    uint32_t g = (((bg >> 8)  & 0xFFu) * inv + ((fg >> 8)  & 0xFFu) * (uint32_t)alpha) / 255u;
    uint32_t b = (( bg        & 0xFFu) * inv + ( fg        & 0xFFu) * (uint32_t)alpha) / 255u;
    xrgb[(size_t)y * (size_t)w + (size_t)x] = 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void pvc_jp_draw_text(uint32_t *xrgb, int w, int h, int vx, int vy,
                             const char *str, int scale, uint32_t fg, uint8_t alpha, int shadow)
{
    if (!str || scale < 1) return;
    int adv = 6 * scale;
    for (int i = 0; str[i]; i++) {
        uint8_t rows[7];
        pvc_jp_glyph_5x7(str[i], rows);
        int gx0 = vx + i * adv;
        for (int gy = 0; gy < 7 * scale; gy++) {
            int sy = gy / scale;
            int fy = gy % scale;
            uint8_t r_cur = rows[sy];
            uint8_t r_nxt = (sy + 1 < 7) ? rows[sy + 1] : 0;
            for (int gx = 0; gx < 5 * scale; gx++) {
                int sx = gx / scale;
                int fx = gx % scale;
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
                if (shadow) {
                    pvc_jp_blend_xrgb(xrgb, w, h, gx0 + gx + 1, vy + gy + 1, 0xFF0A0A0Cu, (uint8_t)(a >> 1));
                }
                pvc_jp_blend_xrgb(xrgb, w, h, gx0 + gx, vy + gy, fg, a);
            }
        }
    }
}

static void pvc_jp_draw_crest(uint32_t *xrgb, int w, int h, int vcx, int vcy, int rad, uint32_t fg)
{
    int r2_out = rad * rad;
    int r2_in  = (rad - (rad / 4 + 1)) * (rad - (rad / 4 + 1));
    int r2_dot = (rad / 3) * (rad / 3);
    for (int dy = -rad; dy <= rad; dy++) {
        for (int dx = -rad; dx <= rad; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r2_out && d2 >= r2_in) {
                pvc_jp_blend_xrgb(xrgb, w, h, vcx + dx, vcy + dy, fg, 235);
            } else if (d2 <= r2_dot) {
                pvc_jp_blend_xrgb(xrgb, w, h, vcx + dx, vcy + dy, 0xFFD9382Cu, 250);
            }
        }
    }
}

static void pvc_jp_apply_halation_xrgb(uint32_t *xrgb, int w, int ix0, int iy0, int iw, int ih, int level)
{
    int thr = 228 - level * 12;
    int gain_num = level * 3 + 2;
    int dw = (iw + 7) >> 3;
    int dh = (ih + 7) >> 3;
    if (dw <= 2 || dh <= 2) return;

    int rad = (dw / 64) + 1;
    if (rad > 6) rad = 6;
    int kwin = 2 * rad + 1;

    uint16_t *hbuf = g_malloc((size_t)dw * sizeof(uint16_t));
    uint16_t *ring = g_malloc((size_t)kwin * (size_t)dw * sizeof(uint16_t));
    memset(ring, 0, (size_t)kwin * (size_t)dw * sizeof(uint16_t));

    for (int by = 0; by < dh + rad; by++) {
        if (by < dh) {
            int sy0 = iy0 + (by << 3);
            int sy1 = sy0 + 8;
            if (sy1 > iy0 + ih) sy1 = iy0 + ih;
            for (int bx = 0; bx < dw; bx++) {
                int sx0 = ix0 + (bx << 3);
                uint32_t acc = 0;
                for (int sy = sy0; sy < sy1; sy += 2) {
                    const uint32_t *row = xrgb + (size_t)sy * (size_t)w + (size_t)sx0;
                    for (int k = 0; k < 8 && (sx0 + k) < ix0 + iw; k += 2) {
                        uint32_t px = row[k];
                        int r = (int)((px >> 16) & 0xFFu);
                        int g = (int)((px >> 8)  & 0xFFu);
                        int b = (int)( px        & 0xFFu);
                        int yv = (r * 77 + g * 150 + b * 29) >> 8;
                        if (yv > thr) acc += (uint32_t)(yv - thr);
                    }
                }
                hbuf[bx] = (uint16_t)(acc >> 2);
            }
            uint16_t *slot = ring + (size_t)(by % kwin) * (size_t)dw;
            uint32_t run = 0;
            for (int x = 0; x < rad && x < dw; x++) run += hbuf[x];
            for (int x = 0; x < dw; x++) {
                if (x + rad < dw) run += hbuf[x + rad];
                if (x - rad - 1 >= 0) run -= hbuf[x - rad - 1];
                slot[x] = (uint16_t)(run / (uint32_t)kwin);
            }
        }

        int out_by = by - rad;
        if (out_by < 0 || out_by >= dh) continue;

        int py0 = iy0 + (out_by << 3);
        int py1 = py0 + 8;
        if (py1 > iy0 + ih) py1 = iy0 + ih;

        for (int bx = 0; bx < dw; bx++) {
            uint32_t vsum = 0;
            int cnt = 0;
            for (int ky = -rad; ky <= rad; ky++) {
                int rby = out_by + ky;
                if (rby >= 0 && rby < dh) {
                    vsum += ring[(size_t)(rby % kwin) * (size_t)dw + (size_t)bx];
                    cnt++;
                }
            }
            int glow = cnt ? (int)((vsum / (uint32_t)cnt) * (uint32_t)gain_num / 4u) : 0;
            if (glow <= 1) continue;
            if (glow > 140) glow = 140;

            int add_r = glow;
            int add_g = (glow * 90) >> 8; /* ~0.35 * glow */
            int add_b = glow >> 4;

            int px0 = ix0 + (bx << 3);
            int px1 = px0 + 8;
            if (px1 > ix0 + iw) px1 = ix0 + iw;

            for (int py = py0; py < py1; py++) {
                uint32_t *prow = xrgb + (size_t)py * (size_t)w;
                for (int px = px0; px < px1; px++) {
                    uint32_t c = prow[px];
                    int nr = pvc_jp_clamp8((int32_t)((c >> 16) & 0xFFu) + add_r);
                    int ng = pvc_jp_clamp8((int32_t)((c >> 8)  & 0xFFu) + add_g);
                    int nb = pvc_jp_clamp8((int32_t)( c        & 0xFFu) + add_b);
                    prow[px] = 0xFF000000u | ((uint32_t)nr << 16) | ((uint32_t)ng << 8) | (uint32_t)nb;
                }
            }
        }
    }

    g_free(ring);
    g_free(hbuf);
}

void pvc02v_apply_jpeg_post(PVC02VState *s, uint32_t *xrgb, int w, int h, bool is_thumb)
{
    if (!s || !s->ram_ptr || !xrgb || w <= 0 || h <= 0) return;
    if (PVC02V_NLUT_MBOX_OFF + PVC02V_NLUT_POST_EXT_OFF + sizeof(pvc02v_jpeg_post_ext_t) > PVC02V_RAM_SIZE) {
        return;
    }

    const uint8_t *mbox = s->ram_ptr + PVC02V_NLUT_MBOX_OFF;
    uint32_t magic = 0;
    memcpy(&magic, mbox, 4);
    if (magic != PVC02V_NLUT_MAGIC || mbox[8] == 0u) return;

    pvc02v_jpeg_post_ext_t ext;
    memcpy(&ext, mbox + PVC02V_NLUT_POST_EXT_OFF, sizeof(ext));
    if (ext.halation == 0u && ext.watermark == 0u) return;

    int wm  = (ext.watermark <= 4u) ? (int)ext.watermark : 0;
    int hal = (ext.halation <= 3u)  ? (int)ext.halation  : 0;

    int ix0 = 0, iy0 = 0, iw = w, ih = h;
    int pad_side = 0, bar_h = 0;

    /* Step 1: Zero-Crop Gallery Frame */
    if (wm >= 1 && wm <= 3) {
        int mdim = (w < h) ? w : h;
        pad_side = (mdim / 36) & ~1;
        if (pad_side < 2) pad_side = 2;
        bar_h = (mdim / 10) & ~1;
        if (bar_h < 16) bar_h = 16;

        int max_iw = w - 2 * pad_side;
        int max_ih = h - pad_side - bar_h;
        if (w * max_ih <= h * max_iw) {
            ih = max_ih & ~1;
            iw = ((w * ih) / h) & ~1;
        } else {
            iw = max_iw & ~1;
            ih = ((h * iw) / w) & ~1;
        }
        ix0 = ((w - iw) / 2) & ~1;
        iy0 = ((h - bar_h - ih) / 2) & ~1;

        uint32_t *copy = g_malloc((size_t)w * (size_t)h * 4u);
        memcpy(copy, xrgb, (size_t)w * (size_t)h * 4u);

        uint32_t bg = (wm == 3) ? 0xFF121214u : 0xFFF8F7F4u;
        for (int y = 0; y < h; y++) {
            uint32_t *dst = xrgb + (size_t)y * (size_t)w;
            if (y < iy0 || y >= iy0 + ih) {
                for (int x = 0; x < w; x++) dst[x] = bg;
                continue;
            }
            int sy = ((y - iy0) * h) / ih;
            const uint32_t *src = copy + (size_t)sy * (size_t)w;
            for (int x = 0; x < ix0; x++) dst[x] = bg;
            for (int x = ix0; x < ix0 + iw; x++) {
                int sx = ((x - ix0) * w) / iw;
                dst[x] = src[sx];
            }
            for (int x = ix0 + iw; x < w; x++) dst[x] = bg;
        }
        g_free(copy);
    }

    /* Step 2: CineStill Red-Orange Halation */
    if (!is_thumb && hal > 0 && iw > 16 && ih > 16) {
        pvc_jp_apply_halation_xrgb(xrgb, w, ix0, iy0, iw, ih, hal);
    }

    /* Step 3: M43 EXIF & Crest Watermark */
    if (wm > 0) {
        int16_t av = 768, tv = 1792;
        uint32_t iso = 200;
        if (0x06138214u <= PVC02V_RAM_SIZE) {
            memcpy(&av,  s->ram_ptr + 0x061381FAu, 2);
            memcpy(&tv,  s->ram_ptr + 0x06138200u, 2);
            memcpy(&iso, s->ram_ptr + 0x06138210u, 4);
        }
        uint16_t focal_mm = ext.focal_mm ? ext.focal_mm : 20u;

        char exif[64];
        pvc_jp_format_exif(exif, sizeof(exif), av, tv, iso, focal_mm);

        char look_str[33];
        memcpy(look_str, ext.look_label, 32);
        look_str[32] = '\0';
        if (look_str[0] == '\0') {
            snprintf(look_str, sizeof(look_str), "LUMIX GX9");
        }

        int mdim = (w < h) ? w : h;
        int scale = mdim / 320;
        if (scale < 1) scale = 1;
        if (scale > 12) scale = 12;

        uint32_t fg_col  = (wm == 3 || wm == 4) ? 0xFFF2F2F2u : 0xFF1C1C1Eu;
        uint32_t sub_col = (wm == 3 || wm == 4) ? 0xFFB8B8BCu : 0xFF5E5E64u;

        int look_len = (int)strlen(look_str);
        int exif_len = (int)strlen(exif);

        if (wm == 4) {
            int tx = mdim / 24;
            int ty = h - (mdim / 24) - 16 * scale;
            pvc_jp_draw_crest(xrgb, w, h, tx + 4 * scale, ty + 4 * scale, 4 * scale, fg_col);
            pvc_jp_draw_text(xrgb, w, h, tx + 11 * scale, ty, look_str, scale, fg_col, 240, 1);
            pvc_jp_draw_text(xrgb, w, h, tx + 11 * scale, ty + 9 * scale, exif, scale, sub_col, 225, 1);
        } else if (wm == 2) {
            int bar_top = h - bar_h;
            int cy1 = bar_top + (bar_h / 2) - 8 * scale;
            int cy2 = bar_top + (bar_h / 2) + 2 * scale;
            int w1 = look_len * 6 * scale;
            int w2 = exif_len * 6 * scale;
            pvc_jp_draw_crest(xrgb, w, h, (w - w1) / 2 - 7 * scale, cy1 + 3 * scale, 4 * scale, fg_col);
            pvc_jp_draw_text(xrgb, w, h, (w - w1) / 2, cy1, look_str, scale, fg_col, 245, 0);
            pvc_jp_draw_text(xrgb, w, h, (w - w2) / 2, cy2, exif, scale, sub_col, 230, 0);
        } else {
            int bar_top = h - bar_h;
            int ty = bar_top + (bar_h - 7 * scale) / 2;
            int lx = pad_side + 12 * scale;
            int rx = w - pad_side - exif_len * 6 * scale;
            pvc_jp_draw_crest(xrgb, w, h, pad_side + 5 * scale, ty + 3 * scale, 4 * scale, fg_col);
            pvc_jp_draw_text(xrgb, w, h, lx, ty, look_str, scale, fg_col, 245, 0);
            pvc_jp_draw_text(xrgb, w, h, rx, ty, exif, scale, sub_col, 235, 0);
        }
    }
}

#endif /* PVC02V_JPEG_POST_INC */
