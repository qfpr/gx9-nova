/*
 * Panasonic LUMIX DC-GX9 (pvc02v) Virtual CMOS RAW Sensor & Virtual ISP
 *
 * Route B (Host Virtual CMOS + Virtual ISP):
 *   - Phase 1: Loads a real 12-bit Panasonic .RW2 (RawFormat=4 V4 compressed
 *     Bayer, e.g. P1021104.RW2) into binned linear camera RGB, then renders
 *     864x480 LiveView / Still RGB in real time driven by live firmware memory:
 *       * Exposure Compensation (0x0613B76F) & AE-solved shutter/ISO
 *       * White Balance mode (0x06138111), Kelvin (0x061387A8), Shift A/B/G/M
 *       * Photo Style (0x06138152) + Contrast/Saturation/Filter/Hue/Grain
 *       * Aspect Ratio (0x06138470: 4:3, 3:2, 16:9, 1:1)
 *   - Phase 2: Computes real 128-bin luminance histogram and APEX AE metering
 *     from the loaded RAW scene + live camera dials, backfilling:
 *       * AVIO HW Histogram SRAM (0x7C056800..0x7C0568FF) -> real HUD graph
 *       * AE IPC / HUD telemetry (0x05F7DC08, 0x05ED9D14, 0x05EDA0A8, 0x06137C90)
 *       * Highlight Zebra / Blinking warning state (0x05EC419C / 0x05EC41A4)
 *
 * Included by vcam/pvc02v.c after PVC02VState and pvc02v_liveview.inc.
 */

#ifndef PVC02V_RAW_ISP_INC
#define PVC02V_RAW_ISP_INC

static inline float pvc02v_isp_clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* ---- 3D .cube LUT loader & Tetrahedral Interpolation -------------------- */

static bool pvc02v_lut3d_load_cube(PVC02VState *s, const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[lut] failed to open '%s'\n", path);
        return false;
    }

    int size = 0;
    float dmin[3] = { 0.0f, 0.0f, 0.0f };
    float dmax[3] = { 1.0f, 1.0f, 1.0f };
    float *data = NULL;
    size_t count = 0, expected = 0;
    char line[512];

    while (fgets(line, sizeof(line), fp)) {
        char *p = line;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            p++;
        }
        if (*p == '\0' || *p == '#') {
            continue;
        }
        if (strncmp(p, "TITLE", 5) == 0) {
            continue;
        }
        if (strncmp(p, "LUT_3D_SIZE", 11) == 0) {
            int n = 0;
            if (sscanf(p + 11, "%d", &n) == 1 && n >= 2 && n <= 65) {
                size = n;
                expected = (size_t)n * (size_t)n * (size_t)n;
                g_free(data);
                data = g_try_malloc(expected * 3u * sizeof(float));
                if (!data) {
                    fclose(fp);
                    return false;
                }
                count = 0;
            }
            continue;
        }
        if (strncmp(p, "DOMAIN_MIN", 10) == 0) {
            sscanf(p + 10, "%f %f %f", &dmin[0], &dmin[1], &dmin[2]);
            continue;
        }
        if (strncmp(p, "DOMAIN_MAX", 10) == 0) {
            sscanf(p + 10, "%f %f %f", &dmax[0], &dmax[1], &dmax[2]);
            continue;
        }
        float r, g, b;
        if (data && count < expected && sscanf(p, "%f %f %f", &r, &g, &b) == 3) {
            data[count * 3u + 0u] = r;
            data[count * 3u + 1u] = g;
            data[count * 3u + 2u] = b;
            count++;
        }
    }
    fclose(fp);

    if (!data || size < 2 || count != expected) {
        fprintf(stderr, "[lut] invalid .cube '%s' (size=%d read=%zu/%zu)\n",
                path, size, count, expected);
        g_free(data);
        return false;
    }

    g_free(s->lut3d_data);
    s->lut3d_data = data;
    s->lut3d_size = size;
    for (int i = 0; i < 3; i++) {
        s->lut3d_dmin[i] = dmin[i];
        s->lut3d_dmax[i] = (dmax[i] > dmin[i]) ? dmax[i] : (dmin[i] + 1.0f);
    }
    fprintf(stderr, "[lut] loaded 3D .cube '%s' (%dx%dx%d, tetrahedral)\n",
            path, size, size, size);
    return true;
}

/* ---- NOVA SD-Card Runtime Color Engine Mailbox (0x1ED10000) ----------------
 * Written by NOVA GX9 (gx9_plat.c p_ip_hook) whenever the user picks a film
 * canister, adjusts strength/WB/saturation/tone, or selects a Live LUT.
 * Format matches Venus Engine's native 9x9x9 YCbCr 3D LUT (0..63 per axis). */
#define PVC02V_NOVA_ISP_MBOX_PA 0x11510000u
#define PVC02V_NOVA_ISP_MAGIC   0x54554C4Eu /* "NLUT" */

typedef struct {
    uint32_t magic;
    uint32_t seq;
    uint8_t  active;
    uint8_t  lut_on;
    uint8_t  wb_on;
    uint8_t  sat_on;
    uint8_t  tone_on;
    uint8_t  grain;
    uint8_t  pad[2];
    int16_t  wb_r;
    int16_t  wb_g;
    int16_t  wb_b;
    int16_t  sat_pct;
    uint8_t  tone_rec[42];
    uint8_t  pad2[2];
    uint8_t  lut9[2187];
    uint8_t  pad3;
    uint8_t  mix_on;
    uint8_t  lmonod;
    uint8_t  ecm_on;
    int8_t   mix_sat[8];
    int8_t   mix_hue[8];
    uint16_t ae_iso_lo;
    uint16_t ae_iso_hi;
    uint8_t  ae_minss;
    int8_t   ae_expo_ofs;
    uint8_t  sim_nd;
    uint8_t  pad4;
} Pvc02vNovaIspMbox;

static inline bool pvc02v_nova_isp_get(const PVC02VState *s, Pvc02vNovaIspMbox *out)
{
    uint32_t off = pvc02v_ddr_off(PVC02V_NOVA_ISP_MBOX_PA);
    if (!s->ram_ptr || off + sizeof(*out) > PVC02V_RAM_SIZE) {
        return false;
    }
    memcpy(out, s->ram_ptr + off, sizeof(*out));
    return (out->magic == PVC02V_NOVA_ISP_MAGIC && out->active != 0u);
}

static inline uint32_t pvc02v_nova_isp_seq(const PVC02VState *s)
{
    uint32_t hdr[2] = { 0, 0 };
    uint32_t off = pvc02v_ddr_off(PVC02V_NOVA_ISP_MBOX_PA);
    if (!s->ram_ptr || off + 8u > PVC02V_RAM_SIZE) {
        return 0u;
    }
    memcpy(hdr, s->ram_ptr + off, 8u);
    return (hdr[0] == PVC02V_NOVA_ISP_MAGIC) ? hdr[1] : 0u;
}

static inline uint8_t pvc02v_nova_sim_nd(const PVC02VState *s)
{
    Pvc02vNovaIspMbox mb;
    if (pvc02v_nova_isp_get(s, &mb) && mb.sim_nd <= 3u) {
        return mb.sim_nd;
    }
    return 0u;
}

/* Decode Panasonic 42-byte Venus Engine 28-segment gamma record (Q14: 0..16384)
 * relative to rec_standard -> 256-entry 8-bit output-referred tone LUT. */
static void pvc02v_nova_build_tone_lut(const uint8_t rec[42], float out_lut[256])
{
    static const uint8_t rec_std[42] = {
        102,119,119,119,119,119,119,136,136,136,153,153,186,204,
        10,13,33,30,26,23,20,19,17,15,14,13,12,12,
        22,20,18,14,13,11,19,16,14,11,17,23,35,26
    };
    int sx[29], sy[29], nx[29], ny[29];
    sx[0] = sy[0] = nx[0] = ny[0] = 0;
    for (int i = 0; i < 28; i++) {
        int sn = (rec_std[i / 2] >> (4 * (i & 1))) & 15;
        int nn = (rec[i / 2] >> (4 * (i & 1))) & 15;
        sx[i + 1] = sx[i] + (1 << sn);
        sy[i + 1] = sy[i] + 32 * rec_std[14 + i];
        nx[i + 1] = nx[i] + (1 << nn);
        ny[i + 1] = ny[i] + 32 * rec[14 + i];
    }
    int sy_max = sy[28] > 0 ? sy[28] : 16384;
    int ny_max = ny[28] > 0 ? ny[28] : 16384;
    for (int v = 0; v < 256; v++) {
        /* Invert rec_std to find input x where sy(x) == v/255 * sy_max */
        int target_y = (v * sy_max + 127) / 255;
        int x = sx[28];
        for (int i = 0; i < 28; i++) {
            if (target_y <= sy[i + 1]) {
                int dy = sy[i + 1] - sy[i];
                x = (dy > 0) ? (sx[i] + (sx[i + 1] - sx[i]) * (target_y - sy[i]) / dy) : sx[i];
                break;
            }
        }
        /* Evaluate target tone_rec at x */
        int y_out = ny[28];
        for (int i = 0; i < 28; i++) {
            if (x <= nx[i + 1]) {
                int dx = nx[i + 1] - nx[i];
                y_out = (dx > 0) ? (ny[i] + (ny[i + 1] - ny[i]) * (x - nx[i]) / dx) : ny[i];
                break;
            }
        }
        out_lut[v] = pvc02v_isp_clampf((float)y_out * (255.0f / (float)ny_max), 0.0f, 255.0f);
    }
}

/* Trilinear interpolation in Panasonic's 9x9x9 YCbCr lattice (0..63 -> 0..255). */
static inline void pvc02v_nova_isp_apply(const Pvc02vNovaIspMbox *nb,
                                         const float *tone_lut,
                                         float *r8, float *g8, float *b8,
                                         int px, int py)
{
    float r = *r8, g = *g8, b = *b8;
    if (nb->wb_on) {
        r *= (float)nb->wb_r * 0.01f;
        g *= (float)nb->wb_g * 0.01f;
        b *= (float)nb->wb_b * 0.01f;
    }
    if (nb->sat_on) {
        float lum = 0.299f * r + 0.587f * g + 0.114f * b;
        float st = (float)nb->sat_pct * 0.01f;
        r = lum + (r - lum) * st;
        g = lum + (g - lum) * st;
        b = lum + (b - lum) * st;
    }
    r = pvc02v_isp_clampf(r, 0.0f, 255.0f);
    g = pvc02v_isp_clampf(g, 0.0f, 255.0f);
    b = pvc02v_isp_clampf(b, 0.0f, 255.0f);

    if (nb->tone_on && tone_lut) {
        int ir = (int)(r + 0.5f); if (ir > 255) ir = 255;
        int ig = (int)(g + 0.5f); if (ig > 255) ig = 255;
        int ib = (int)(b + 0.5f); if (ib > 255) ib = 255;
        r = tone_lut[ir];
        g = tone_lut[ig];
        b = tone_lut[ib];
    }

    if (nb->lut_on) {
        /* BT.601 RGB (0..255) -> YCbCr (0..255) */
        float y  =  0.2990f * r + 0.5870f * g + 0.1140f * b;
        float cb = -0.168736f * r - 0.331264f * g + 0.5000f * b + 128.0f;
        float cr =  0.5000f * r - 0.418688f * g - 0.081312f * b + 128.0f;

        float sy  = pvc02v_isp_clampf(y  * (8.0f / 255.0f), 0.0f, 8.0f);
        float scb = pvc02v_isp_clampf(cb * (8.0f / 255.0f), 0.0f, 8.0f);
        float scr = pvc02v_isp_clampf(cr * (8.0f / 255.0f), 0.0f, 8.0f);

        int y0  = (int)sy;  if (y0  > 7) y0  = 7;
        int cb0 = (int)scb; if (cb0 > 7) cb0 = 7;
        int cr0 = (int)scr; if (cr0 > 7) cr0 = 7;
        float fy  = sy  - (float)y0;
        float fcb = scb - (float)cb0;
        float fcr = scr - (float)cr0;

        float oy = 0.0f, ocb = 0.0f, ocr = 0.0f;
        for (int dy = 0; dy <= 1; dy++) {
            float wy = dy ? fy : (1.0f - fy);
            int iy = y0 + dy;
            for (int dcb = 0; dcb <= 1; dcb++) {
                float wcb = wy * (dcb ? fcb : (1.0f - fcb));
                int icb = cb0 + dcb;
                const uint8_t *p0 = &nb->lut9[((iy * 9 + icb) * 9 + cr0) * 3];
                const uint8_t *p1 = p0 + 3;
                float w0 = wcb * (1.0f - fcr);
                float w1 = wcb * fcr;
                oy  += w0 * (float)p0[0] + w1 * (float)p1[0];
                ocb += w0 * (float)p0[1] + w1 * (float)p1[1];
                ocr += w0 * (float)p0[2] + w1 * (float)p1[2];
            }
        }
        /* 6-bit (0..63) -> 8-bit (0..255) -> BT.601 RGB */
        float y8  = oy  * (255.0f / 63.0f);
        float cb8 = ocb * (255.0f / 63.0f) - 128.0f;
        float cr8 = ocr * (255.0f / 63.0f) - 128.0f;
        r = pvc02v_isp_clampf(y8 + 1.40200f * cr8, 0.0f, 255.0f);
        g = pvc02v_isp_clampf(y8 - 0.344136f * cb8 - 0.714136f * cr8, 0.0f, 255.0f);
        b = pvc02v_isp_clampf(y8 + 1.77200f * cb8, 0.0f, 255.0f);
    }

    if (nb->mix_on) {
        /* 8-Band Colour Mixer (R=0, O=30, Y=60, G=120, C=180, B=240, V=275, M=320) */
        static const float h_ctr[8] = { 0.0f, 30.0f, 60.0f, 120.0f, 180.0f, 240.0f, 275.0f, 320.0f };
        float rf = r * (1.0f / 255.0f), gf = g * (1.0f / 255.0f), bf = b * (1.0f / 255.0f);
        float cmax = rf > gf ? (rf > bf ? rf : bf) : (gf > bf ? gf : bf);
        float cmin = rf < gf ? (rf < bf ? rf : bf) : (gf < bf ? gf : bf);
        float delta = cmax - cmin;
        if (delta > 0.002f && cmax > 0.002f) {
            float hue = 0.0f;
            if (cmax == rf)      hue = 60.0f * fmodf((gf - bf) / delta + 6.0f, 6.0f);
            else if (cmax == gf) hue = 60.0f * ((bf - rf) / delta + 2.0f);
            else                 hue = 60.0f * ((rf - gf) / delta + 4.0f);
            float sat = delta / cmax;
            /* Interpolate between adjacent hue bands */
            int b0 = 7, b1 = 0;
            float frac = 0.0f;
            for (int i = 0; i < 8; i++) {
                int j = (i + 1) & 7;
                float h0 = h_ctr[i], h1 = (j == 0) ? 360.0f : h_ctr[j];
                if (hue >= h0 && hue <= h1) {
                    b0 = i; b1 = j;
                    frac = (hue - h0) / (h1 - h0);
                    break;
                }
            }
            float ds = ((1.0f - frac) * (float)nb->mix_sat[b0] + frac * (float)nb->mix_sat[b1]) * 0.01f;
            float dh = ((1.0f - frac) * (float)nb->mix_hue[b0] + frac * (float)nb->mix_hue[b1]);
            sat = pvc02v_isp_clampf(sat * (1.0f + ds), 0.0f, 1.0f);
            hue = fmodf(hue + dh + 360.0f, 360.0f);
            float c = cmax * sat;
            float x = c * (1.0f - fabsf(fmodf(hue / 60.0f, 2.0f) - 1.0f));
            float m = cmax - c;
            float nr = 0.0f, ng = 0.0f, nb_ = 0.0f;
            if (hue < 60.0f)       { nr = c; ng = x; nb_ = 0; }
            else if (hue < 120.0f) { nr = x; ng = c; nb_ = 0; }
            else if (hue < 180.0f) { nr = 0; ng = c; nb_ = x; }
            else if (hue < 240.0f) { nr = 0; ng = x; nb_ = c; }
            else if (hue < 300.0f) { nr = x; ng = 0; nb_ = c; }
            else                   { nr = c; ng = 0; nb_ = x; }
            r = pvc02v_isp_clampf((nr + m) * 255.0f, 0.0f, 255.0f);
            g = pvc02v_isp_clampf((ng + m) * 255.0f, 0.0f, 255.0f);
            b = pvc02v_isp_clampf((nb_ + m) * 255.0f, 0.0f, 255.0f);
        }
    }

    if (nb->lmonod) {
        /* Punchy L.Monochrome D contrast curve + pure monochrome desaturation.
         * nb->lmonod == 1 (legacy boolean) -> 100%; 2..100 -> strength %. */
        float w = (nb->lmonod == 1u)
                      ? 1.0f
                      : pvc02v_isp_clampf((float)nb->lmonod * 0.01f, 0.0f, 1.0f);
        float lum = (0.299f * r + 0.587f * g + 0.114f * b) * (1.0f / 255.0f);
        float s_lum = lum + 0.28f * (lum * (1.0f - lum) * (2.0f * lum - 1.0f) * 2.0f);
        float out_m = pvc02v_isp_clampf(s_lum * 255.0f, 0.0f, 255.0f);
        r = pvc02v_isp_clampf(r + (out_m - r) * w, 0.0f, 255.0f);
        g = pvc02v_isp_clampf(g + (out_m - g) * w, 0.0f, 255.0f);
        b = pvc02v_isp_clampf(b + (out_m - b) * w, 0.0f, 255.0f);
    }

    if (nb->grain > 0u) {
        uint32_t h = (uint32_t)(px * 374761393u + py * 668265263u + 1442695041u);
        h = (h ^ (h >> 13)) * 1274126177u;
        float n = ((float)((int)(h >> 24) - 128) * (1.0f / 128.0f)) * ((float)nb->grain * 5.5f);
        r = pvc02v_isp_clampf(r + n, 0.0f, 255.0f);
        g = pvc02v_isp_clampf(g + n, 0.0f, 255.0f);
        b = pvc02v_isp_clampf(b + n, 0.0f, 255.0f);
    }

    *r8 = r;
    *g8 = g;
    *b8 = b;
}

static inline void pvc02v_lut3d_apply_tetra(const PVC02VState *s,
                                            float *io_r, float *io_g, float *io_b)
{
    const int n = s->lut3d_size;
    const float scale = (float)(n - 1);
    float nr = (*io_r - s->lut3d_dmin[0]) / (s->lut3d_dmax[0] - s->lut3d_dmin[0]);
    float ng = (*io_g - s->lut3d_dmin[1]) / (s->lut3d_dmax[1] - s->lut3d_dmin[1]);
    float nb = (*io_b - s->lut3d_dmin[2]) / (s->lut3d_dmax[2] - s->lut3d_dmin[2]);
    nr = pvc02v_isp_clampf(nr, 0.0f, 1.0f) * scale;
    ng = pvc02v_isp_clampf(ng, 0.0f, 1.0f) * scale;
    nb = pvc02v_isp_clampf(nb, 0.0f, 1.0f) * scale;

    int r0 = (int)nr, g0 = (int)ng, b0 = (int)nb;
    int r1 = (r0 + 1 < n) ? (r0 + 1) : r0;
    int g1 = (g0 + 1 < n) ? (g0 + 1) : g0;
    int b1 = (b0 + 1 < n) ? (b0 + 1) : b0;
    float dr = nr - (float)r0;
    float dg = ng - (float)g0;
    float db = nb - (float)b0;

    const float *lut = s->lut3d_data;
    const size_t n2 = (size_t)n * (size_t)n;
    const float *c000 = lut + ((size_t)b0 * n2 + (size_t)g0 * (size_t)n + (size_t)r0) * 3u;
    const float *c111 = lut + ((size_t)b1 * n2 + (size_t)g1 * (size_t)n + (size_t)r1) * 3u;
    const float *ca, *cb;
    float w1, w2, w3;

    if (dr >= dg) {
        if (dg >= db) {
            ca = lut + ((size_t)b0 * n2 + (size_t)g0 * (size_t)n + (size_t)r1) * 3u;
            cb = lut + ((size_t)b0 * n2 + (size_t)g1 * (size_t)n + (size_t)r1) * 3u;
            w1 = dr; w2 = dg; w3 = db;
        } else if (dr >= db) {
            ca = lut + ((size_t)b0 * n2 + (size_t)g0 * (size_t)n + (size_t)r1) * 3u;
            cb = lut + ((size_t)b1 * n2 + (size_t)g0 * (size_t)n + (size_t)r1) * 3u;
            w1 = dr; w2 = db; w3 = dg;
        } else {
            ca = lut + ((size_t)b1 * n2 + (size_t)g0 * (size_t)n + (size_t)r0) * 3u;
            cb = lut + ((size_t)b1 * n2 + (size_t)g0 * (size_t)n + (size_t)r1) * 3u;
            w1 = db; w2 = dr; w3 = dg;
        }
    } else {
        if (db > dg) {
            ca = lut + ((size_t)b1 * n2 + (size_t)g0 * (size_t)n + (size_t)r0) * 3u;
            cb = lut + ((size_t)b1 * n2 + (size_t)g1 * (size_t)n + (size_t)r0) * 3u;
            w1 = db; w2 = dg; w3 = dr;
        } else if (db > dr) {
            ca = lut + ((size_t)b0 * n2 + (size_t)g1 * (size_t)n + (size_t)r0) * 3u;
            cb = lut + ((size_t)b1 * n2 + (size_t)g1 * (size_t)n + (size_t)r0) * 3u;
            w1 = dg; w2 = db; w3 = dr;
        } else {
            ca = lut + ((size_t)b0 * n2 + (size_t)g1 * (size_t)n + (size_t)r0) * 3u;
            cb = lut + ((size_t)b0 * n2 + (size_t)g1 * (size_t)n + (size_t)r1) * 3u;
            w1 = dg; w2 = dr; w3 = db;
        }
    }

    *io_r = c000[0] + w1 * (ca[0] - c000[0]) + w2 * (cb[0] - ca[0]) + w3 * (c111[0] - cb[0]);
    *io_g = c000[1] + w1 * (ca[1] - c000[1]) + w2 * (cb[1] - ca[1]) + w3 * (c111[1] - cb[1]);
    *io_b = c000[2] + w1 * (ca[2] - c000[2]) + w2 * (cb[2] - ca[2]) + w3 * (c111[2] - cb[2]);
}

static inline uint32_t pvc02v_isp_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline uint16_t pvc02v_isp_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* ---- Panasonic V4 (RawFormat=4, 14 px / 16 B) 12-bit Bayer decoder ----- */

typedef struct Pvc02vRw2BitStream {
    const uint8_t *src;
    size_t src_len;
    size_t pos;
    uint32_t vbits;
    uint8_t buf[0x4002];
} Pvc02vRw2BitStream;

static inline uint32_t pvc02v_rw2_bits(Pvc02vRw2BitStream *bs, int nbits)
{
    const size_t load_flags = 0x2008u;

    if (nbits <= 0) {
        return 0;
    }
    if (bs->vbits == 0u) {
        uint8_t tmp[0x4000];
        size_t avail = (bs->pos < bs->src_len) ? (bs->src_len - bs->pos) : 0u;
        size_t copy_n = (avail > 0x4000u) ? 0x4000u : avail;
        if (copy_n < 0x4000u) {
            memset(tmp, 0, sizeof(tmp));
        }
        if (copy_n > 0u) {
            memcpy(tmp, bs->src + bs->pos, copy_n);
        }
        bs->pos += 0x4000u;
        memcpy(bs->buf + load_flags, tmp, 0x4000u - load_flags);
        memcpy(bs->buf, tmp + (0x4000u - load_flags), load_flags);
        bs->buf[0x4000] = bs->buf[0];
        bs->buf[0x4001] = bs->buf[1];
    }
    bs->vbits = (bs->vbits - (uint32_t)nbits) & 0x1FFFFu;
    uint32_t b = (bs->vbits >> 3) ^ 0x3FF0u;
    uint32_t word = (uint32_t)bs->buf[b] | ((uint32_t)bs->buf[b + 1u] << 8);
    return (word >> (bs->vbits & 7u)) & ((1u << nbits) - 1u);
}

typedef struct Pvc02vRw2CacheHdr {
    uint32_t magic;
    uint32_t version;
    uint64_t fsize;
    int64_t  mtime_sec;
    uint64_t head_fnv;
    int32_t  out_w;
    int32_t  out_h;
    int32_t  sensor_w;
    int32_t  sensor_h;
    int32_t  cfa;
    float    wb_shot[3];
    float    wb_presets[7][3];
    float    base_scale;
    float    scene_ev100;
} Pvc02vRw2CacheHdr;

#define PVC02V_RW2_CACHE_MAGIC 0x32575243u /* "CRW2" */
#define PVC02V_RW2_CACHE_VER   1u

static char *pvc02v_rw2_cache_path(void)
{
    const char *env_flash = getenv("PVC02V_FLASH");
    if (env_flash && env_flash[0] != '\0') {
        const char *slash = strrchr(env_flash, '/');
        if (slash) {
            return g_strdup_printf("%.*s/gx9_rw2_lin_cache.bin",
                                   (int)(slash - env_flash), env_flash);
        }
    }
    return g_strdup("_build/gx9_rw2_lin_cache.bin");
}

static uint64_t pvc02v_fnv64(const void *data, size_t len, uint64_t seed)
{
    uint64_t h = seed ? seed : 14695981039346656037ULL;
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static bool pvc02v_raw_load_rw2(PVC02VState *s, const char *path)
{
    struct stat st;
    bool have_stat = (stat(path, &st) == 0 && st.st_size > 64);

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return false;
    }

    /* Fast path: check pre-decoded linear RGB cache before reading/unpacking 25MB RW2 */
    uint8_t head4k[4096];
    size_t head_n = fread(head4k, 1, sizeof(head4k), fp);
    uint64_t head_hash = pvc02v_fnv64(path, strlen(path), 0);
    head_hash = pvc02v_fnv64(head4k, head_n, head_hash);
    char *cache_path = pvc02v_rw2_cache_path();

    if (have_stat && head_n >= 64) {
        FILE *cf = fopen(cache_path, "rb");
        if (cf) {
            Pvc02vRw2CacheHdr hdr;
            if (fread(&hdr, sizeof(hdr), 1, cf) == 1 &&
                hdr.magic == PVC02V_RW2_CACHE_MAGIC &&
                hdr.version == PVC02V_RW2_CACHE_VER &&
                hdr.fsize == (uint64_t)st.st_size &&
                hdr.mtime_sec == (int64_t)st.st_mtime &&
                hdr.head_fnv == head_hash &&
                hdr.out_w >= 32 && hdr.out_w <= 6000 &&
                hdr.out_h >= 32 && hdr.out_h <= 6000) {
                size_t lin_cnt = (size_t)hdr.out_w * (size_t)hdr.out_h * 3u;
                size_t grid_cnt = 48u * 36u * 3u;
                float *lin = g_try_new(float, lin_cnt);
                float *grid = g_try_new(float, grid_cnt);
                if (lin && grid &&
                    fread(lin, sizeof(float), lin_cnt, cf) == lin_cnt &&
                    fread(grid, sizeof(float), grid_cnt, cf) == grid_cnt) {
                    fclose(cf);
                    fclose(fp);
                    g_free(cache_path);
                    g_free(s->raw_lin_rgb);
                    g_free(s->raw_grid48_rgb);
                    s->raw_lin_rgb = lin;
                    s->raw_grid48_rgb = grid;
                    s->raw_w = hdr.out_w;
                    s->raw_h = hdr.out_h;
                    memcpy(s->raw_wb_shot, hdr.wb_shot, sizeof(s->raw_wb_shot));
                    memcpy(s->raw_wb_presets, hdr.wb_presets, sizeof(s->raw_wb_presets));
                    s->raw_base_scale = hdr.base_scale;
                    s->raw_scene_ev100 = hdr.scene_ev100;
                    s->raw_loaded = true;
                    s->ae_dma_valid = false;
                    fprintf(stderr,
                            "[raw_isp] loaded cached %s (%dx%d -> %dx%d linear RGB, cfa=%d, "
                            "wb=%.2f/%.2f/%.2f, scale=%.2f, ev100=%.2f)\n",
                            path, hdr.sensor_w, hdr.sensor_h, hdr.out_w, hdr.out_h, hdr.cfa,
                            s->raw_wb_shot[0], s->raw_wb_shot[1], s->raw_wb_shot[2],
                            s->raw_base_scale, s->raw_scene_ev100);
                    return true;
                }
                g_free(lin);
                g_free(grid);
            }
            fclose(cf);
        }
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        g_free(cache_path);
        fclose(fp);
        return false;
    }
    long fsize_l = ftell(fp);
    if (fsize_l <= 64 || fsize_l > 96L * 1024L * 1024L) {
        g_free(cache_path);
        fclose(fp);
        return false;
    }
    size_t fsize = (size_t)fsize_l;
    if (fseek(fp, 0, SEEK_SET) != 0) {
        g_free(cache_path);
        fclose(fp);
        return false;
    }

    uint8_t *buf = g_malloc(fsize);
    if (fread(buf, 1, fsize, fp) != fsize) {
        g_free(cache_path);
        g_free(buf);
        fclose(fp);
        return false;
    }
    fclose(fp);

    /* Panasonic RW2 TIFF-like magic: "II" + 0x0055 */
    if (fsize < 16 || buf[0] != 'I' || buf[1] != 'I' ||
        pvc02v_isp_le16(buf + 2) != 0x0055u) {
        g_free(cache_path);
        g_free(buf);
        return false;
    }

    uint32_t ifd_off = pvc02v_isp_le32(buf + 4);
    if (ifd_off + 2u > fsize) {
        g_free(cache_path);
        g_free(buf);
        return false;
    }

    uint16_t n_entries = pvc02v_isp_le16(buf + ifd_off);
    int sensor_w = 0, sensor_h = 0;
    int crop_top = -1, crop_left = -1, crop_bottom = -1, crop_right = -1;
    int crop_top2 = -1, crop_left2 = -1, crop_bottom2 = -1, crop_right2 = -1;
    int cfa = 4; /* 1=RGGB, 2=GRBG, 3=GBRG, 4=BGGR */
    int raw_format = 4;
    uint32_t black[3] = { 128u, 128u, 128u };
    uint32_t white[3] = { 4095u, 4095u, 4095u };
    uint32_t wb_raw[3] = { 595u, 256u, 463u };
    uint32_t raw_off = 0, raw_off2 = 0;

    for (uint16_t i = 0; i < n_entries; i++) {
        size_t eoff = (size_t)ifd_off + 2u + (size_t)i * 12u;
        if (eoff + 12u > fsize) {
            break;
        }
        uint16_t tag = pvc02v_isp_le16(buf + eoff);
        uint16_t typ = pvc02v_isp_le16(buf + eoff + 2u);
        uint32_t val32 = (typ == 3u)
            ? (uint32_t)pvc02v_isp_le16(buf + eoff + 8u)
            : pvc02v_isp_le32(buf + eoff + 8u);

        switch (tag) {
        case 0x0002u: sensor_w = (int)val32; break;
        case 0x0003u: sensor_h = (int)val32; break;
        case 0x0004u: crop_top = (int)val32; break;
        case 0x0005u: crop_left = (int)val32; break;
        case 0x0006u: crop_bottom = (int)val32; break;
        case 0x0007u: crop_right = (int)val32; break;
        case 0x0009u: cfa = (int)val32; break;
        case 0x000Eu: white[0] = val32; break;
        case 0x000Fu: white[1] = val32; break;
        case 0x0010u: white[2] = val32; break;
        case 0x001Cu: black[0] = val32; break;
        case 0x001Du: black[1] = val32; break;
        case 0x001Eu: black[2] = val32; break;
        case 0x0024u: wb_raw[0] = val32; break;
        case 0x0025u: wb_raw[1] = val32; break;
        case 0x0026u: wb_raw[2] = val32; break;
        case 0x002Du: raw_format = (int)val32; break;
        case 0x002Fu: crop_top2 = (int)val32; break;
        case 0x0030u: crop_left2 = (int)val32; break;
        case 0x0031u: crop_bottom2 = (int)val32; break;
        case 0x0032u: crop_right2 = (int)val32; break;
        case 0x0118u: raw_off = val32; break;
        case 0x0122u: raw_off2 = val32; break;
        default: break;
        }
    }

    if (raw_off == 0u) {
        raw_off = raw_off2;
    }
    if (crop_top < 0)    { crop_top = (crop_top2 >= 0) ? crop_top2 : 0; }
    if (crop_left < 0)   { crop_left = (crop_left2 >= 0) ? crop_left2 : 0; }
    if (crop_bottom < 0) { crop_bottom = (crop_bottom2 > 0) ? crop_bottom2 : sensor_h; }
    if (crop_right < 0)  { crop_right = (crop_right2 > 0) ? crop_right2 : sensor_w; }

    if (raw_format != 4 || sensor_w <= 0 || sensor_h <= 0 ||
        sensor_w > 10000 || sensor_h > 10000 ||
        raw_off == 0u || raw_off >= fsize) {
        g_free(cache_path);
        g_free(buf);
        return false;
    }

    /* Even-align crop borders so CFA parity stays consistent */
    crop_top &= ~1;
    crop_left &= ~1;
    if (crop_right > sensor_w)   { crop_right = sensor_w; }
    if (crop_bottom > sensor_h)  { crop_bottom = sensor_h; }
    int act_w = (crop_right - crop_left) & ~3;
    int act_h = (crop_bottom - crop_top) & ~3;
    if (act_w < 64 || act_h < 64) {
        g_free(cache_path);
        g_free(buf);
        return false;
    }

    int bin = 2;
    int out_w = act_w / bin;
    int out_h = act_h / bin;
    float *lin = g_new0(float, (size_t)out_w * (size_t)out_h * 3u);

    float inv_span[3];
    for (int ch = 0; ch < 3; ch++) {
        uint32_t sp = (white[ch] > black[ch]) ? (white[ch] - black[ch]) : 3967u;
        inv_span[ch] = 1.0f / (float)sp;
    }

    /* Decode Panasonic V4 Bayer and bin into linear Camera RGB */
    static const int cfa_tbl[4][2][2] = {
        /* 1: RGGB */ { { 0, 1 }, { 1, 2 } },
        /* 2: GRBG */ { { 1, 0 }, { 2, 1 } },
        /* 3: GBRG */ { { 1, 2 }, { 0, 1 } },
        /* 4: BGGR */ { { 2, 1 }, { 1, 0 } },
    };
    int cfa_idx = (cfa >= 1 && cfa <= 4) ? (cfa - 1) : 3;

    Pvc02vRw2BitStream bs;
    memset(&bs, 0, sizeof(bs));
    bs.src = buf + raw_off;
    bs.src_len = fsize - raw_off;

    for (int r = 0; r < sensor_h; r++) {
        int pred[2] = { 0, 0 };
        int nonz[2] = { 0, 0 };
        int sh = 0;
        bool row_in = (r >= crop_top && r < crop_top + act_h);
        int by = row_in ? ((r - crop_top) / bin) : 0;

        for (int c = 0; c < sensor_w; c++) {
            int i = c % 14;
            if (i == 0) {
                pred[0] = pred[1] = nonz[0] = nonz[1] = 0;
            }
            if (i % 3 == 2) {
                sh = 4 >> (3 - (int)pvc02v_rw2_bits(&bs, 2));
            }
            if (nonz[i & 1]) {
                int j = (int)pvc02v_rw2_bits(&bs, 8);
                if (j) {
                    pred[i & 1] -= 0x80 << sh;
                    if (pred[i & 1] < 0 || sh == 4) {
                        pred[i & 1] &= ~(-1 << sh);
                    }
                    pred[i & 1] += j << sh;
                }
            } else {
                nonz[i & 1] = (int)pvc02v_rw2_bits(&bs, 8);
                if (nonz[i & 1] || i > 11) {
                    pred[i & 1] = (nonz[i & 1] << 4) |
                                  (int)pvc02v_rw2_bits(&bs, 4);
                }
            }
            int v = pred[i & 1];
            if (v < 0) {
                v = 0;
            } else if (v > 4095) {
                v = 4095;
            }

            if (row_in && c >= crop_left && c < crop_left + act_w) {
                int bx = (c - crop_left) / bin;
                int ch = cfa_tbl[cfa_idx][r & 1][c & 1];
                float f = ((float)v - (float)black[ch]) * inv_span[ch];
                if (f < 0.0f) {
                    f = 0.0f;
                }
                lin[((size_t)by * (size_t)out_w + (size_t)bx) * 3u + (size_t)ch] += f;
            }
        }
    }

    float g_scale = (wb_raw[1] > 0u) ? (float)wb_raw[1] : 256.0f;
    s->raw_wb_shot[0] = (float)wb_raw[0] / g_scale;
    s->raw_wb_shot[1] = 1.0f;
    s->raw_wb_shot[2] = (float)wb_raw[2] / g_scale;

    /* Calibrated DC-GX9 WB presets (Fine Weather, Cloudy, Shade, Tungsten, Flash, D55, Studio Tungsten) */
    static const uint16_t gx9_wb_presets[7][3] = {
        { 587, 256, 468 },
        { 629, 256, 434 },
        { 671, 256, 406 },
        { 404, 256, 738 },
        { 614, 256, 443 },
        { 549, 256, 482 },
        { 404, 256, 738 },
    };
    for (int i = 0; i < 7; i++) {
        s->raw_wb_presets[i][0] = (float)gx9_wb_presets[i][0] / 256.0f;
        s->raw_wb_presets[i][1] = 1.0f;
        s->raw_wb_presets[i][2] = (float)gx9_wb_presets[i][2] / 256.0f;
    }

    /* Normalize binned channel sums and measure scene mean luminance */
    float inv_rb = 4.0f / (float)(bin * bin); /* 1 R, 1 B per 2x2 quad */
    float inv_g  = 2.0f / (float)(bin * bin); /* 2 G per 2x2 quad */
    double y_sum = 0.0;
    size_t npix = (size_t)out_w * (size_t)out_h;
    for (size_t i = 0; i < npix; i++) {
        float cr = lin[i * 3u + 0u] * inv_rb;
        float cg = lin[i * 3u + 1u] * inv_g;
        float cb = lin[i * 3u + 2u] * inv_rb;
        lin[i * 3u + 0u] = cr;
        lin[i * 3u + 1u] = cg;
        lin[i * 3u + 2u] = cb;
        y_sum += (double)(0.2126f * cr * s->raw_wb_shot[0] +
                          0.7152f * cg * s->raw_wb_shot[1] +
                          0.0722f * cb * s->raw_wb_shot[2]);
    }
    float mean_y = (float)(y_sum / (double)npix);
    s->raw_base_scale = pvc02v_isp_clampf(0.18f / fmaxf(mean_y, 0.01f), 1.2f, 3.0f);
    s->raw_scene_ev100 = 13.64f; /* P1021104.RW2: 1/800s F5.6 ISO 200 -> EV100=13.64 */

    g_free(s->raw_lin_rgb);
    s->raw_lin_rgb = lin;
    s->raw_w = out_w;
    s->raw_h = out_h;
    s->raw_loaded = true;

    /* Precompute 48x36 box-averaged linear sensor grid for Venus ISP AE DMA */
    g_free(s->raw_grid48_rgb);
    s->raw_grid48_rgb = g_malloc0(48u * 36u * 3u * sizeof(float));
    for (int zy = 0; zy < 36; zy++) {
        int y0 = (zy * out_h) / 36;
        int y1 = ((zy + 1) * out_h) / 36;
        if (y1 <= y0) { y1 = y0 + 1; }
        for (int zx = 0; zx < 48; zx++) {
            int x0 = (zx * out_w) / 48;
            int x1 = ((zx + 1) * out_w) / 48;
            if (x1 <= x0) { x1 = x0 + 1; }
            double sr = 0.0, sg = 0.0, sb = 0.0;
            int cnt = 0;
            for (int y = y0; y < y1 && y < out_h; y++) {
                const float *row = lin + (size_t)y * (size_t)out_w * 3u;
                for (int x = x0; x < x1 && x < out_w; x++) {
                    sr += row[x * 3 + 0];
                    sg += row[x * 3 + 1];
                    sb += row[x * 3 + 2];
                    cnt++;
                }
            }
            float inv = (cnt > 0) ? (1.0f / (float)cnt) : 0.0f;
            float *dst = s->raw_grid48_rgb + ((size_t)zy * 48u + (size_t)zx) * 3u;
            dst[0] = (float)(sr * (double)inv);
            dst[1] = (float)(sg * (double)inv);
            dst[2] = (float)(sb * (double)inv);
        }
    }

    s->ae_dma_valid = false;
    if (have_stat && cache_path) {
        FILE *cf = fopen(cache_path, "wb");
        if (cf) {
            Pvc02vRw2CacheHdr hdr;
            memset(&hdr, 0, sizeof(hdr));
            hdr.magic = PVC02V_RW2_CACHE_MAGIC;
            hdr.version = PVC02V_RW2_CACHE_VER;
            hdr.fsize = (uint64_t)st.st_size;
            hdr.mtime_sec = (int64_t)st.st_mtime;
            hdr.head_fnv = head_hash;
            hdr.out_w = out_w;
            hdr.out_h = out_h;
            hdr.sensor_w = sensor_w;
            hdr.sensor_h = sensor_h;
            hdr.cfa = cfa;
            memcpy(hdr.wb_shot, s->raw_wb_shot, sizeof(hdr.wb_shot));
            memcpy(hdr.wb_presets, s->raw_wb_presets, sizeof(hdr.wb_presets));
            hdr.base_scale = s->raw_base_scale;
            hdr.scene_ev100 = s->raw_scene_ev100;
            size_t lin_cnt = (size_t)out_w * (size_t)out_h * 3u;
            size_t grid_cnt = 48u * 36u * 3u;
            (void)fwrite(&hdr, sizeof(hdr), 1, cf);
            (void)fwrite(s->raw_lin_rgb, sizeof(float), lin_cnt, cf);
            (void)fwrite(s->raw_grid48_rgb, sizeof(float), grid_cnt, cf);
            fclose(cf);
        }
    }
    g_free(cache_path);

    fprintf(stderr,
            "[raw_isp] loaded %s (%dx%d -> %dx%d linear RGB, cfa=%d, "
            "wb=%.2f/%.2f/%.2f, scale=%.2f, ev100=%.2f)\n",
            path, sensor_w, sensor_h, out_w, out_h, cfa,
            s->raw_wb_shot[0], s->raw_wb_shot[1], s->raw_wb_shot[2],
            s->raw_base_scale, s->raw_scene_ev100);

    g_free(buf);
    return true;
}

/* ---- Live firmware settings reader & APEX AE solver --------------------- */

typedef struct Pvc02vIspParams {
    uint8_t mode;          /* 0x0613810C: 0x10=A, 0x11=S, 0x12=M, etc. */
    uint8_t ev_raw;        /* 0x0613B76F: 0..30 (15 = 0 EV) */
    uint8_t iso_idx;       /* 0x0613B580: 0=AUTO, 1=iISO, 2..32=fixed */
    uint8_t wb_mode;       /* 0x06138111 */
    int16_t wb_ab;         /* 0x06138120: -9..+9 */
    int16_t wb_gm;         /* 0x06138122: -9..+9 */
    uint16_t wb_kelvin;    /* 0x061387A8: 2500..10000 */
    uint8_t style;         /* 0x06138152: 0..6, 0x10 */
    uint8_t sub[7];        /* 0x06138149..0x0613814F */
    uint16_t aspect;       /* 0x06138470: 0x0100=4:3..0x0400=1:1 */
    uint32_t zebra_mode;   /* 0x05EC419C */
    uint32_t zebra_thresh; /* 0x05EC41A4 */
    int16_t av_cur;        /* 0x061381FA */
    int16_t av_man;        /* 0x0613B772 */
    int16_t tv_man;        /* 0x0613B774 */
    /* Solved AE outputs */
    int16_t out_av_q8;
    int16_t out_tv_q8;
    int16_t out_evd;
    uint32_t out_iso;
    uint8_t out_warn;
    float visual_ev;
} Pvc02vIspParams;

static uint32_t pvc02v_isp_iso_from_idx(uint8_t idx)
{
    static const uint32_t tbl[33] = {
        0, 0, 50, 64, 80, 100, 125, 160, 200, 250, 320, 400, 500, 640,
        800, 1000, 1250, 1600, 2000, 2500, 3200, 4000, 5000, 6400, 8000,
        8000, 10000, 12800, 12800, 16000, 20000, 25600, 25600
    };
    return (idx < ARRAY_SIZE(tbl)) ? tbl[idx] : 200u;
}

static uint32_t pvc02v_isp_quantize_auto_iso(float target_iso)
{
    static const uint32_t steps[13] = {
        200, 250, 320, 400, 500, 640, 800, 1000, 1250, 1600, 2000, 2500, 3200
    };
    for (size_t i = 0; i < ARRAY_SIZE(steps); i++) {
        if ((float)steps[i] >= target_iso * 0.94f) {
            return steps[i];
        }
    }
    return 3200u;
}

static int16_t pvc02v_isp_quantize_q8(float ev_stops)
{
    int third = (int)llroundf(ev_stops * 3.0f);
    return (int16_t)llroundf((float)third * 256.0f / 3.0f);
}

static void pvc02v_isp_read_params(PVC02VState *s, Pvc02vIspParams *p)
{
    const uint8_t *ram = s->ram_ptr;
    memset(p, 0, sizeof(*p));
    p->ev_raw = 15;
    p->wb_kelvin = 5500;
    p->style = 0;
    memset(p->sub, 5, 6);
    p->sub[4] = 0;
    p->sub[6] = 0;
    p->aspect = 0x0100u;
    p->av_cur = 0x0300;
    p->av_man = 0x0300;
    p->tv_man = 0x0700;

    if (!ram) {
        return;
    }

    p->mode = ram[0x0613810Cu];
    uint8_t evr = ram[0x0613B76Fu];
    if (evr <= 30u) {
        p->ev_raw = evr;
    } else if (s->exp_dial >= 0 && s->exp_dial <= 18) {
        p->ev_raw = (uint8_t)(s->exp_dial + 6);
    }
    p->iso_idx = ram[0x0613B580u];
    p->wb_mode = ram[0x06138111u];
    memcpy(&p->wb_ab, ram + 0x06138120u, 2);
    memcpy(&p->wb_gm, ram + 0x06138122u, 2);
    if (p->wb_ab < -9) { p->wb_ab = -9; } else if (p->wb_ab > 9) { p->wb_ab = 9; }
    if (p->wb_gm < -9) { p->wb_gm = -9; } else if (p->wb_gm > 9) { p->wb_gm = 9; }
    memcpy(&p->wb_kelvin, ram + 0x061387A8u, 2);
    if (p->wb_kelvin < 2500u || p->wb_kelvin > 10000u) {
        p->wb_kelvin = 5500u;
    }

    p->style = ram[0x06138152u];
    memcpy(p->sub, ram + 0x06138149u, 7);
    memcpy(&p->aspect, ram + 0x06138470u, 2);
    if (p->aspect != 0x0100u && p->aspect != 0x0200u &&
        p->aspect != 0x0300u && p->aspect != 0x0400u) {
        p->aspect = 0x0100u;
    }

    memcpy(&p->av_cur, ram + 0x061381FAu, 2);
    memcpy(&p->av_man, ram + 0x0613B772u, 2);
    memcpy(&p->tv_man, ram + 0x0613B774u, 2);
    memcpy(&p->zebra_mode, ram + 0x05EC419Cu, 4);
    memcpy(&p->zebra_thresh, ram + 0x05EC41A4u, 4);
}

static void pvc02v_isp_solve_ae(const PVC02VState *s, Pvc02vIspParams *p)
{
    Pvc02vNovaIspMbox nb;
    bool has_nb = pvc02v_nova_isp_get(s, &nb);
    uint32_t iso_lo = (has_nb && nb.ae_iso_lo >= 100u && nb.ae_iso_lo <= 3200u) ? nb.ae_iso_lo : 200u;
    uint32_t iso_hi = (has_nb && nb.ae_iso_hi >= 200u && nb.ae_iso_hi <= 25600u) ? nb.ae_iso_hi : 3200u;
    if (iso_hi < iso_lo) { iso_hi = iso_lo; }
    float min_tv = (has_nb && nb.ae_minss >= 1u && nb.ae_minss <= 43u)
        ? ((float)(43 - (int)nb.ae_minss) / 3.0f)
        : 5.91f;
    float expo_ofs_ev = has_nb ? ((float)nb.ae_expo_ofs / 6.0f) : 0.0f;

    float ev_comp = (float)((int)p->ev_raw - 15) / 3.0f;
    float ev_eff = s->raw_scene_ev100 - ev_comp - expo_ofs_ev;
    bool auto_iso = (p->iso_idx <= 1u);
    uint32_t iso = auto_iso ? iso_lo : pvc02v_isp_iso_from_idx(p->iso_idx);
    if (iso == 0u) {
        iso = iso_lo;
    }

    float av_ev = 3.0f; /* F2.8 fallback */
    int16_t raw_av = (p->mode == 0x10u || p->mode == 0x12u) ? p->av_man : p->av_cur;
    if (raw_av >= 0x0100 && raw_av <= 0x0A00) {
        av_ev = (float)raw_av / 256.0f;
    } else if (p->av_cur >= 0x0100 && p->av_cur <= 0x0A00) {
        av_ev = (float)p->av_cur / 256.0f;
    }
    av_ev = pvc02v_isp_clampf(av_ev, 3.0f, 9.0f);

    float tv_ev = 9.0f;
    if (p->mode == 0x11u || p->mode == 0x12u) {
        tv_ev = (p->tv_man != 0x4000 && p->tv_man >= -0x0600 && p->tv_man <= 0x0E00)
            ? ((float)p->tv_man / 256.0f)
            : 7.0f;
    }

    float sv_rel = log2f((float)iso / 100.0f);

    if (p->mode == 0x10u) {
        /* A (Aperture Priority) */
        tv_ev = ev_eff + sv_rel - av_ev;
        if (auto_iso && tv_ev < min_tv) {
            float need_iso = (float)iso_lo * exp2f(min_tv - tv_ev);
            need_iso = pvc02v_isp_clampf(need_iso, (float)iso_lo, (float)iso_hi);
            iso = pvc02v_isp_quantize_auto_iso(need_iso);
            if (iso < iso_lo) { iso = iso_lo; }
            if (iso > iso_hi) { iso = iso_hi; }
            sv_rel = log2f((float)iso / 100.0f);
            tv_ev = ev_eff + sv_rel - av_ev;
        }
        float req_tv = tv_ev;
        tv_ev = pvc02v_isp_clampf(tv_ev, -6.0f, 12.0f);
        p->out_av_q8 = pvc02v_isp_quantize_q8(av_ev);
        p->out_tv_q8 = pvc02v_isp_quantize_q8(tv_ev);
        p->out_evd = 0;
        p->visual_ev = pvc02v_isp_clampf(ev_comp + (req_tv - tv_ev), -4.5f, 4.5f);
        p->out_warn = (fabsf(req_tv - tv_ev) > 0.35f) ? 2u : 0u;
    } else if (p->mode == 0x11u) {
        /* S (Shutter Priority) */
        av_ev = ev_eff + sv_rel - tv_ev;
        if (auto_iso && (av_ev < 3.0f || av_ev > 9.0f)) {
            float clamped = pvc02v_isp_clampf(av_ev, 3.0f, 9.0f);
            float need_iso = (float)iso * exp2f(clamped - av_ev);
            need_iso = pvc02v_isp_clampf(need_iso, (float)iso_lo, (float)iso_hi);
            iso = pvc02v_isp_quantize_auto_iso(need_iso);
            if (iso < iso_lo) { iso = iso_lo; }
            if (iso > iso_hi) { iso = iso_hi; }
            sv_rel = log2f((float)iso / 100.0f);
            av_ev = ev_eff + sv_rel - tv_ev;
        }
        float req_av = av_ev;
        av_ev = pvc02v_isp_clampf(av_ev, 3.0f, 9.0f);
        p->out_av_q8 = pvc02v_isp_quantize_q8(av_ev);
        p->out_tv_q8 = pvc02v_isp_quantize_q8(tv_ev);
        p->out_evd = 0;
        p->visual_ev = pvc02v_isp_clampf(ev_comp + (req_av - av_ev), -4.5f, 4.5f);
        p->out_warn = (fabsf(req_av - av_ev) > 0.35f) ? 2u : 0u;
    } else if (p->mode == 0x12u) {
        /* M (Manual): respect NOVA Exposure Comp in M (ecm_on) with Auto ISO */
        float m_ev_eff = (has_nb && nb.ecm_on) ? ev_eff : (s->raw_scene_ev100 - expo_ofs_ev);
        if (auto_iso) {
            float need_iso = 100.0f * exp2f((av_ev + tv_ev) - m_ev_eff);
            need_iso = pvc02v_isp_clampf(need_iso, (float)iso_lo, (float)iso_hi);
            iso = pvc02v_isp_quantize_auto_iso(need_iso);
            if (iso < iso_lo) { iso = iso_lo; }
            if (iso > iso_hi) { iso = iso_hi; }
        }
        float meter_err = (s->raw_scene_ev100 + log2f((float)iso / 100.0f)) -
                          (av_ev + tv_ev);
        int evd = (int)llroundf(meter_err * 3.0f);
        if (evd < -9) { evd = -9; } else if (evd > 9) { evd = 9; }
        p->out_av_q8 = pvc02v_isp_quantize_q8(av_ev);
        p->out_tv_q8 = pvc02v_isp_quantize_q8(tv_ev);
        p->out_evd = (int16_t)evd;
        p->visual_ev = pvc02v_isp_clampf(meter_err, -4.5f, 4.5f);
        p->out_warn = (fabsf(meter_err) > 3.0f) ? 2u : 0u;
    } else {
        /* P / iA / Auto */
        av_ev = pvc02v_isp_clampf((ev_eff - 4.0f) * 0.45f, 3.0f, 8.0f);
        tv_ev = ev_eff + sv_rel - av_ev;
        if (auto_iso && tv_ev < 5.91f) {
            float need_iso = 200.0f * exp2f(5.91f - tv_ev);
            iso = pvc02v_isp_quantize_auto_iso(need_iso);
            sv_rel = log2f((float)iso / 100.0f);
            tv_ev = ev_eff + sv_rel - av_ev;
        }
        float req_tv = tv_ev;
        tv_ev = pvc02v_isp_clampf(tv_ev, -6.0f, 12.0f);
        p->out_av_q8 = pvc02v_isp_quantize_q8(av_ev);
        p->out_tv_q8 = pvc02v_isp_quantize_q8(tv_ev);
        p->out_evd = 0;
        p->visual_ev = pvc02v_isp_clampf(ev_comp + (req_tv - tv_ev), -4.5f, 4.5f);
        p->out_warn = (fabsf(req_tv - tv_ev) > 0.35f) ? 2u : 0u;
    }

    p->out_iso = iso;
}

static void pvc02v_isp_compute_wb(const PVC02VState *s, const Pvc02vIspParams *p,
                                  float out_wb[3])
{
    out_wb[0] = s->raw_wb_shot[0];
    out_wb[1] = s->raw_wb_shot[1];
    out_wb[2] = s->raw_wb_shot[2];

    switch (p->wb_mode) {
    case 0x00u: /* AWB */
        break;
    case 0x1Au: /* AWBc */
        out_wb[0] *= 1.04f;
        out_wb[2] *= 0.96f;
        break;
    case 0x01u: /* Daylight */
        memcpy(out_wb, s->raw_wb_presets[0], 3 * sizeof(float));
        break;
    case 0x02u: /* Cloudy */
        memcpy(out_wb, s->raw_wb_presets[1], 3 * sizeof(float));
        break;
    case 0x0Cu: /* Shade */
        memcpy(out_wb, s->raw_wb_presets[2], 3 * sizeof(float));
        break;
    case 0x03u: /* Incandescent */
        memcpy(out_wb, s->raw_wb_presets[3], 3 * sizeof(float));
        break;
    case 0x05u: /* Flash */
        memcpy(out_wb, s->raw_wb_presets[4], 3 * sizeof(float));
        break;
    case 0x0Du: /* Kelvin K1..K4 */
    case 0x0Eu:
    case 0x0Fu:
    case 0x10u: {
        /* Piecewise mired interpolation across Tungsten(3200K) - Daylight(5500K) - Shade(7500K) */
        float m = 1000000.0f / (float)p->wb_kelvin;
        const float m_tung = 1000000.0f / 3200.0f;
        const float m_day  = 1000000.0f / 5500.0f;
        const float m_shd  = 1000000.0f / 7500.0f;
        if (m >= m_day) {
            float t = (m - m_day) / (m_tung - m_day);
            out_wb[0] = s->raw_wb_presets[0][0] + t * (s->raw_wb_presets[3][0] - s->raw_wb_presets[0][0]);
            out_wb[2] = s->raw_wb_presets[0][2] + t * (s->raw_wb_presets[3][2] - s->raw_wb_presets[0][2]);
        } else {
            float t = (m_day - m) / (m_day - m_shd);
            out_wb[0] = s->raw_wb_presets[0][0] + t * (s->raw_wb_presets[2][0] - s->raw_wb_presets[0][0]);
            out_wb[2] = s->raw_wb_presets[0][2] + t * (s->raw_wb_presets[2][2] - s->raw_wb_presets[0][2]);
        }
        out_wb[0] = pvc02v_isp_clampf(out_wb[0], 1.1f, 3.6f);
        out_wb[2] = pvc02v_isp_clampf(out_wb[2], 1.1f, 3.6f);
        break;
    }
    default:
        break;
    }

    if (p->wb_ab != 0) {
        float ab = (float)p->wb_ab;
        out_wb[0] *= powf(1.035f, ab);
        out_wb[2] *= powf(1.035f, -ab);
    }
    if (p->wb_gm != 0) {
        out_wb[1] *= powf(1.028f, (float)p->wb_gm);
    }
}

/* ---- sRGB gamma LUT (with highlight rolloff folded in) & Fast 33^3 ISP --- */

#define PVC02V_SRGB_LUT_MAX 16384
static uint8_t g_pvc02v_srgb_lut[PVC02V_SRGB_LUT_MAX + 1];
static uint8_t g_pvc02v_lut33_i0[256];
static uint16_t g_pvc02v_lut33_f[256];
static bool g_pvc02v_srgb_lut_ready;

static void pvc02v_isp_init_lut(void)
{
    if (g_pvc02v_srgb_lut_ready) {
        return;
    }
    for (int i = 0; i <= PVC02V_SRGB_LUT_MAX; i++) {
        float lin = (float)i * (1.0f / 4096.0f);
        if (lin > 0.78f) {
            float over = lin - 0.78f;
            lin = 0.78f + 0.22f * (over / (over + 0.22f));
        }
        float out = (lin <= 0.0031308f)
            ? (12.92f * lin)
            : (1.055f * powf(lin, 1.0f / 2.4f) - 0.055f);
        int v = (int)(pvc02v_isp_clampf(out, 0.0f, 1.0f) * 255.0f + 0.5f);
        g_pvc02v_srgb_lut[i] = (uint8_t)v;
    }
    for (int v = 0; v < 256; v++) {
        if (v < 248) {
            g_pvc02v_lut33_i0[v] = (uint8_t)(v >> 3);
            g_pvc02v_lut33_f[v]  = (uint16_t)((v & 7) << 5); /* 0..224 / 256 */
        } else {
            g_pvc02v_lut33_i0[v] = 31u;
            g_pvc02v_lut33_f[v]  = (uint16_t)(((v - 248) * 256 + 3) / 7);
        }
    }
    g_pvc02v_lut33_f[255] = 256u;
    g_pvc02v_srgb_lut_ready = true;
}

static inline uint8_t pvc02v_isp_lin_to_srgb8(float lin)
{
    int idx = (int)(lin * 4096.0f + 0.5f);
    if (idx <= 0) {
        return 0;
    }
    if (idx >= PVC02V_SRGB_LUT_MAX) {
        return g_pvc02v_srgb_lut[PVC02V_SRGB_LUT_MAX];
    }
    return g_pvc02v_srgb_lut[idx];
}

typedef struct Pvc02vIspGrade {
    float m[3][3];
    float sat;
    float contrast;
    bool is_mono;
    float skin_warm;
    float hue_shift;
    float mw[3];
    int grain_lvl;
    double sx0;
    double sy0;
    double src_cw;
    double src_ch;
} Pvc02vIspGrade;

static void pvc02v_raw_isp_prepare_grade(const PVC02VState *s,
                                         const Pvc02vIspParams *p,
                                         Pvc02vIspGrade *g)
{
    /* DC-GX9 calibrated CamRGB_wb -> Linear sRGB matrix */
    static const float cam2srgb[3][3] = {
        {  1.73074f, -0.48821f, -0.24253f },
        { -0.19365f,  1.53157f, -0.33792f },
        {  0.00734f, -0.49587f,  1.48853f },
    };

    float wb[3];
    pvc02v_isp_compute_wb(s, p, wb);
    float gain = exp2f(p->visual_ev) * s->raw_base_scale;

    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            g->m[r][c] = cam2srgb[r][c] * wb[c] * gain;
        }
    }

    g->sat = 1.0f;
    g->contrast = 1.0f;
    g->is_mono = false;
    g->skin_warm = 0.0f;
    switch (p->style) {
    case 0x00u: g->sat = 1.05f; g->contrast = 1.05f; break; /* STD */
    case 0x01u: g->sat = 1.32f; g->contrast = 1.20f; break; /* VIVD */
    case 0x02u: g->sat = 0.90f; g->contrast = 0.92f; break; /* NAT */
    case 0x03u: g->is_mono = true; g->contrast = 1.10f; break; /* MONO */
    case 0x04u: g->is_mono = true; g->contrast = 1.24f; break; /* L.MONO */
    case 0x10u: g->is_mono = true; g->contrast = 1.38f; break; /* L.MONO D */
    case 0x05u: g->sat = 1.18f; g->contrast = 1.12f; break; /* SCNY */
    case 0x06u: g->sat = 0.96f; g->contrast = 0.96f; g->skin_warm = 0.04f; break; /* PORT */
    default: break;
    }

    if (p->sub[0] <= 10u) {
        g->contrast *= powf(1.07f, (float)((int)p->sub[0] - 5));
    }
    if (!g->is_mono && p->sub[2] <= 10u) {
        g->sat = pvc02v_isp_clampf(g->sat + 0.10f * (float)((int)p->sub[2] - 5), 0.1f, 2.2f);
    }
    g->hue_shift = (p->sub[5] <= 10u) ? (0.015f * (float)((int)p->sub[5] - 5)) : 0.0f;

    g->mw[0] = 0.299f;
    g->mw[1] = 0.587f;
    g->mw[2] = 0.114f;
    if (g->is_mono) {
        switch (p->sub[4]) {
        case 1u: g->mw[0] = 0.42f; g->mw[1] = 0.53f; g->mw[2] = 0.05f; break; /* YE */
        case 2u: g->mw[0] = 0.55f; g->mw[1] = 0.40f; g->mw[2] = 0.05f; break; /* OR */
        case 3u: g->mw[0] = 0.72f; g->mw[1] = 0.23f; g->mw[2] = 0.05f; break; /* R */
        case 4u: g->mw[0] = 0.15f; g->mw[1] = 0.75f; g->mw[2] = 0.10f; break; /* G */
        default: break;
        }
    }
    g->grain_lvl = (g->is_mono && p->sub[6] <= 3u) ? (int)p->sub[6] : 0;

    g->sx0 = 0.0;
    g->sy0 = 0.0;
    g->src_cw = (double)s->raw_w;
    g->src_ch = (double)s->raw_h;
    switch (p->aspect) {
    case 0x0200u: /* 3:2 */
        g->src_ch = (double)s->raw_h * 8.0 / 9.0;
        g->sy0 = ((double)s->raw_h - g->src_ch) * 0.5;
        break;
    case 0x0300u: /* 16:9 */
        g->src_ch = (double)s->raw_h * 0.75;
        g->sy0 = ((double)s->raw_h - g->src_ch) * 0.5;
        break;
    case 0x0400u: /* 1:1 */
        g->src_cw = (double)s->raw_h;
        if (g->src_cw > (double)s->raw_w) { g->src_cw = (double)s->raw_w; }
        g->sx0 = ((double)s->raw_w - g->src_cw) * 0.5;
        break;
    default:
        break;
    }
}

typedef struct Pvc02vBakeLutCtx {
    const PVC02VState *s;
    const Pvc02vIspGrade *g;
    const Pvc02vNovaIspMbox *nova_ng;
    const float *nova_tone_ptr;
    uint16_t *post_lut; /* 33 * 33 * 33 * 3, Q4 (0..4080) */
} Pvc02vBakeLutCtx;

static void pvc02v_bake_post_lut_slice(size_t ir, void *opaque)
{
    Pvc02vBakeLutCtx *c = opaque;
    const PVC02VState *s = c->s;
    const Pvc02vIspGrade *g = c->g;
    const float rf0 = (ir == 32u) ? 255.0f : (float)(ir * 8u);

    for (size_t ig = 0; ig < 33u; ig++) {
        const float gf0 = (ig == 32u) ? 255.0f : (float)(ig * 8u);
        for (size_t ib = 0; ib < 33u; ib++) {
            float r8f = rf0;
            float g8f = gf0;
            float b8f = (ib == 32u) ? 255.0f : (float)(ib * 8u);

            if (g->contrast != 1.0f) {
                r8f = (r8f - 127.5f) * g->contrast + 127.5f;
                g8f = (g8f - 127.5f) * g->contrast + 127.5f;
                b8f = (b8f - 127.5f) * g->contrast + 127.5f;
            }
            float lum = 0.299f * r8f + 0.587f * g8f + 0.114f * b8f;
            if (g->sat != 1.0f) {
                r8f = lum + (r8f - lum) * g->sat;
                g8f = lum + (g8f - lum) * g->sat;
                b8f = lum + (b8f - lum) * g->sat;
            }
            if (g->skin_warm != 0.0f) {
                r8f *= (1.0f + g->skin_warm);
                b8f *= (1.0f - g->skin_warm * 0.8f);
            }
            if (g->hue_shift != 0.0f) {
                r8f += g->hue_shift * 255.0f;
                g8f -= g->hue_shift * 255.0f * 0.5f;
            }
            if (s->lut3d_size >= 2 && s->lut3d_data) {
                float fr = pvc02v_isp_clampf(r8f, 0.0f, 255.0f) * (1.0f / 255.0f);
                float fg = pvc02v_isp_clampf(g8f, 0.0f, 255.0f) * (1.0f / 255.0f);
                float fb = pvc02v_isp_clampf(b8f, 0.0f, 255.0f) * (1.0f / 255.0f);
                pvc02v_lut3d_apply_tetra(s, &fr, &fg, &fb);
                r8f = fr * 255.0f;
                g8f = fg * 255.0f;
                b8f = fb * 255.0f;
            }
            if (c->nova_ng) {
                pvc02v_nova_isp_apply(c->nova_ng, c->nova_tone_ptr,
                                      &r8f, &g8f, &b8f, 0, 0);
            }
            int qr = (int)(pvc02v_isp_clampf(r8f, 0.0f, 255.0f) * 16.0f + 0.5f);
            int qg = (int)(pvc02v_isp_clampf(g8f, 0.0f, 255.0f) * 16.0f + 0.5f);
            int qb = (int)(pvc02v_isp_clampf(b8f, 0.0f, 255.0f) * 16.0f + 0.5f);
            uint16_t *dst = c->post_lut + ((ir * 33u + ig) * 33u + ib) * 3u;
            dst[0] = (uint16_t)qr;
            dst[1] = (uint16_t)qg;
            dst[2] = (uint16_t)qb;
        }
    }
}

#define PVC02V_ISP_STRIPES 16

typedef struct Pvc02vIspRenderCtx {
    const float *lin;
    int rw;
    int rh;
    const Pvc02vIspGrade *g;
    const uint16_t *post_lut;
    uint8_t nova_grain;
    uint32_t *out_fb;
    int out_stride;
    int dst_x0;
    int dst_w;
    int dst_h;
    const int *x0_tab;
    const int *x1_tab;
    const float *wx_tab;
    const int *y0_tab;
    const int *y1_tab;
    const float *wy_tab;
    bool want_hist;
    uint32_t stripe_hist[PVC02V_ISP_STRIPES][128];
} Pvc02vIspRenderCtx;

static void pvc02v_raw_isp_render_stripe(size_t stripe, void *opaque)
{
    Pvc02vIspRenderCtx *rc = opaque;
    const int dst_h = rc->dst_h;
    const int y_start = (int)((stripe * (size_t)dst_h) / PVC02V_ISP_STRIPES);
    const int y_end   = (int)(((stripe + 1u) * (size_t)dst_h) / PVC02V_ISP_STRIPES);
    if (y_start >= y_end) {
        return;
    }

    const float *lin = rc->lin;
    const int rw = rc->rw;
    const Pvc02vIspGrade *g = rc->g;
    const uint16_t *post_lut = rc->post_lut;
    const int dst_x0 = rc->dst_x0;
    const int dst_w = rc->dst_w;
    const int out_stride = rc->out_stride;
    const uint8_t nova_grain = rc->nova_grain;
    uint32_t *lhist = rc->want_hist ? rc->stripe_hist[stripe] : NULL;
    if (lhist) {
        memset(lhist, 0, 128 * sizeof(uint32_t));
    }

    const float m00 = g->m[0][0], m01 = g->m[0][1], m02 = g->m[0][2];
    const float m10 = g->m[1][0], m11 = g->m[1][1], m12 = g->m[1][2];
    const float m20 = g->m[2][0], m21 = g->m[2][1], m22 = g->m[2][2];

    for (int y = y_start; y < y_end; y++) {
        uint32_t *drow = rc->out_fb + (size_t)y * (size_t)out_stride;
        if (dst_x0 > 0) {
            memset(drow, 0, (size_t)dst_x0 * sizeof(uint32_t));
        }
        if (dst_x0 + dst_w < out_stride) {
            memset(drow + dst_x0 + dst_w, 0,
                   (size_t)(out_stride - (dst_x0 + dst_w)) * sizeof(uint32_t));
        }

        const int y0 = rc->y0_tab[y];
        const int y1 = rc->y1_tab[y];
        const float wy = rc->wy_tab[y];
        const float iwy = 1.0f - wy;
        const float *rrow0 = lin + (size_t)y0 * (size_t)rw * 3u;
        const float *rrow1 = lin + (size_t)y1 * (size_t)rw * 3u;

        if (g->is_mono) {
            for (int dx = 0; dx < dst_w; dx++) {
                const int x = dst_x0 + dx;
                const float wx = rc->wx_tab[dx];
                const float iwx = 1.0f - wx;
                const float w00 = iwx * iwy, w10 = wx * iwy;
                const float w01 = iwx * wy,  w11 = wx * wy;
                const float *p00 = rrow0 + (size_t)rc->x0_tab[dx] * 3u;
                const float *p10 = rrow0 + (size_t)rc->x1_tab[dx] * 3u;
                const float *p01 = rrow1 + (size_t)rc->x0_tab[dx] * 3u;
                const float *p11 = rrow1 + (size_t)rc->x1_tab[dx] * 3u;

                const float c0 = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
                const float c1 = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
                const float c2 = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;

                const float r8f = (float)pvc02v_isp_lin_to_srgb8(m00 * c0 + m01 * c1 + m02 * c2);
                const float g8f = (float)pvc02v_isp_lin_to_srgb8(m10 * c0 + m11 * c1 + m12 * c2);
                const float b8f = (float)pvc02v_isp_lin_to_srgb8(m20 * c0 + m21 * c1 + m22 * c2);

                float lum = g->mw[0] * r8f + g->mw[1] * g8f + g->mw[2] * b8f;
                lum = (lum - 127.5f) * g->contrast + 127.5f;
                if (g->grain_lvl > 0) {
                    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
                    h = (h ^ (h >> 13)) * 1274126177u;
                    lum += ((float)((h >> 16) & 0xFFu) / 127.5f - 1.0f) *
                           (float)(g->grain_lvl * 5);
                }
                int iv = (int)(pvc02v_isp_clampf(lum, 0.0f, 255.0f) + 0.5f);
                drow[x] = ((uint32_t)iv << 16) | ((uint32_t)iv << 8) | (uint32_t)iv;
                if (lhist) {
                    lhist[iv >> 1]++;
                }
            }
        } else {
            const int grain_mul = (int)nova_grain * 11; /* *5.5 in Q1 -> (.. * 11) >> 8 */
            for (int dx = 0; dx < dst_w; dx++) {
                const int x = dst_x0 + dx;
                const float wx = rc->wx_tab[dx];
                const float iwx = 1.0f - wx;
                const float w00 = iwx * iwy, w10 = wx * iwy;
                const float w01 = iwx * wy,  w11 = wx * wy;
                const float *p00 = rrow0 + (size_t)rc->x0_tab[dx] * 3u;
                const float *p10 = rrow0 + (size_t)rc->x1_tab[dx] * 3u;
                const float *p01 = rrow1 + (size_t)rc->x0_tab[dx] * 3u;
                const float *p11 = rrow1 + (size_t)rc->x1_tab[dx] * 3u;

                const float c0 = p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11;
                const float c1 = p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11;
                const float c2 = p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11;

                const uint8_t r8 = pvc02v_isp_lin_to_srgb8(m00 * c0 + m01 * c1 + m02 * c2);
                const uint8_t g8 = pvc02v_isp_lin_to_srgb8(m10 * c0 + m11 * c1 + m12 * c2);
                const uint8_t b8 = pvc02v_isp_lin_to_srgb8(m20 * c0 + m21 * c1 + m22 * c2);

                /* Fast pure-integer trilinear lookup in pre-baked 33x33x33 Q4 LUT */
                const uint32_t ir0 = g_pvc02v_lut33_i0[r8];
                const uint32_t ig0 = g_pvc02v_lut33_i0[g8];
                const uint32_t ib0 = g_pvc02v_lut33_i0[b8];
                const uint32_t fr  = g_pvc02v_lut33_f[r8];
                const uint32_t fg  = g_pvc02v_lut33_f[g8];
                const uint32_t fb  = g_pvc02v_lut33_f[b8];
                const uint32_t ifr = 256u - fr, ifg = 256u - fg, ifb = 256u - fb;

                const uint16_t *base00 = post_lut + ((ir0 * 33u + ig0) * 33u + ib0) * 3u;
                const uint16_t *base01 = base00 + 33u * 3u;
                const uint16_t *base10 = base00 + 33u * 33u * 3u;
                const uint16_t *base11 = base10 + 33u * 3u;

                const uint64_t w00_rg = (uint64_t)(ifr * ifg);
                const uint64_t w01_rg = (uint64_t)(ifr * fg);
                const uint64_t w10_rg = (uint64_t)(fr  * ifg);
                const uint64_t w11_rg = (uint64_t)(fr  * fg);

                uint64_t acc_r = (w00_rg * (base00[0] * ifb + base00[3] * fb) +
                                  w01_rg * (base01[0] * ifb + base01[3] * fb) +
                                  w10_rg * (base10[0] * ifb + base10[3] * fb) +
                                  w11_rg * (base11[0] * ifb + base11[3] * fb));
                uint64_t acc_g = (w00_rg * (base00[1] * ifb + base00[4] * fb) +
                                  w01_rg * (base01[1] * ifb + base01[4] * fb) +
                                  w10_rg * (base10[1] * ifb + base10[4] * fb) +
                                  w11_rg * (base11[1] * ifb + base11[4] * fb));
                uint64_t acc_b = (w00_rg * (base00[2] * ifb + base00[5] * fb) +
                                  w01_rg * (base01[2] * ifb + base01[5] * fb) +
                                  w10_rg * (base10[2] * ifb + base10[5] * fb) +
                                  w11_rg * (base11[2] * ifb + base11[5] * fb));

                int ir = (int)((acc_r + (1ULL << 27)) >> 28);
                int ig = (int)((acc_g + (1ULL << 27)) >> 28);
                int ib = (int)((acc_b + (1ULL << 27)) >> 28);

                if (grain_mul > 0) {
                    uint32_t h = (uint32_t)(x * 374761393u + y * 668265263u + 1442695041u);
                    h = (h ^ (h >> 13)) * 1274126177u;
                    int n = (((int)(h >> 24) - 128) * grain_mul) >> 8;
                    ir += n; ig += n; ib += n;
                    if (ir < 0) ir = 0; else if (ir > 255) ir = 255;
                    if (ig < 0) ig = 0; else if (ig > 255) ig = 255;
                    if (ib < 0) ib = 0; else if (ib > 255) ib = 255;
                }

                drow[x] = ((uint32_t)ir << 16) | ((uint32_t)ig << 8) | (uint32_t)ib;
                if (lhist) {
                    int iy = (77 * ir + 150 * ig + 29 * ib) >> 8;
                    lhist[(iy > 255 ? 255 : iy) >> 1]++;
                }
            }
        }
    }
}

static inline uint32_t pvc02v_nd_mix32(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t h = a * 0x9E3779B1u ^ b * 0x85EBCA77u ^ c * 0xC2B2AE3Du ^ d * 0x27D4EB2Fu;
    h ^= h >> 15;
    h *= 0x85EBCA77u;
    h ^= h >> 13;
    h *= 0xC2B2AE3Du;
    return h ^ (h >> 16);
}

static float pvc02v_nd_val_noise(float x, float y)
{
    int xi = (int)floorf(x);
    int yi = (int)floorf(y);
    float fx = x - (float)xi;
    float fy = y - (float)yi;
    float ux = fx * fx * (3.0f - 2.0f * fx);
    float uy = fy * fy * (3.0f - 2.0f * fy);
    uint32_t h00 = pvc02v_nd_mix32((uint32_t)xi, (uint32_t)yi, 0x1357u, 0x2468u) & 0xFFFFu;
    uint32_t h10 = pvc02v_nd_mix32((uint32_t)(xi + 1), (uint32_t)yi, 0x1357u, 0x2468u) & 0xFFFFu;
    uint32_t h01 = pvc02v_nd_mix32((uint32_t)xi, (uint32_t)(yi + 1), 0x1357u, 0x2468u) & 0xFFFFu;
    uint32_t h11 = pvc02v_nd_mix32((uint32_t)(xi + 1), (uint32_t)(yi + 1), 0x1357u, 0x2468u) & 0xFFFFu;
    float v0 = (float)h00 + ((float)h10 - (float)h00) * ux;
    float v1 = (float)h01 + ((float)h11 - (float)h01) * ux;
    return (v0 + (v1 - v0) * uy) * (1.0f / 65535.0f);
}

typedef struct Pvc02vNdStackCtx {
    const float *src;
    float *dst;
    int rw;
    int rh;
    int n_frames;
    int shift;
    bool motion_scene;
    uint32_t phase_id;
    uint32_t iso;
    float inv_wb[3];
} Pvc02vNdStackCtx;

static void pvc02v_nd_stack_stripe(size_t stripe_idx, void *opaque)
{
    static const float ibis_dx[16] = {
        0.00f,  0.14f, -0.14f,  0.10f, -0.10f,  0.18f, -0.18f,  0.07f,
       -0.07f,  0.15f, -0.15f,  0.09f, -0.09f,  0.12f, -0.12f,  0.00f
    };
    static const float ibis_dy[16] = {
        0.00f, -0.12f,  0.12f,  0.16f, -0.16f, -0.08f,  0.08f,  0.14f,
       -0.14f,  0.11f, -0.11f, -0.15f,  0.15f, -0.06f,  0.06f,  0.00f
    };
    Pvc02vNdStackCtx *c = opaque;
    const int rw = c->rw;
    const int rh = c->rh;
    const int y_beg = (int)((stripe_idx * (size_t)rh) / PVC02V_ISP_STRIPES);
    const int y_end = (int)(((stripe_idx + 1u) * (size_t)rh) / PVC02V_ISP_STRIPES);
    const int n_frames = c->n_frames;
    const int shift = c->shift;
    const float inv_rw = 1.0f / (float)rw;
    const float inv_rh = 1.0f / (float)rh;
    const float eff_iso = c->motion_scene ? fmaxf((float)c->iso, 3200.0f) : (float)c->iso;
    const bool add_noise = (c->motion_scene || c->iso >= 800u);
    const float read_adu = 8.0f * (eff_iso / 400.0f);
    const float shot_scale = 22.0f * sqrtf(eff_iso / 400.0f);
    const uint16_t rnd_off = (shift > 0) ? (uint16_t)(1u << (shift - 1)) : 0u;

    for (int sy = y_beg; sy < y_end; sy++) {
        const float v = ((float)sy + 0.5f) * inv_rh;
        float *drow = c->dst + (size_t)sy * (size_t)rw * 3u;
        for (int sx = 0; sx < rw; sx++) {
            const float u = ((float)sx + 0.5f) * inv_rw;
            const float *p_base = c->src + ((size_t)sy * (size_t)rw + (size_t)sx) * 3u;

            /* Foreground flower petal occlusion mask (pink petals stay in front of waterfall) */
            float fg = 0.0f;
            if (c->motion_scene && p_base[0] > 1.35f * p_base[1] && p_base[0] > 0.06f) {
                fg = pvc02v_isp_clampf((p_base[0] - 1.35f * p_base[1]) * 12.0f, 0.0f, 1.0f);
            }

            float w_mask = 0.0f;
            float u_loc = 0.0f;
            float s_mask = 0.0f;
            if (c->motion_scene) {
                if (u > 0.11f && u < 0.28f && v > 0.05f && v < 0.95f) {
                    float wu = pvc02v_isp_clampf(fminf(u - 0.11f, 0.28f - u) * 50.0f, 0.0f, 1.0f);
                    float wv = pvc02v_isp_clampf(fminf(v - 0.05f, 0.95f - v) * 25.0f, 0.0f, 1.0f);
                    w_mask = wu * wv * (1.0f - fg);
                    u_loc = (u - 0.11f) / 0.17f;
                }
                if (u > 0.29f && u < 0.36f && v > 0.07f && v < 0.21f) {
                    float su = pvc02v_isp_clampf(fminf(u - 0.29f, 0.36f - u) * 80.0f, 0.0f, 1.0f);
                    float sv = pvc02v_isp_clampf(fminf(v - 0.07f, 0.21f - v) * 60.0f, 0.0f, 1.0f);
                    s_mask = su * sv * (1.0f - fg);
                }
            }

            uint16_t acc_r = 0u, acc_g = 0u, acc_b = 0u;
            for (int f = 0; f < n_frames; f++) {
                float r0, g0, b0;
                if (f == 0) {
                    r0 = p_base[0];
                    g0 = p_base[1];
                    b0 = p_base[2];
                } else {
                    float fx = (float)sx + ibis_dx[f & 15];
                    float fy = (float)sy + ibis_dy[f & 15];
                    if (fx < 0.0f) fx = 0.0f; else if (fx > (float)(rw - 1)) fx = (float)(rw - 1);
                    if (fy < 0.0f) fy = 0.0f; else if (fy > (float)(rh - 1)) fy = (float)(rh - 1);
                    int x0 = (int)fx, y0 = (int)fy;
                    int x1 = (x0 + 1 < rw) ? (x0 + 1) : x0;
                    int y1 = (y0 + 1 < rh) ? (y0 + 1) : y0;
                    float wx = fx - (float)x0, wy = fy - (float)y0;
                    float iwx = 1.0f - wx, iwy = 1.0f - wy;
                    const float *q00 = c->src + ((size_t)y0 * (size_t)rw + (size_t)x0) * 3u;
                    const float *q10 = c->src + ((size_t)y0 * (size_t)rw + (size_t)x1) * 3u;
                    const float *q01 = c->src + ((size_t)y1 * (size_t)rw + (size_t)x0) * 3u;
                    const float *q11 = c->src + ((size_t)y1 * (size_t)rw + (size_t)x1) * 3u;
                    float m00 = iwx * iwy, m10 = wx * iwy, m01 = iwx * wy, m11 = wx * wy;
                    r0 = q00[0] * m00 + q10[0] * m10 + q01[0] * m01 + q11[0] * m11;
                    g0 = q00[1] * m00 + q10[1] * m10 + q01[1] * m01 + q11[1] * m11;
                    b0 = q00[2] * m00 + q10[2] * m10 + q01[2] * m01 + q11[2] * m11;
                }

                if (w_mask > 0.001f) {
                    /* Flowing waterfall: 3 meandering stream channels + falling droplets */
                    float vf = v - (float)(c->phase_id * 7u + (uint32_t)f) * 0.015f;
                    float ch1 = expf(-powf((u_loc - (0.24f + 0.03f * sinf(vf * 18.0f))) * 9.0f, 2.0f));
                    float ch2 = expf(-powf((u_loc - (0.52f + 0.03f * cosf(vf * 15.0f))) * 8.0f, 2.0f));
                    float ch3 = expf(-powf((u_loc - (0.78f + 0.03f * sinf(vf * 21.0f))) * 9.5f, 2.0f));
                    float ch = pvc02v_isp_clampf(ch1 + ch2 + ch3, 0.0f, 1.0f);
                    float n1 = pvc02v_nd_val_noise(u_loc * 26.0f, vf * 58.0f);
                    float n2 = pvc02v_nd_val_noise(u_loc * 54.0f + 7.3f, vf * 112.0f);
                    float drop = powf(pvc02v_isp_clampf(n1 * 0.62f + n2 * 0.38f, 0.0f, 1.0f), 2.4f);
                    float foam = ch * (0.04f + 0.85f * drop);
                    float wr = (0.016f + foam * 0.50f) * c->inv_wb[0];
                    float wg = (0.020f + foam * 0.54f) * c->inv_wb[1];
                    float wb = (0.024f + foam * 0.60f) * c->inv_wb[2];
                    r0 = r0 * (1.0f - w_mask) + wr * w_mask;
                    g0 = g0 * (1.0f - w_mask) + wg * w_mask;
                    b0 = b0 * (1.0f - w_mask) + wb * w_mask;
                }
                if (s_mask > 0.001f) {
                    r0 = r0 * (1.0f - s_mask) + (0.032f * c->inv_wb[0]) * s_mask;
                    g0 = g0 * (1.0f - s_mask) + (0.034f * c->inv_wb[1]) * s_mask;
                    b0 = b0 * (1.0f - s_mask) + (0.038f * c->inv_wb[2]) * s_mask;
                }

                float vals[3] = { r0, g0, b0 };
                uint16_t adu[3];
                for (int ch = 0; ch < 3; ch++) {
                    float lc = pvc02v_isp_clampf(vals[ch], 0.0f, 1.0f);
                    float noise_adu = 0.0f;
                    if (add_noise) {
                        uint32_t h = pvc02v_nd_mix32((uint32_t)sx, (uint32_t)sy,
                                                     c->phase_id * 31u + (uint32_t)f,
                                                     (uint32_t)ch);
                        float z = ((int)(h & 0x3FFu) - (int)((h >> 10) & 0x3FFu)) * (1.0f / 1023.0f);
                        noise_adu = z * (read_adu + shot_scale * sqrtf(lc));
                    }
                    int a = (int)(128.0f + lc * 3967.0f + noise_adu + 0.5f);
                    if (a < 0) a = 0; else if (a > 4095) a = 4095;
                    adu[ch] = (uint16_t)a;
                }
                acc_r = (uint16_t)(acc_r + adu[0]);
                acc_g = (uint16_t)(acc_g + adu[1]);
                acc_b = (uint16_t)(acc_b + adu[2]);
            }

            uint16_t mr = (shift > 0) ? (uint16_t)((acc_r + rnd_off) >> shift) : acc_r;
            uint16_t mg = (shift > 0) ? (uint16_t)((acc_g + rnd_off) >> shift) : acc_g;
            uint16_t mb = (shift > 0) ? (uint16_t)((acc_b + rnd_off) >> shift) : acc_b;
            drow[sx * 3 + 0] = ((int)mr > 128) ? (((float)mr - 128.0f) * (1.0f / 3967.0f)) : 0.0f;
            drow[sx * 3 + 1] = ((int)mg > 128) ? (((float)mg - 128.0f) * (1.0f / 3967.0f)) : 0.0f;
            drow[sx * 3 + 2] = ((int)mb > 128) ? (((float)mb - 128.0f) * (1.0f / 3967.0f)) : 0.0f;
        }
    }
}

static const float *pvc02v_raw_isp_get_sensor_lin(PVC02VState *s, uint8_t sim_nd,
                                                  uint32_t iso, bool is_still)
{
    if (!s->nd_scene_motion && sim_nd == 0u) {
        return s->raw_lin_rgb;
    }
    const int rw = s->raw_w;
    const int rh = s->raw_h;
    const int n_frames = (sim_nd == 1u) ? 4 : (sim_nd == 2u) ? 8 : (sim_nd == 3u) ? 16 : 1;
    const int shift    = (sim_nd == 1u) ? 2 : (sim_nd == 2u) ? 3 : (sim_nd == 3u) ? 4 : 0;
    const uint32_t phase_id = (!is_still || s->nd_fixed_phase) ? 0u : s->nd_shot_seq;
    const uint64_t key = ((uint64_t)sim_nd << 56) |
                         ((uint64_t)(s->nd_scene_motion ? 1u : 0u) << 55) |
                         ((uint64_t)(iso & 0xFFFFu) << 32) |
                         (uint64_t)phase_id;
    if (s->nd_stack_valid && s->nd_stack_lin && s->nd_stack_key == key) {
        return s->nd_stack_lin;
    }
    if (!s->nd_stack_lin) {
        s->nd_stack_lin = g_new(float, (size_t)rw * (size_t)rh * 3u);
    }
    Pvc02vNdStackCtx ctx = {
        .src = s->raw_lin_rgb,
        .dst = s->nd_stack_lin,
        .rw = rw,
        .rh = rh,
        .n_frames = n_frames,
        .shift = shift,
        .motion_scene = s->nd_scene_motion,
        .phase_id = phase_id,
        .iso = iso ? iso : 200u,
        .inv_wb = {
            (s->raw_wb_shot[0] > 0.1f) ? (1.0f / s->raw_wb_shot[0]) : 1.0f,
            (s->raw_wb_shot[1] > 0.1f) ? (1.0f / s->raw_wb_shot[1]) : 1.0f,
            (s->raw_wb_shot[2] > 0.1f) ? (1.0f / s->raw_wb_shot[2]) : 1.0f,
        },
    };
    pvc02v_parallel_for(PVC02V_ISP_STRIPES, pvc02v_nd_stack_stripe, &ctx);
    s->nd_stack_key = key;
    s->nd_stack_valid = true;
    return s->nd_stack_lin;
}

static void pvc02v_raw_isp_render_rect(PVC02VState *s,
                                       const Pvc02vIspGrade *g,
                                       uint32_t *out_fb, int out_stride,
                                       int dst_x0, int dst_w, int dst_h,
                                       uint32_t *out_hist128,
                                       uint32_t iso, bool is_still)
{
    if (dst_w <= 0 || dst_h <= 0) {
        return;
    }
    const int rw = s->raw_w;
    const int rh = s->raw_h;
    Pvc02vNovaIspMbox nova_isp;
    bool nova_isp_active = pvc02v_nova_isp_get(s, &nova_isp);
    float nova_tone_lut[256];
    const float *nova_tone_ptr = NULL;
    if (nova_isp_active && nova_isp.tone_on) {
        pvc02v_nova_build_tone_lut(nova_isp.tone_rec, nova_tone_lut);
        nova_tone_ptr = nova_tone_lut;
    }

    uint16_t *post_lut = NULL;
    Pvc02vNovaIspMbox nova_ng;
    if (!g->is_mono) {
        post_lut = g_new(uint16_t, 33u * 33u * 33u * 3u);
        if (nova_isp_active) {
            nova_ng = nova_isp;
            nova_ng.grain = 0u;
        }
        Pvc02vBakeLutCtx bctx = {
            .s = s,
            .g = g,
            .nova_ng = nova_isp_active ? &nova_ng : NULL,
            .nova_tone_ptr = nova_tone_ptr,
            .post_lut = post_lut,
        };
        pvc02v_parallel_for(33u, pvc02v_bake_post_lut_slice, &bctx);
    }

    int *x0_tab = g_new(int, (size_t)dst_w);
    int *x1_tab = g_new(int, (size_t)dst_w);
    float *wx_tab = g_new(float, (size_t)dst_w);
    for (int dx = 0; dx < dst_w; dx++) {
        double fx = g->sx0 + ((double)dx + 0.5) * g->src_cw / (double)dst_w - 0.5;
        if (fx < 0.0) { fx = 0.0; }
        if (fx > (double)(rw - 1)) { fx = (double)(rw - 1); }
        int x0 = (int)fx;
        x0_tab[dx] = x0;
        x1_tab[dx] = (x0 + 1 < rw) ? (x0 + 1) : x0;
        wx_tab[dx] = (float)(fx - (double)x0);
    }

    int *y0_tab = g_new(int, (size_t)dst_h);
    int *y1_tab = g_new(int, (size_t)dst_h);
    float *wy_tab = g_new(float, (size_t)dst_h);
    for (int y = 0; y < dst_h; y++) {
        double fy = g->sy0 + ((double)y + 0.5) * g->src_ch / (double)dst_h - 0.5;
        if (fy < 0.0) { fy = 0.0; }
        if (fy > (double)(rh - 1)) { fy = (double)(rh - 1); }
        int y0 = (int)fy;
        y0_tab[y] = y0;
        y1_tab[y] = (y0 + 1 < rh) ? (y0 + 1) : y0;
        wy_tab[y] = (float)(fy - (double)y0);
    }

    Pvc02vIspRenderCtx rctx;
    memset(&rctx, 0, sizeof(rctx));
    rctx.lin = pvc02v_raw_isp_get_sensor_lin(s, nova_isp_active ? nova_isp.sim_nd : 0u,
                                             iso, is_still);
    rctx.rw = rw;
    rctx.rh = rh;
    rctx.g = g;
    rctx.post_lut = post_lut;
    rctx.nova_grain = nova_isp_active ? nova_isp.grain : 0u;
    rctx.out_fb = out_fb;
    rctx.out_stride = out_stride;
    rctx.dst_x0 = dst_x0;
    rctx.dst_w = dst_w;
    rctx.dst_h = dst_h;
    rctx.x0_tab = x0_tab;
    rctx.x1_tab = x1_tab;
    rctx.wx_tab = wx_tab;
    rctx.y0_tab = y0_tab;
    rctx.y1_tab = y1_tab;
    rctx.wy_tab = wy_tab;
    rctx.want_hist = (out_hist128 != NULL);

    pvc02v_parallel_for(PVC02V_ISP_STRIPES, pvc02v_raw_isp_render_stripe, &rctx);

    if (out_hist128) {
        memset(out_hist128, 0, 128 * sizeof(uint32_t));
        for (int st = 0; st < PVC02V_ISP_STRIPES; st++) {
            for (int b = 0; b < 128; b++) {
                out_hist128[b] += rctx.stripe_hist[st][b];
            }
        }
    }

    g_free(wy_tab);
    g_free(y1_tab);
    g_free(y0_tab);
    g_free(wx_tab);
    g_free(x1_tab);
    g_free(x0_tab);
    g_free(post_lut);
}

static void pvc02v_raw_isp_render(PVC02VState *s, const Pvc02vIspParams *p,
                                  uint32_t out_hist128[128])
{
    if (!s->raw_loaded || !s->raw_lin_rgb || !s->lv_fb) {
        return;
    }
    pvc02v_isp_init_lut();

    Pvc02vIspGrade grade;
    pvc02v_raw_isp_prepare_grade(s, p, &grade);

    /* True square-pixel aspect framing inside 864x480 viewport (matches Playback):
     *   4:3  -> 640x480 (x=112..751)
     *   3:2  -> 720x480 (x=72..791)
     *   16:9 -> 854x480 (x=5..858)
     *   1:1  -> 480x480 (x=192..671) */
    int dst_x0 = 112, dst_w = 640;
    switch (p->aspect) {
    case 0x0200u: dst_x0 = 72;  dst_w = 720; break;
    case 0x0300u: dst_x0 = 5;   dst_w = 854; break;
    case 0x0400u: dst_x0 = 192; dst_w = 480; break;
    default: break;
    }
    s->lv_active_x0 = dst_x0;
    s->lv_active_w = dst_w;

    pvc02v_raw_isp_render_rect(s, &grade, s->lv_fb, PVC02V_LV_W,
                               dst_x0, dst_w, PVC02V_LV_H, out_hist128,
                               p->out_iso, false);
}

static bool pvc02v_raw_isp_render_still(PVC02VState *s,
                                        int dst_w, int dst_h,
                                        uint32_t *out_rgb)
{
    if (!s || !s->raw_loaded || !s->raw_lin_rgb || !out_rgb ||
        dst_w <= 0 || dst_h <= 0) {
        return false;
    }
    pvc02v_isp_init_lut();

    Pvc02vIspParams params;
    pvc02v_isp_read_params(s, &params);
    if (s->ae_mode == PVC02V_AE_NATIVE) {
        params.visual_ev = s->ae_native_visual_ev;
    } else {
        pvc02v_isp_solve_ae(s, &params);
    }

    Pvc02vIspGrade grade;
    pvc02v_raw_isp_prepare_grade(s, &params, &grade);
    pvc02v_raw_isp_render_rect(s, &grade, out_rgb, dst_w,
                               0, dst_w, dst_h, NULL,
                               params.out_iso, true);
    return true;
}

/* ---- Phase 2: Firmware Histogram & AE Telemetry Backfill ---------------- */

static void pvc02v_raw_isp_write_hw_hist(PVC02VState *s, const uint32_t hist128[128])
{
    uint8_t *sys = memory_region_get_ram_ptr(&s->sysctl);
    if (!sys || !hist128) {
        return;
    }

    uint32_t peak = 1u;
    for (int i = 0; i < 128; i++) {
        if (hist128[i] > peak) {
            peak = hist128[i];
        }
    }
    uint16_t hw_bins[128];
    for (int i = 0; i < 128; i++) {
        uint32_t v = (uint32_t)(((uint64_t)hist128[i] * 60ULL + (peak / 2u)) / peak);
        if (hist128[i] > 0u && v == 0u) {
            v = 1u;
        }
        if (v > 64u) {
            v = 64u;
        }
        hw_bins[i] = (uint16_t)v;
    }
    if (hw_bins[0] == hw_bins[64]) {
        hw_bins[64] = (hw_bins[64] < 64u) ? (uint16_t)(hw_bins[64] + 1u) : 63u;
    }
    memcpy(s->raw_hw_hist, hw_bins, sizeof(hw_bins));
    s->raw_hw_hist_valid = true;
    memcpy(sys + 0x056800u, s->raw_hw_hist, sizeof(s->raw_hw_hist));
}

static void pvc02v_raw_isp_refresh_hw_hist(PVC02VState *s)
{
    uint8_t *sys = memory_region_get_ram_ptr(&s->sysctl);
    if (sys && s->raw_hw_hist_valid) {
        memcpy(sys + 0x056800u, s->raw_hw_hist, sizeof(s->raw_hw_hist));
    }
}

static void pvc02v_raw_isp_open_meter_gates(void)
{
    /* Keep Live Metering visibility gates open on Live View so bottom
     * Shutter Speed & Auto ISO display natively in P/A modes (0x048D5B6E). */
    uint8_t one = 1u;
    address_space_write(&address_space_memory, 0x06137C90ULL + 0x537ULL,
                        MEMTXATTRS_UNSPECIFIED, &one, 1);
    address_space_write(&address_space_memory, 0x06137C90ULL + 0x4CEULL,
                        MEMTXATTRS_UNSPECIFIED, &one, 1);
}

static bool pvc02v_raw_isp_ae_ready(const PVC02VState *s)
{
    if (!s->ram_ptr) {
        return false;
    }
    /* Wait until M43 lens attach finishes ([0x05EC6F98] != 0xFF) before
     * touching AE/HUD DDR structs so we never preempt lens init. */
    if (s->lens_enabled && s->ram_ptr[0x05EC6F98u] == 0xFFu) {
        return false;
    }
    return true;
}

static void pvc02v_raw_isp_backfill_stats(PVC02VState *s,
                                          const Pvc02vIspParams *p,
                                          const uint32_t hist128[128])
{
    /* 1. AVIO Hardware Histogram SRAM (0x7C056800..0x7C0568FF, sysctl+0x56800) */
    if (hist128) {
        pvc02v_raw_isp_write_hw_hist(s, hist128);
    }

    if (!pvc02v_raw_isp_ae_ready(s)) {
        return;
    }

    pvc02v_raw_isp_open_meter_gates();

    /* Detect if firmware reset Tv/ISO after boot or mode switch. */
    int16_t cur_tv = 0;
    uint32_t cur_iso = 0;
    memcpy(&cur_tv, s->ram_ptr + 0x06138200u, 2);
    memcpy(&cur_iso, s->ram_ptr + 0x06138210u, 4);
    bool diverged = ((p->mode != 0x11u && p->mode != 0x12u && cur_tv != p->out_tv_q8) ||
                     (cur_iso != p->out_iso));

    /* 2. Backfill AE Master (0x05F7DC08), AE IPC (0x05ED9D14), & dirty flag */
    bool changed = !s->ae_seeded ||
                   diverged ||
                   p->out_av_q8 != s->ae_last_av_q8 ||
                   p->out_tv_q8 != s->ae_last_tv_q8 ||
                   p->out_evd != s->ae_last_evd ||
                   p->out_iso != s->ae_last_iso ||
                   p->out_warn != s->ae_last_warn;

    if (changed) {
        s->ae_seeded = true;
        s->ae_last_av_q8 = p->out_av_q8;
        s->ae_last_tv_q8 = p->out_tv_q8;
        s->ae_last_evd = p->out_evd;
        s->ae_last_iso = p->out_iso;
        s->ae_last_warn = p->out_warn;

        static const uint32_t ae_bases[2] = { 0x05F7DC08u, 0x05ED9D14u };
        for (int b = 0; b < 2; b++) {
            uint32_t base = ae_bases[b];
            address_space_write(&address_space_memory, base + 0x00u,
                                MEMTXATTRS_UNSPECIFIED, &p->out_warn, 1);
            address_space_write(&address_space_memory, base + 0x02u,
                                MEMTXATTRS_UNSPECIFIED, &p->out_av_q8, 2);
            address_space_write(&address_space_memory, base + 0x04u,
                                MEMTXATTRS_UNSPECIFIED, &p->out_tv_q8, 2);
            address_space_write(&address_space_memory, base + 0x14u,
                                MEMTXATTRS_UNSPECIFIED, &p->out_evd, 2);
            address_space_write(&address_space_memory, base + 0x20u,
                                MEMTXATTRS_UNSPECIFIED, &p->out_iso, 4);
        }

        uint32_t dirty = 0;
        address_space_read(&address_space_memory, 0x05EDA0A8ULL,
                           MEMTXATTRS_UNSPECIFIED, &dirty, 4);
        dirty |= 0x400u;
        address_space_write(&address_space_memory, 0x05EDA0A8ULL,
                            MEMTXATTRS_UNSPECIFIED, &dirty, 4);

        /* Also mirror into HUD master (0x06137C90) for immediate UI consistency
         * without clobbering user manual dials in A/S/M. */
        int8_t evd8 = (int8_t)p->out_evd;
        address_space_write(&address_space_memory, 0x06137C90ULL + 0x4E2ULL,
                            MEMTXATTRS_UNSPECIFIED, &p->out_warn, 1);
        address_space_write(&address_space_memory, 0x06137C90ULL + 0x4CFULL,
                            MEMTXATTRS_UNSPECIFIED, &evd8, 1);
        if (p->mode != 0x10u && p->mode != 0x12u) {
            address_space_write(&address_space_memory, 0x06137C90ULL + 0x56AULL,
                                MEMTXATTRS_UNSPECIFIED, &p->out_av_q8, 2);
        }
        if (p->mode != 0x11u && p->mode != 0x12u) {
            address_space_write(&address_space_memory, 0x06137C90ULL + 0x570ULL,
                                MEMTXATTRS_UNSPECIFIED, &p->out_tv_q8, 2);
        }
        address_space_write(&address_space_memory, 0x06137C90ULL + 0x580ULL,
                            MEMTXATTRS_UNSPECIFIED, &p->out_iso, 4);
        address_space_write(&address_space_memory, 0x06137C90ULL + 0xA00ULL,
                            MEMTXATTRS_UNSPECIFIED, &p->out_iso, 4);
    }
}

static uint32_t pvc02v_isp_sig(const Pvc02vIspParams *p)
{
    uint32_t h = 2166136261u;
    const uint8_t *b = (const uint8_t *)p;
    for (size_t i = 0; i < sizeof(*p); i++) {
        h ^= b[i];
        h *= 16777619u;
    }
    return h;
}

/* ---- Native GX9 1728-zone (48x36) Closed-Loop AE Integration ------------ */

/**
 * Read current camera exposure outputs directly from GX9's native AE engine
 * (AE_MASTER 0x05F7DC08, fallback 0x05ED9D14 / shot params) and derive
 * applied physical exposure offset for Virtual CMOS + LiveView rendering.
 */
static void pvc02v_raw_isp_read_native_ae(PVC02VState *s,
                                          Pvc02vIspParams *p)
{
    const uint8_t *ram = s->ram_ptr;
    int16_t av_q8 = 0x0300;
    int16_t tv_q8 = 0x0900;
    int16_t evd = 0;
    uint32_t iso = 200u;
    uint8_t warn = 0;

    if (ram && pvc02v_raw_isp_ae_ready(s)) {
        uint8_t m_warn = ram[0x05F7DC08u];
        int16_t m_av = 0, m_tv = 0, m_evd = 0;
        uint32_t m_iso = 0;
        memcpy(&m_av, ram + 0x05F7DC0Au, 2);
        memcpy(&m_tv, ram + 0x05F7DC0Cu, 2);
        memcpy(&m_evd, ram + 0x05F7DC1Cu, 2);
        memcpy(&m_iso, ram + 0x05F7DC28u, 4);

        /* Fall back to AE_IPC if AE_MASTER ISO hasn't populated yet */
        if (m_iso < 50u || m_iso > 25600u) {
            memcpy(&m_av, ram + 0x05ED9D16u, 2);
            memcpy(&m_tv, ram + 0x05ED9D18u, 2);
            memcpy(&m_evd, ram + 0x05ED9D28u, 2);
            memcpy(&m_iso, ram + 0x05ED9D34u, 4);
            m_warn = ram[0x05ED9D14u];
        }

        if (m_av >= 0x0100 && m_av <= 0x0C00) {
            av_q8 = m_av;
        } else if (p->av_cur >= 0x0100 && p->av_cur <= 0x0A00) {
            av_q8 = p->av_cur;
        }
        if (m_tv >= -0x0800 && m_tv <= 0x1000) {
            tv_q8 = m_tv;
        }
        if (m_iso >= 50u && m_iso <= 25600u) {
            iso = m_iso;
        }
        evd = m_evd;
        warn = m_warn;
    }

    p->out_av_q8 = av_q8;
    p->out_tv_q8 = tv_q8;
    p->out_evd = evd;
    p->out_iso = iso;
    p->out_warn = warn;

    float ev_applied = ((float)av_q8 / 256.0f) + ((float)tv_q8 / 256.0f) -
                       log2f((float)iso / 100.0f);
    float visual_ev = pvc02v_isp_clampf(s->raw_scene_ev100 - ev_applied, -4.5f, 4.5f);
    p->visual_ev = visual_ev;
    s->ae_native_visual_ev = visual_ev;
}

/**
 * Pack the 48x36 virtual CMOS linear RGB grid (scaled by LiveView applied Ev_lv
 * at 0x05F7DB10) into the Venus ISP 1728-zone DMA hardware statistics layout
 * (640 B/row * 36 rows) and update the active DMA ring buffers consumed by 0x042182E8.
 */
static void pvc02v_raw_isp_feed_ae_grid(PVC02VState *s, float phys_ev_cmos)
{
    if (!s->ram_ptr || !s->raw_grid48_rgb || !pvc02v_raw_isp_ae_ready(s)) {
        return;
    }

    /* Read firmware OB offsets from AE_ROOT + 0x3D8 (if configured) */
    uint16_t ob_arr[4] = { 0, 0, 0, 0 };
    memcpy(ob_arr, s->ram_ptr + 0x05F7DA90u + 0x3D8u, sizeof(ob_arr));

    /* Calibrated so Y_tgt=256 (Y_u32~4096) matches scene Ev100=13.64 */
    const float cell_full = 16130.0f;
    float gain = exp2f(phys_ev_cmos) * s->raw_base_scale;
    int32_t gain_q16 = (int32_t)(gain * 65536.0f + 0.5f);

    bool need_rebuild = !s->ae_dma_valid ||
                        gain_q16 != s->ae_dma_gain_q16 ||
                        memcmp(ob_arr, s->ae_dma_ob, sizeof(ob_arr)) != 0;

    if (need_rebuild) {
        s->ae_dma_valid = true;
        s->ae_dma_gain_q16 = gain_q16;
        memcpy(s->ae_dma_ob, ob_arr, sizeof(ob_arr));
        memset(s->ae_dma_cache, 0, sizeof(s->ae_dma_cache));

        const float gr = s->raw_wb_shot[0] * gain;
        const float gg = s->raw_wb_shot[1] * gain;
        const float gb = s->raw_wb_shot[2] * gain;

        for (int zy = 0; zy < 36; zy++) {
            uint8_t *row = s->ae_dma_cache + (size_t)zy * 640u;
            for (int zx = 0; zx < 48; zx++) {
                const float *rgb = s->raw_grid48_rgb + ((size_t)zy * 48u + (size_t)zx) * 3u;
                float vals[4] = { rgb[0] * gr, rgb[1] * gg, rgb[1] * gg, rgb[2] * gb };
                float over_sum = 0.0f;
                uint16_t hw[4];
                for (int c = 0; c < 4; c++) {
                    float v = vals[c];
                    if (v > 1.0f) {
                        over_sum += (v - 1.0f);
                        v = 1.0f;
                    } else if (v < 0.0f) {
                        v = 0.0f;
                    }
                    int32_t acc = (int32_t)(v * cell_full + 0.5f) + (int32_t)ob_arr[c];
                    if (acc < 0) { acc = 0; }
                    if (acc > 65535) { acc = 65535; }
                    hw[c] = (uint16_t)acc;
                }
                uint8_t *cell = row + (size_t)zx * 8u;
                cell[0] = (uint8_t)(hw[0] & 0xFFu);
                cell[1] = (uint8_t)(hw[0] >> 8);
                cell[2] = (uint8_t)(hw[2] & 0xFFu);
                cell[3] = (uint8_t)(hw[2] >> 8);
                cell[4] = (uint8_t)(hw[1] & 0xFFu);
                cell[5] = (uint8_t)(hw[1] >> 8);
                cell[6] = (uint8_t)(hw[3] & 0xFFu);
                cell[7] = (uint8_t)(hw[3] >> 8);

                int clip = (over_sum > 0.0f)
                    ? (int)(pvc02v_isp_clampf(over_sum * 16.0f, 1.0f, 53.0f) + 0.5f)
                    : 0;
                row[0x1F8u + (size_t)zx * 2u + 0u] = (uint8_t)(clip & 0xFF);
                row[0x1F8u + (size_t)zx * 2u + 1u] = (uint8_t)(clip >> 8);
            }
        }
    } else if ((s->isp_tick_div & 3u) != 0u) {
        /* When exposure gain & OB are unchanged, only refresh DDR ring slots every 4th VD */
        return;
    }

    /* Write into all active 1728-zone ISP DMA ring slots (0x09384000..0x093C4000)
     * plus any dynamic ptr read from 0x05F81770 / 0x05F81D70 descriptors. */
    static const uint32_t ring_addrs[5] = {
        0x09384000u, 0x09394000u, 0x093A4000u, 0x093B4000u, 0x093C4000u
    };
    for (size_t i = 0; i < ARRAY_SIZE(ring_addrs); i++) {
        memcpy(s->ram_ptr + ring_addrs[i], s->ae_dma_cache, sizeof(s->ae_dma_cache));
    }

    static const uint32_t desc_addrs[2] = { 0x05F81770u, 0x05F81D70u };
    for (size_t i = 0; i < ARRAY_SIZE(desc_addrs); i++) {
        uint32_t ptr = 0;
        memcpy(&ptr, s->ram_ptr + desc_addrs[i], 4);
        uint32_t phys = 0;
        if (ptr >= 0x20000000u && ptr < 0x30000000u) {
            phys = ptr;
        } else if (ptr < 0x50000000u) {
            phys = ptr & 0x0FFFFFFFu; /* alias1 0x1xxxxxxx == 0x0xxxxxxx in s->ram_ptr */
        }
        if (phys >= 0x04000000u && phys + sizeof(s->ae_dma_cache) <= PVC02V_RAM_SIZE) {
            bool already = false;
            for (size_t j = 0; j < ARRAY_SIZE(ring_addrs); j++) {
                if (phys == ring_addrs[j]) { already = true; break; }
            }
            if (!already) {
                memcpy(s->ram_ptr + phys, s->ae_dma_cache, sizeof(s->ae_dma_cache));
            }
        }
    }
}

static void pvc02v_raw_isp_feed_native_ae(PVC02VState *s)
{
    if (!s->ram_ptr || !s->raw_grid48_rgb || !pvc02v_raw_isp_ae_ready(s)) {
        return;
    }
    /* Read firmware Live View applied sensor exposure Ev_lv (0x05F7DB10, Q8) */
    int16_t ev_lv_q8 = 0;
    memcpy(&ev_lv_q8, s->ram_ptr + 0x05F7DB10u, 2);
    float ev_cmos = (ev_lv_q8 != 0)
        ? pvc02v_isp_clampf((float)ev_lv_q8 / 256.0f, -4.0f, 22.0f)
        : s->raw_scene_ev100;
    float phys_ev_raw = pvc02v_isp_clampf(s->raw_scene_ev100 - ev_cmos, -6.0f, 6.0f);

    if (!s->ae_native_calibrated) {
        s->ae_native_applied_ev = phys_ev_raw;
        s->ae_native_calibrated = true;
    } else {
        s->ae_native_applied_ev = 0.75f * phys_ev_raw + 0.25f * s->ae_native_applied_ev;
    }
    pvc02v_raw_isp_feed_ae_grid(s, s->ae_native_applied_ev);
}

static void pvc02v_raw_isp_tick(PVC02VState *s, bool force)
{
    if (!s->raw_loaded) {
        return;
    }

    Pvc02vIspParams params;
    pvc02v_isp_read_params(s, &params);
    if (s->ae_mode == PVC02V_AE_NATIVE) {
        pvc02v_raw_isp_feed_native_ae(s);
        pvc02v_raw_isp_read_native_ae(s, &params);
    } else {
        pvc02v_isp_solve_ae(s, &params);
        pvc02v_raw_isp_feed_ae_grid(s, params.visual_ev);
    }

    bool lv_up = pvc02v_lv_visible(s);
    uint32_t sig = pvc02v_isp_sig(&params) ^ (pvc02v_nova_isp_seq(s) * 0x9E3779B9u) ^
                   (s->nd_scene_motion ? 0x5A170000u : 0u) ^
                   ((uint32_t)pvc02v_nova_sim_nd(s) << 24);

    bool zebra_changed = (params.zebra_mode != s->raw_zebra_mode ||
                          params.zebra_thresh != s->raw_zebra_thresh);
    s->raw_zebra_mode = params.zebra_mode;
    s->raw_zebra_thresh = params.zebra_thresh;

    if (lv_up && s->ae_mode == PVC02V_AE_NATIVE && pvc02v_raw_isp_ae_ready(s)) {
        pvc02v_raw_isp_open_meter_gates();
    }

    if (force || sig != s->isp_last_sig) {
        uint32_t hist128[128];
        pvc02v_raw_isp_render(s, &params, hist128);
        s->isp_last_sig = sig;
        if (lv_up) {
            if (s->ae_mode == PVC02V_AE_NATIVE) {
                pvc02v_raw_isp_write_hw_hist(s, hist128);
            } else {
                pvc02v_raw_isp_backfill_stats(s, &params, hist128);
            }
            s->osd_dirty = true;
        }
    } else if (lv_up) {
        if (zebra_changed) {
            s->osd_dirty = true;
        }
        if (s->ae_mode == PVC02V_AE_APEX) {
            pvc02v_raw_isp_backfill_stats(s, &params, NULL);
        }
    }
}

static void pvc02v_raw_isp_vd_tick(PVC02VState *s)
{
    if (!s->raw_loaded) {
        return;
    }

    s->isp_tick_div++;

    Pvc02vIspParams params;
    if (s->ae_mode == PVC02V_AE_NATIVE) {
        /* Feed 48x36 DMA stats every VD0 tick so GX9's 1728-zone integrator
         * always reads fresh CMOS statistics, then re-render every 4th VD0. */
        pvc02v_raw_isp_feed_native_ae(s);
        if ((s->isp_tick_div & 3u) != 0u) {
            return;
        }
        pvc02v_isp_read_params(s, &params);
        pvc02v_raw_isp_read_native_ae(s, &params);
    } else {
        if ((s->isp_tick_div & 3u) != 0u) {
            return;
        }
        pvc02v_isp_read_params(s, &params);
        pvc02v_isp_solve_ae(s, &params);
        pvc02v_raw_isp_feed_ae_grid(s, params.visual_ev);
    }

    if (s->raw_zebra_mode != 0u && pvc02v_lv_visible(s) &&
        (s->isp_tick_div & 7u) == 0u) {
        s->raw_zebra_phase++;
        s->osd_dirty = true;
    }

    bool lv_up = pvc02v_lv_visible(s);
    if (s->ram_ptr && pvc02v_ddr_off(0x11518000u) + 0x20u <= PVC02V_RAM_SIZE && (s->isp_tick_div & 31u) == 0u) {
        time_t now_t = time(NULL) + (time_t)s->rtc_offset_sec;
        struct tm tm_now;
        localtime_r(&now_t, &tm_now);
        uint8_t *io = s->ram_ptr + pvc02v_ddr_off(0x11518000u);
        uint32_t magic = 0x4843544Eu; /* "NTCH" */
        memcpy(io + 0, &magic, 4);
        io[13] = (uint8_t)tm_now.tm_hour;
        io[14] = (uint8_t)tm_now.tm_min;
    }
    uint32_t sig = pvc02v_isp_sig(&params) ^ (pvc02v_nova_isp_seq(s) * 0x9E3779B9u) ^
                   (s->nd_scene_motion ? 0x5A170000u : 0u) ^
                   ((uint32_t)pvc02v_nova_sim_nd(s) << 24);
    s->raw_zebra_mode = params.zebra_mode;
    s->raw_zebra_thresh = params.zebra_thresh;

    if (lv_up && s->ae_mode == PVC02V_AE_NATIVE && pvc02v_raw_isp_ae_ready(s)) {
        pvc02v_raw_isp_open_meter_gates();
    }

    if (sig != s->isp_last_sig ||
        (s->ae_mode == PVC02V_AE_APEX && lv_up && !s->ae_seeded && pvc02v_raw_isp_ae_ready(s))) {
        uint32_t hist128[128];
        pvc02v_raw_isp_render(s, &params, hist128);
        s->isp_last_sig = sig;
        if (lv_up) {
            if (s->ae_mode == PVC02V_AE_NATIVE) {
                pvc02v_raw_isp_write_hw_hist(s, hist128);
            } else {
                pvc02v_raw_isp_backfill_stats(s, &params, hist128);
            }
            s->osd_dirty = true;
        }
    } else if (lv_up) {
        /* Refresh cached HW histogram quietly; never touch osd_dirty if pixels didn't change */
        pvc02v_raw_isp_refresh_hw_hist(s);
        if (s->ae_mode == PVC02V_AE_APEX) {
            pvc02v_raw_isp_backfill_stats(s, &params, NULL);
        }
    }
}

static void pvc02v_raw_isp_init(PVC02VState *s)
{
    s->raw_loaded = false;
    s->lv_active_x0 = 0;
    s->lv_active_w = PVC02V_LV_W;
    s->ae_mode = PVC02V_AE_NATIVE;
    const char *env_nds = getenv("PVC02V_ND_SCENE");
    s->nd_scene_motion = (env_nds && env_nds[0] != '\0' && strcmp(env_nds, "0") != 0);
    const char *env_ndf = getenv("PVC02V_ND_FIXED_PHASE");
    s->nd_fixed_phase = (env_ndf && env_ndf[0] != '\0' && strcmp(env_ndf, "0") != 0);
    s->nd_shot_seq = 0;
    s->nd_stack_lin = NULL;
    s->nd_stack_key = 0;
    s->nd_stack_valid = false;

    const char *env_ae = getenv("PVC02V_AE_MODE");
    if (env_ae && strcmp(env_ae, "apex") == 0) {
        s->ae_mode = PVC02V_AE_APEX;
    } else if (env_ae && strcmp(env_ae, "native") == 0) {
        s->ae_mode = PVC02V_AE_NATIVE;
    }
    fprintf(stderr, "[pvc02v] AE mode: %s\n",
            (s->ae_mode == PVC02V_AE_NATIVE) ? "native" : "apex");

    if (!s->lv_enabled || !s->lv_fb) {
        return;
    }

    const char *env_lut = getenv("PVC02V_LUT");
    if (env_lut && env_lut[0] != '\0') {
        pvc02v_lut3d_load_cube(s, env_lut);
    }

    const char *env_raw = getenv("PVC02V_RAW");
    if (env_raw && strcmp(env_raw, "0") == 0) {
        return;
    }
    const char *env_img = getenv("PVC02V_LV_IMAGE");
    if (env_img && env_img[0] != '\0' && (!env_raw || env_raw[0] == '\0')) {
        return;
    }

    const char *candidates[4] = { env_raw, "P1021104.RW2", "./P1021104.RW2", NULL };
    char *flash_rel = NULL;
    const char *env_flash = getenv("PVC02V_FLASH");
    if (env_flash && env_flash[0] != '\0') {
        const char *slash = strrchr(env_flash, '/');
        if (slash) {
            size_t dlen = (size_t)(slash - env_flash);
            flash_rel = g_strdup_printf("%.*s/../P1021104.RW2", (int)dlen, env_flash);
            candidates[3] = flash_rel;
        }
    }

    for (size_t i = 0; i < ARRAY_SIZE(candidates); i++) {
        if (candidates[i] && candidates[i][0] != '\0' &&
            pvc02v_raw_load_rw2(s, candidates[i])) {
            break;
        }
    }
    g_free(flash_rel);

    if (s->raw_loaded) {
        Pvc02vIspParams params;
        pvc02v_isp_read_params(s, &params);
        if (s->ae_mode == PVC02V_AE_NATIVE) {
            pvc02v_raw_isp_read_native_ae(s, &params);
        } else {
            pvc02v_isp_solve_ae(s, &params);
        }
        uint32_t hist128[128];
        pvc02v_raw_isp_render(s, &params, hist128);
        s->isp_last_sig = pvc02v_isp_sig(&params);
        pvc02v_raw_isp_write_hw_hist(s, hist128);
    }
}

#endif /* PVC02V_RAW_ISP_INC */
