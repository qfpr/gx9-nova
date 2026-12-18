/*
 * Panasonic LUMIX DC-GX9 (pvc02v) synthetic / image-backed LiveView generator.
 *
 * Included by vcam/pvc02v.c after PVC02VState, PVC02V_LV_W (864), and
 * PVC02V_LV_H (480) are defined.
 */

static inline float pvc02v_lv_clampf(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static inline float pvc02v_lv_lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

static inline float pvc02v_lv_smoothstep(float e0, float e1, float x)
{
    float t = pvc02v_lv_clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline uint32_t pvc02v_lv_pack_rgb(float r, float g, float b)
{
    uint32_t ir = (uint32_t)(pvc02v_lv_clampf(r, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t ig = (uint32_t)(pvc02v_lv_clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t ib = (uint32_t)(pvc02v_lv_clampf(b, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (ir << 16) | (ig << 8) | ib;
}

static inline uint32_t pvc02v_lv_read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static inline uint16_t pvc02v_lv_read_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline float pvc02v_lv_hash2(int x, int y)
{
    uint32_t n = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    n = (n ^ (n >> 13)) * 1274126177u;
    n ^= (n >> 16);
    return (float)(n & 0x00FFFFFFu) / (float)0x01000000u;
}

static float pvc02v_lv_noise2(float x, float y)
{
    int xi = (int)floorf(x);
    int yi = (int)floorf(y);
    float xf = x - (float)xi;
    float yf = y - (float)yi;
    /* Quintic C2 interpolation curve */
    float u = xf * xf * xf * (xf * (xf * 6.0f - 15.0f) + 10.0f);
    float v = yf * yf * yf * (yf * (yf * 6.0f - 15.0f) + 10.0f);

    float n00 = pvc02v_lv_hash2(xi, yi);
    float n10 = pvc02v_lv_hash2(xi + 1, yi);
    float n01 = pvc02v_lv_hash2(xi, yi + 1);
    float n11 = pvc02v_lv_hash2(xi + 1, yi + 1);

    float nx0 = pvc02v_lv_lerpf(n00, n10, u);
    float nx1 = pvc02v_lv_lerpf(n01, n11, u);
    return pvc02v_lv_lerpf(nx0, nx1, v);
}

static float pvc02v_lv_fbm2(float x, float y, int octaves)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; i++) {
        sum += amp * pvc02v_lv_noise2(x * freq, y * freq);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.03f;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

static bool pvc02v_lv_visible(const PVC02VState *s)
{
    if (!s->lv_enabled || !s->ram_ptr || s->mode_dial < 0) {
        return false;
    }

    uint32_t hud_ready = 0;
    memcpy(&hud_ready, s->ram_ptr + 0x05EC7090, 4);
    if ((hud_ready & 0xFFFFu) != 0xFFFFu) {
        return false;
    }

    uint32_t op_mode = 0;
    memcpy(&op_mode, s->ram_ptr + 0x05EC7098, 4);
    if (op_mode == 2u) {
        return false;
    }

    uint8_t vis = s->ram_ptr[0x05EC4140];
    if (vis != 0 && (vis & 0x80u) == 0) {
        return false;
    }

    return true;
}

static void pvc02v_lv_cover_resize_rgb24(const uint8_t *src, int src_w, int src_h,
                                         uint32_t *dst)
{
    const int dst_w = PVC02V_LV_W;
    const int dst_h = PVC02V_LV_H;
    double crop_w, crop_h, off_x, off_y;

    if ((int64_t)src_w * dst_h > (int64_t)dst_w * src_h) {
        crop_h = (double)src_h;
        crop_w = (double)src_h * (double)dst_w / (double)dst_h;
        off_x = ((double)src_w - crop_w) * 0.5;
        off_y = 0.0;
    } else {
        crop_w = (double)src_w;
        crop_h = (double)src_w * (double)dst_h / (double)dst_w;
        off_x = 0.0;
        off_y = ((double)src_h - crop_h) * 0.5;
    }

    for (int y = 0; y < dst_h; y++) {
        double fy = off_y + ((double)y + 0.5) * crop_h / (double)dst_h - 0.5;
        if (fy < 0.0) {
            fy = 0.0;
        }
        if (fy > (double)(src_h - 1)) {
            fy = (double)(src_h - 1);
        }
        int y0 = (int)fy;
        int y1 = (y0 + 1 < src_h) ? (y0 + 1) : y0;
        double wy = fy - (double)y0;
        const uint8_t *row0 = src + (size_t)y0 * (size_t)src_w * 3u;
        const uint8_t *row1 = src + (size_t)y1 * (size_t)src_w * 3u;

        for (int x = 0; x < dst_w; x++) {
            double fx = off_x + ((double)x + 0.5) * crop_w / (double)dst_w - 0.5;
            if (fx < 0.0) {
                fx = 0.0;
            }
            if (fx > (double)(src_w - 1)) {
                fx = (double)(src_w - 1);
            }
            int x0 = (int)fx;
            int x1 = (x0 + 1 < src_w) ? (x0 + 1) : x0;
            double wx = fx - (double)x0;

            const uint8_t *p00 = row0 + (size_t)x0 * 3u;
            const uint8_t *p10 = row0 + (size_t)x1 * 3u;
            const uint8_t *p01 = row1 + (size_t)x0 * 3u;
            const uint8_t *p11 = row1 + (size_t)x1 * 3u;

            double w00 = (1.0 - wx) * (1.0 - wy);
            double w10 = wx * (1.0 - wy);
            double w01 = (1.0 - wx) * wy;
            double w11 = wx * wy;

            uint32_t r = (uint32_t)(p00[0] * w00 + p10[0] * w10 +
                                    p01[0] * w01 + p11[0] * w11 + 0.5);
            uint32_t g = (uint32_t)(p00[1] * w00 + p10[1] * w10 +
                                    p01[1] * w01 + p11[1] * w11 + 0.5);
            uint32_t b = (uint32_t)(p00[2] * w00 + p10[2] * w10 +
                                    p01[2] * w01 + p11[2] * w11 + 0.5);
            if (r > 255u) {
                r = 255u;
            }
            if (g > 255u) {
                g = 255u;
            }
            if (b > 255u) {
                b = 255u;
            }
            dst[y * dst_w + x] = (r << 16) | (g << 8) | b;
        }
    }
}

static bool pvc02v_lv_ppm_next_int(const uint8_t *buf, size_t len,
                                   size_t *pos, int *out_val)
{
    size_t i = *pos;
    while (i < len) {
        uint8_t c = buf[i];
        if (c == '#') {
            while (i < len && buf[i] != '\n') {
                i++;
            }
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
                   c == '\v' || c == '\f') {
            i++;
        } else {
            break;
        }
    }
    if (i >= len || buf[i] < '0' || buf[i] > '9') {
        return false;
    }
    int val = 0;
    while (i < len && buf[i] >= '0' && buf[i] <= '9') {
        if (val > 100000000) {
            return false;
        }
        val = val * 10 + (int)(buf[i] - '0');
        i++;
    }
    *pos = i;
    *out_val = val;
    return true;
}

static bool pvc02v_lv_load_image(PVC02VState *s, const char *path)
{
    if (!s->lv_base_fb || !path || path[0] == '\0') {
        return false;
    }

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return false;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return false;
    }
    long fsize_long = ftell(fp);
    if (fsize_long <= 0 || fsize_long > 64L * 1024L * 1024L) {
        fclose(fp);
        return false;
    }
    size_t fsize = (size_t)fsize_long;
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return false;
    }

    uint8_t *buf = g_malloc(fsize);
    if (fread(buf, 1, fsize, fp) != fsize) {
        g_free(buf);
        fclose(fp);
        return false;
    }
    fclose(fp);

    bool ok = false;
    uint8_t *rgb = NULL;
    int src_w = 0;
    int src_h = 0;

    if (fsize >= 3 && buf[0] == 'P' && (buf[1] == '6' || buf[1] == '3')) {
        bool is_p6 = (buf[1] == '6');
        size_t pos = 2;
        int w = 0, h = 0, maxval = 0;
        if (pvc02v_lv_ppm_next_int(buf, fsize, &pos, &w) &&
            pvc02v_lv_ppm_next_int(buf, fsize, &pos, &h) &&
            pvc02v_lv_ppm_next_int(buf, fsize, &pos, &maxval) &&
            w > 0 && h > 0 && w <= 16384 && h <= 16384 &&
            maxval > 0 && maxval <= 65535) {
            size_t npix = (size_t)w * (size_t)h;
            if (is_p6) {
                /* Skip exactly one whitespace separator after maxval */
                if (pos < fsize &&
                    (buf[pos] == ' ' || buf[pos] == '\t' ||
                     buf[pos] == '\r' || buf[pos] == '\n')) {
                    pos++;
                    size_t bps = (maxval > 255) ? 2u : 1u;
                    size_t need = npix * 3u * bps;
                    if (fsize - pos >= need) {
                        src_w = w;
                        src_h = h;
                        if (bps == 1u && maxval == 255) {
                            pvc02v_lv_cover_resize_rgb24(buf + pos, src_w, src_h,
                                                         s->lv_base_fb);
                            ok = true;
                        } else {
                            rgb = g_malloc(npix * 3u);
                            const uint8_t *p = buf + pos;
                            for (size_t i = 0; i < npix * 3u; i++) {
                                uint32_t v = (bps == 2u)
                                    ? (((uint32_t)p[i * 2u] << 8) | p[i * 2u + 1u])
                                    : (uint32_t)p[i];
                                uint32_t s8 = (v * 255u + (uint32_t)(maxval / 2)) /
                                              (uint32_t)maxval;
                                rgb[i] = (uint8_t)((s8 > 255u) ? 255u : s8);
                            }
                            pvc02v_lv_cover_resize_rgb24(rgb, src_w, src_h,
                                                         s->lv_base_fb);
                            ok = true;
                        }
                    }
                }
            } else {
                rgb = g_malloc(npix * 3u);
                bool parsed = true;
                for (size_t i = 0; i < npix * 3u; i++) {
                    int v = 0;
                    if (!pvc02v_lv_ppm_next_int(buf, fsize, &pos, &v)) {
                        parsed = false;
                        break;
                    }
                    if (v < 0) {
                        v = 0;
                    }
                    uint32_t s8 = (maxval == 255)
                        ? (uint32_t)v
                        : (((uint32_t)v * 255u + (uint32_t)(maxval / 2)) /
                           (uint32_t)maxval);
                    rgb[i] = (uint8_t)((s8 > 255u) ? 255u : s8);
                }
                if (parsed) {
                    src_w = w;
                    src_h = h;
                    pvc02v_lv_cover_resize_rgb24(rgb, src_w, src_h, s->lv_base_fb);
                    ok = true;
                }
            }
        }
    } else if (fsize >= 54 && buf[0] == 'B' && buf[1] == 'M') {
        uint32_t data_off = pvc02v_lv_read_le32(buf + 10);
        uint32_t dib_size = pvc02v_lv_read_le32(buf + 14);
        int32_t bmp_w = (int32_t)pvc02v_lv_read_le32(buf + 18);
        int32_t bmp_h = (int32_t)pvc02v_lv_read_le32(buf + 22);
        uint16_t planes = pvc02v_lv_read_le16(buf + 26);
        uint16_t bpp = pvc02v_lv_read_le16(buf + 28);
        uint32_t comp = pvc02v_lv_read_le32(buf + 30);

        bool top_down = (bmp_h < 0);
        int w = bmp_w;
        int h = top_down ? -bmp_h : bmp_h;
        bool comp_ok = (comp == 0u) || (comp == 3u && bpp == 32u);

        if (dib_size >= 40u && planes == 1u &&
            (bpp == 24u || bpp == 32u) && comp_ok &&
            w > 0 && h > 0 && w <= 16384 && h <= 16384 &&
            data_off < fsize) {
            size_t bytes_per_px = (size_t)(bpp / 8u);
            size_t row_stride = ((size_t)w * bytes_per_px + 3u) & ~3u;
            if (fsize - data_off >= row_stride * (size_t)h) {
                rgb = g_malloc((size_t)w * (size_t)h * 3u);
                for (int y = 0; y < h; y++) {
                    int sy = top_down ? y : (h - 1 - y);
                    const uint8_t *srow = buf + data_off + (size_t)sy * row_stride;
                    uint8_t *drow = rgb + (size_t)y * (size_t)w * 3u;
                    for (int x = 0; x < w; x++) {
                        const uint8_t *sp = srow + (size_t)x * bytes_per_px;
                        drow[x * 3 + 0] = sp[2];
                        drow[x * 3 + 1] = sp[1];
                        drow[x * 3 + 2] = sp[0];
                    }
                }
                pvc02v_lv_cover_resize_rgb24(rgb, w, h, s->lv_base_fb);
                ok = true;
            }
        }
    } else if (fsize == (size_t)PVC02V_LV_W * (size_t)PVC02V_LV_H * 3u) {
        for (int i = 0; i < PVC02V_LV_W * PVC02V_LV_H; i++) {
            s->lv_base_fb[i] = ((uint32_t)buf[i * 3 + 0] << 16) |
                               ((uint32_t)buf[i * 3 + 1] << 8) |
                               (uint32_t)buf[i * 3 + 2];
        }
        ok = true;
    }

    g_free(rgb);
    g_free(buf);
    return ok;
}

static void pvc02v_lv_sample_sky_mountain(int x, int y,
                                          float *out_r, float *out_g, float *out_b)
{
    const float w = (float)PVC02V_LV_W;
    const float horizon = 290.0f;
    float fx = (float)x / w;
    float fy = pvc02v_lv_clampf((float)y / horizon, 0.0f, 1.0f);

    /* Sky vertical gradient: deep zenith -> crisp azure -> warm horizon */
    float sr = pvc02v_lv_lerpf(0.11f, 0.56f, powf(fy, 0.85f));
    float sg = pvc02v_lv_lerpf(0.26f, 0.72f, powf(fy, 0.75f));
    float sb = pvc02v_lv_lerpf(0.56f, 0.88f, powf(fy, 0.65f));

    /* Warm horizon band */
    float hglow = powf(pvc02v_lv_smoothstep(0.55f, 1.0f, fy), 1.6f);
    sr = pvc02v_lv_lerpf(sr, 0.96f, hglow * 0.42f);
    sg = pvc02v_lv_lerpf(sg, 0.84f, hglow * 0.34f);
    sb = pvc02v_lv_lerpf(sb, 0.70f, hglow * 0.22f);

    /* Volumetric sun + atmospheric scattering */
    const float sun_x = 656.0f;
    const float sun_y = 88.0f;
    float dx = (float)x - sun_x;
    float dy = (float)y - sun_y;
    float dist = sqrtf(dx * dx + dy * dy);
    float sun_wide = expf(-dist / 170.0f);
    float sun_halo = expf(-dist / 42.0f);
    float sun_core = pvc02v_lv_smoothstep(22.0f, 9.0f, dist);

    sr += sun_wide * 0.24f + sun_halo * 0.40f + sun_core * 0.55f;
    sg += sun_wide * 0.17f + sun_halo * 0.32f + sun_core * 0.50f;
    sb += sun_wide * 0.08f + sun_halo * 0.18f + sun_core * 0.38f;

    /* Wispy quintic-FBM clouds */
    if (y < 235) {
        float cx = fx * 5.2f + 1.3f;
        float cy = fy * 3.8f + 0.4f;
        float warp = pvc02v_lv_fbm2(cx * 0.7f, cy * 0.9f, 3);
        float c_raw = pvc02v_lv_fbm2(cx + warp * 0.9f, cy * 1.45f, 4);
        float c_mask = pvc02v_lv_smoothstep(0.49f, 0.74f, c_raw);
        c_mask *= pvc02v_lv_smoothstep(0.03f, 0.18f, fy) *
                  pvc02v_lv_smoothstep(0.84f, 0.42f, fy);
        if (c_mask > 0.001f) {
            float sun_lit = pvc02v_lv_clampf(0.45f + sun_wide * 0.75f, 0.0f, 1.0f);
            float cr = pvc02v_lv_lerpf(0.74f, 1.00f, sun_lit);
            float cg = pvc02v_lv_lerpf(0.78f, 0.96f, sun_lit);
            float cb = pvc02v_lv_lerpf(0.85f, 0.91f, sun_lit);
            float alpha = c_mask * 0.72f;
            sr = pvc02v_lv_lerpf(sr, cr, alpha);
            sg = pvc02v_lv_lerpf(sg, cg, alpha);
            sb = pvc02v_lv_lerpf(sb, cb, alpha);
        }
    }

    /* 3-layer snow-capped alpine peaks */
    float far_ridge = 178.0f
        - 58.0f * expf(-powf((fx - 0.18f) / 0.14f, 2.0f))
        - 72.0f * expf(-powf((fx - 0.46f) / 0.16f, 2.0f))
        - 54.0f * expf(-powf((fx - 0.80f) / 0.17f, 2.0f))
        - 22.0f * (pvc02v_lv_fbm2(fx * 9.0f + 1.1f, 0.5f, 4) - 0.5f);

    float mid_ridge = 216.0f
        - 78.0f * expf(-powf((fx - 0.30f) / 0.13f, 2.0f))
        - 66.0f * expf(-powf((fx - 0.64f) / 0.14f, 2.0f))
        - 42.0f * expf(-powf((fx - 0.92f) / 0.11f, 2.0f))
        - 26.0f * (pvc02v_lv_fbm2(fx * 11.5f + 4.7f, 1.7f, 4) - 0.5f);

    float near_ridge = 250.0f
        - 62.0f * expf(-powf((fx - 0.11f) / 0.11f, 2.0f))
        - 52.0f * expf(-powf((fx - 0.52f) / 0.12f, 2.0f))
        - 70.0f * expf(-powf((fx - 0.84f) / 0.12f, 2.0f))
        - 20.0f * (pvc02v_lv_fbm2(fx * 15.0f + 8.3f, 3.1f, 4) - 0.5f);

    const float haze_r = 0.72f;
    const float haze_g = 0.78f;
    const float haze_b = 0.87f;

    /* Layer 1: Far alpine range */
    if ((float)y >= far_ridge) {
        float depth = (float)y - far_ridge;
        float gully = pvc02v_lv_fbm2(fx * 26.0f + 2.0f, (float)y * 0.045f, 4);
        float slope = pvc02v_lv_noise2(fx * 16.0f + 0.3f, (float)y * 0.025f) - 0.5f;
        float snow = pvc02v_lv_smoothstep(0.46f, 0.64f,
                                          1.0f - depth / 68.0f + (gully - 0.5f) * 0.55f);
        float mr = pvc02v_lv_lerpf(0.32f, 0.86f, snow) + slope * 0.05f;
        float mg = pvc02v_lv_lerpf(0.39f, 0.88f, snow) + slope * 0.05f;
        float mb = pvc02v_lv_lerpf(0.52f, 0.93f, snow) + slope * 0.04f;
        /* Heavy atmospheric haze */
        sr = pvc02v_lv_lerpf(mr, haze_r, 0.52f);
        sg = pvc02v_lv_lerpf(mg, haze_g, 0.52f);
        sb = pvc02v_lv_lerpf(mb, haze_b, 0.52f);
    }

    /* Layer 2: Mid alpine range */
    if ((float)y >= mid_ridge) {
        float depth = (float)y - mid_ridge;
        float gully = pvc02v_lv_fbm2(fx * 34.0f + 5.1f, (float)y * 0.06f, 4);
        float ridge_lit = pvc02v_lv_noise2(fx * 20.0f + 1.4f, (float)y * 0.03f);
        float snow = pvc02v_lv_smoothstep(0.44f, 0.62f,
                                          1.0f - depth / 58.0f + (gully - 0.48f) * 0.68f);
        float rock_r = pvc02v_lv_lerpf(0.20f, 0.36f, ridge_lit);
        float rock_g = pvc02v_lv_lerpf(0.25f, 0.40f, ridge_lit);
        float rock_b = pvc02v_lv_lerpf(0.34f, 0.49f, ridge_lit);
        float snow_r = pvc02v_lv_lerpf(0.78f, 0.96f, ridge_lit);
        float snow_g = pvc02v_lv_lerpf(0.83f, 0.96f, ridge_lit);
        float snow_b = pvc02v_lv_lerpf(0.90f, 0.98f, ridge_lit);
        float mr = pvc02v_lv_lerpf(rock_r, snow_r, snow);
        float mg = pvc02v_lv_lerpf(rock_g, snow_g, snow);
        float mb = pvc02v_lv_lerpf(rock_b, snow_b, snow);
        float haze = 0.28f + 0.14f * pvc02v_lv_smoothstep(220.0f, 290.0f, (float)y);
        sr = pvc02v_lv_lerpf(mr, haze_r, haze);
        sg = pvc02v_lv_lerpf(mg, haze_g, haze);
        sb = pvc02v_lv_lerpf(mb, haze_b, haze);
    }

    /* Layer 3: Near alpine range */
    if ((float)y >= near_ridge) {
        float depth = (float)y - near_ridge;
        float gully = pvc02v_lv_fbm2(fx * 44.0f + 9.2f, (float)y * 0.075f, 4);
        float detail = pvc02v_lv_noise2(fx * 28.0f, (float)y * 0.045f);
        float snow = pvc02v_lv_smoothstep(0.48f, 0.66f,
                                          1.0f - depth / 44.0f + (gully - 0.48f) * 0.72f);
        float tree_band = pvc02v_lv_smoothstep(256.0f, 286.0f, (float)y);
        float rock_r = pvc02v_lv_lerpf(0.14f, 0.28f, detail);
        float rock_g = pvc02v_lv_lerpf(0.18f, 0.31f, detail);
        float rock_b = pvc02v_lv_lerpf(0.24f, 0.36f, detail);
        /* Pine foothill tint near shore */
        rock_r = pvc02v_lv_lerpf(rock_r, 0.11f + 0.06f * detail, tree_band);
        rock_g = pvc02v_lv_lerpf(rock_g, 0.21f + 0.09f * detail, tree_band);
        rock_b = pvc02v_lv_lerpf(rock_b, 0.15f + 0.05f * detail, tree_band);

        float mr = pvc02v_lv_lerpf(rock_r, 0.93f, snow);
        float mg = pvc02v_lv_lerpf(rock_g, 0.94f, snow);
        float mb = pvc02v_lv_lerpf(rock_b, 0.97f, snow);
        float haze = 0.12f * pvc02v_lv_smoothstep(245.0f, 290.0f, (float)y);
        sr = pvc02v_lv_lerpf(mr, haze_r, haze);
        sg = pvc02v_lv_lerpf(mg, haze_g, haze);
        sb = pvc02v_lv_lerpf(mb, haze_b, haze);
    }

    *out_r = pvc02v_lv_clampf(sr, 0.0f, 1.0f);
    *out_g = pvc02v_lv_clampf(sg, 0.0f, 1.0f);
    *out_b = pvc02v_lv_clampf(sb, 0.0f, 1.0f);
}

static void pvc02v_lv_render_default_scene(PVC02VState *s)
{
    if (!s->lv_base_fb) {
        return;
    }

    const int W = PVC02V_LV_W;
    const int H = PVC02V_LV_H;
    float *rbuf = g_new(float, (size_t)W * (size_t)H * 3u);

    /* 1. Sky + volumetric sun + clouds + 3-layer snow-capped alpine peaks (y = 0..289) */
    for (int y = 0; y < 290; y++) {
        for (int x = 0; x < W; x++) {
            float r, g, b;
            pvc02v_lv_sample_sky_mountain(x, y, &r, &g, &b);
            size_t idx = ((size_t)y * (size_t)W + (size_t)x) * 3u;
            rbuf[idx + 0] = r;
            rbuf[idx + 1] = g;
            rbuf[idx + 2] = b;
        }
    }

    /* 2. Shimmering lake reflection (y = 290..365) */
    for (int y = 290; y <= 365; y++) {
        float t = (float)(y - 290) / 75.0f;
        float ripple_amp = 1.2f + t * 5.5f;
        for (int x = 0; x < W; x++) {
            float wave = sinf((float)y * 0.62f + (float)x * 0.035f) * ripple_amp +
                         (pvc02v_lv_noise2((float)x * 0.06f, (float)y * 0.35f) - 0.5f) *
                         (ripple_amp * 1.6f);
            int rx = x + (int)wave;
            if (rx < 0) {
                rx = 0;
            }
            if (rx >= W) {
                rx = W - 1;
            }
            int ry = 289 - (int)((float)(y - 290) * 2.55f);
            if (ry < 0) {
                ry = 0;
            }
            size_t sidx = ((size_t)ry * (size_t)W + (size_t)rx) * 3u;
            float r = rbuf[sidx + 0] * 0.72f + 0.05f;
            float g = rbuf[sidx + 1] * 0.78f + 0.08f;
            float b = rbuf[sidx + 2] * 0.84f + 0.11f;

            /* Specular sun-path shimmer across the lake */
            float sun_dx = fabsf((float)x - 656.0f) / (26.0f + t * 64.0f);
            if (sun_dx < 2.5f) {
                float spark = pvc02v_lv_noise2((float)x * 0.14f, (float)y * 0.85f);
                float glint = expf(-sun_dx * sun_dx) *
                              pvc02v_lv_smoothstep(0.56f, 0.88f, spark);
                r += glint * 0.55f;
                g += glint * 0.48f;
                b += glint * 0.34f;
            }

            /* Shoreline edge darkening */
            float shore = pvc02v_lv_smoothstep(290.0f, 294.0f, (float)y);
            r *= pvc02v_lv_lerpf(0.65f, 1.0f, shore);
            g *= pvc02v_lv_lerpf(0.65f, 1.0f, shore);
            b *= pvc02v_lv_lerpf(0.70f, 1.0f, shore);

            size_t didx = ((size_t)y * (size_t)W + (size_t)x) * 3u;
            rbuf[didx + 0] = pvc02v_lv_clampf(r, 0.0f, 1.0f);
            rbuf[didx + 1] = pvc02v_lv_clampf(g, 0.0f, 1.0f);
            rbuf[didx + 2] = pvc02v_lv_clampf(b, 0.0f, 1.0f);
        }
    }

    /* 3. Studio tabletop (y = 366..479) */
    for (int y = 366; y < H; y++) {
        float t = (float)(y - 366) / (float)(H - 366);
        float edge_hl = expf(-((float)(y - 366)) * 0.45f) * 0.12f;
        for (int x = 0; x < W; x++) {
            float grain = pvc02v_lv_fbm2((float)x * 0.018f, (float)y * 0.11f, 3);
            float base = pvc02v_lv_lerpf(0.17f, 0.10f, t) + (grain - 0.5f) * 0.032f + edge_hl;
            /* Warm overhead studio key-light falloff */
            float lx = ((float)x - 432.0f) / 480.0f;
            float key = 1.0f - 0.25f * lx * lx;
            float r = base * key * 1.04f;
            float g = base * key * 1.00f;
            float b = base * key * 0.96f;

            /* Soft contact shadows beneath foreground cards */
            if (y >= 404 && y <= 424) {
                float sy = 1.0f - fabsf((float)y - 411.0f) / 13.0f;
                if (sy > 0.0f) {
                    float sh1 = pvc02v_lv_smoothstep(162.0f, 178.0f, (float)x) *
                                pvc02v_lv_smoothstep(494.0f, 478.0f, (float)x);
                    float sh2 = pvc02v_lv_smoothstep(514.0f, 530.0f, (float)x) *
                                pvc02v_lv_smoothstep(702.0f, 686.0f, (float)x);
                    float sh = (sh1 > sh2 ? sh1 : sh2) * sy * 0.55f;
                    r *= (1.0f - sh);
                    g *= (1.0f - sh);
                    b *= (1.0f - sh);
                }
            }

            size_t didx = ((size_t)y * (size_t)W + (size_t)x) * 3u;
            rbuf[didx + 0] = pvc02v_lv_clampf(r, 0.0f, 1.0f);
            rbuf[didx + 1] = pvc02v_lv_clampf(g, 0.0f, 1.0f);
            rbuf[didx + 2] = pvc02v_lv_clampf(b, 0.0f, 1.0f);
        }
    }

    /* 4. 7 optical bokeh circles */
    static const struct {
        float cx, cy, rad, r, g, b, alpha;
    } bokeh[7] = {
        { 118.0f, 112.0f, 34.0f, 1.00f, 0.92f, 0.72f, 0.16f },
        { 225.0f, 152.0f, 22.0f, 0.80f, 0.92f, 1.00f, 0.14f },
        { 365.0f,  94.0f, 28.0f, 1.00f, 0.86f, 0.78f, 0.13f },
        { 512.0f, 136.0f, 38.0f, 1.00f, 0.95f, 0.82f, 0.15f },
        { 748.0f, 168.0f, 30.0f, 1.00f, 0.84f, 0.62f, 0.17f },
        { 112.0f, 324.0f, 25.0f, 0.78f, 0.90f, 1.00f, 0.16f },
        { 772.0f, 330.0f, 29.0f, 1.00f, 0.90f, 0.68f, 0.18f },
    };
    for (int i = 0; i < 7; i++) {
        int x0 = (int)floorf(bokeh[i].cx - bokeh[i].rad - 2.0f);
        int x1 = (int)ceilf(bokeh[i].cx + bokeh[i].rad + 2.0f);
        int y0 = (int)floorf(bokeh[i].cy - bokeh[i].rad - 2.0f);
        int y1 = (int)ceilf(bokeh[i].cy + bokeh[i].rad + 2.0f);
        if (x0 < 0) { x0 = 0; }
        if (y0 < 0) { y0 = 0; }
        if (x1 >= W) { x1 = W - 1; }
        if (y1 >= H) { y1 = H - 1; }
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                float dx = (float)x - bokeh[i].cx;
                float dy = (float)y - bokeh[i].cy;
                float d = sqrtf(dx * dx + dy * dy) / bokeh[i].rad;
                if (d < 1.05f) {
                    float disc = pvc02v_lv_smoothstep(1.04f, 0.90f, d);
                    float rim = 0.78f + 0.30f * pvc02v_lv_smoothstep(0.60f, 0.92f, d);
                    float a = bokeh[i].alpha * disc * rim;
                    size_t idx = ((size_t)y * (size_t)W + (size_t)x) * 3u;
                    rbuf[idx + 0] = pvc02v_lv_clampf(rbuf[idx + 0] + bokeh[i].r * a, 0.0f, 1.0f);
                    rbuf[idx + 1] = pvc02v_lv_clampf(rbuf[idx + 1] + bokeh[i].g * a, 0.0f, 1.0f);
                    rbuf[idx + 2] = pvc02v_lv_clampf(rbuf[idx + 2] + bokeh[i].b * a, 0.0f, 1.0f);
                }
            }
        }
    }

    /* 5. Foreground 24-patch X-Rite Macbeth ColorChecker (170..486, 244..408) */
    static const uint32_t macbeth[24] = {
        /* Row 0 */
        0x735244u, 0xC29682u, 0x627A9Du, 0x576C43u, 0x8580B1u, 0x67BDBAu,
        /* Row 1 */
        0xD67E2Cu, 0x505BA6u, 0xC15A63u, 0x5E3C6Cu, 0x9DBC40u, 0xE0A32Eu,
        /* Row 2 */
        0x383D96u, 0x469449u, 0xAF363Cu, 0xE7C71Fu, 0xBB5695u, 0x0885A1u,
        /* Row 3 */
        0xF3F3F2u, 0xC8C8C8u, 0xA0A0A0u, 0x7A7A7Au, 0x555555u, 0x343434u,
    };
    const int cc_x0 = 170, cc_y0 = 244, cc_x1 = 486, cc_y1 = 408;
    const int cc_pad = 10;
    const int cc_gap = 6;
    const int cc_cols = 6, cc_rows = 4;
    const int patch_w = (cc_x1 - cc_x0 - 2 * cc_pad - (cc_cols - 1) * cc_gap) / cc_cols;
    const int patch_h = (cc_y1 - cc_y0 - 2 * cc_pad - (cc_rows - 1) * cc_gap) / cc_rows;

    for (int y = cc_y0; y <= cc_y1; y++) {
        for (int x = cc_x0; x <= cc_x1; x++) {
            bool border = (x == cc_x0 || x == cc_x1 || y == cc_y0 || y == cc_y1);
            float r = border ? 0.22f : 0.085f;
            float g = border ? 0.22f : 0.085f;
            float b = border ? 0.23f : 0.090f;

            int lx = x - (cc_x0 + cc_pad);
            int ly = y - (cc_y0 + cc_pad);
            if (lx >= 0 && ly >= 0) {
                int col = lx / (patch_w + cc_gap);
                int row = ly / (patch_h + cc_gap);
                int px = lx % (patch_w + cc_gap);
                int py = ly % (patch_h + cc_gap);
                if (col < cc_cols && row < cc_rows && px < patch_w && py < patch_h) {
                    uint32_t c = macbeth[row * cc_cols + col];
                    r = (float)((c >> 16) & 0xFFu) / 255.0f;
                    g = (float)((c >> 8) & 0xFFu) / 255.0f;
                    b = (float)(c & 0xFFu) / 255.0f;
                }
            }
            size_t idx = ((size_t)y * (size_t)W + (size_t)x) * 3u;
            rbuf[idx + 0] = r;
            rbuf[idx + 1] = g;
            rbuf[idx + 2] = b;
        }
    }

    /* 6. Foreground 16-spoke anti-aliased Siemens Star & ISO 12233 slanted-edge
     *    focus card (522..694, 244..408) */
    const int fc_x0 = 522, fc_y0 = 244, fc_x1 = 694, fc_y1 = 408;
    const float star_cx = 588.0f;
    const float star_cy = 326.0f;
    const float star_r = 52.0f;
    const float hub_r = 4.5f;

    for (int y = fc_y0; y <= fc_y1; y++) {
        for (int x = fc_x0; x <= fc_x1; x++) {
            bool outer = (x == fc_x0 || x == fc_x1 || y == fc_y0 || y == fc_y1);
            bool inner = (x == fc_x0 + 4 || x == fc_x1 - 4 ||
                          y == fc_y0 + 4 || y == fc_y1 - 4);
            float v = 0.93f;
            if (outer) {
                v = 0.16f;
            } else if (inner && x >= fc_x0 + 4 && x <= fc_x1 - 4 &&
                       y >= fc_y0 + 4 && y <= fc_y1 - 4) {
                v = 0.72f;
            }

            /* 16-spoke Siemens Star (32 alternating wedges) with analytic AA */
            float dx = (float)x - star_cx;
            float dy = (float)y - star_cy;
            float r = sqrtf(dx * dx + dy * dy);
            if (r <= star_r + 1.5f) {
                float edge_aa = pvc02v_lv_smoothstep(star_r + 1.0f, star_r - 0.5f, r);
                float star_v = 0.50f;
                if (r > hub_r) {
                    float theta = atan2f(dy, dx);
                    float s = sinf(16.0f * theta);
                    /* Analytic derivative |d(sin(16*theta))/d(pixel)| ~ 16 / r */
                    float aa = pvc02v_lv_clampf(14.0f / r, 0.04f, 0.95f);
                    float spoke = pvc02v_lv_smoothstep(-aa, aa, s);
                    star_v = pvc02v_lv_lerpf(0.07f, 0.95f, spoke);
                } else {
                    float hub = pvc02v_lv_smoothstep(hub_r, hub_r - 1.2f, r);
                    star_v = pvc02v_lv_lerpf(0.50f, 0.12f, hub);
                }
                v = pvc02v_lv_lerpf(v, star_v, edge_aa);
                /* Thin dark outer ring around Siemens Star */
                float ring = 1.0f - fabsf(r - star_r) / 1.2f;
                if (ring > 0.0f) {
                    v = pvc02v_lv_lerpf(v, 0.12f, ring);
                }
            }

            /* ISO 12233 slanted-edge focus target on right half (x=646..686, y=262..390) */
            if (x >= 646 && x <= 686 && y >= 262 && y <= 390) {
                /* 5-degree slanted vertical edge */
                float edge_x = 666.0f + ((float)y - 326.0f) * 0.0875f;
                float sd = (float)x - edge_x;
                float slant = pvc02v_lv_smoothstep(-0.75f, 0.75f, sd);
                /* Alternate polarity at y = 326 to form a 2x2 slanted-edge quad */
                float edge_y = 326.0f - ((float)x - 666.0f) * 0.0875f;
                float v_split = pvc02v_lv_smoothstep(-0.75f, 0.75f, (float)y - edge_y);
                float quad = pvc02v_lv_lerpf(slant, 1.0f - slant, v_split);
                v = pvc02v_lv_lerpf(0.08f, 0.94f, quad);
                if (x == 646 || x == 686 || y == 262 || y == 390) {
                    v = 0.22f;
                }
            }

            /* Top/bottom micro focus fiducial bars */
            if ((y >= 252 && y <= 256) || (y >= 396 && y <= 400)) {
                if (x >= 538 && x <= 638) {
                    int bar = (x - 538) / 4;
                    v = (bar & 1) ? 0.92f : 0.10f;
                }
            }

            size_t idx = ((size_t)y * (size_t)W + (size_t)x) * 3u;
            rbuf[idx + 0] = v;
            rbuf[idx + 1] = v;
            rbuf[idx + 2] = v * 0.99f;
        }
    }

    /* 7. 11% M43 corner vignette and pack into lv_base_fb (0x00RRGGBB) */
    const float cx = (float)W * 0.5f;
    const float cy = (float)H * 0.5f;
    for (int y = 0; y < H; y++) {
        float ny = ((float)y - cy) / cy;
        for (int x = 0; x < W; x++) {
            float nx = ((float)x - cx) / cx;
            float r2 = (nx * nx + ny * ny) * 0.5f; /* 0 at center, 1 at corners */
            float vig = 1.0f - 0.11f * r2 * r2;
            size_t idx = ((size_t)y * (size_t)W + (size_t)x) * 3u;
            s->lv_base_fb[y * W + x] = pvc02v_lv_pack_rgb(
                rbuf[idx + 0] * vig,
                rbuf[idx + 1] * vig,
                rbuf[idx + 2] * vig);
        }
    }

    g_free(rbuf);
}

static void pvc02v_lv_update_exposure(PVC02VState *s, bool force)
{
    if (s->raw_loaded || !s->lv_base_fb || !s->lv_fb) {
        return;
    }

    int eff_exp = (s->exp_dial >= 0 && s->exp_dial <= 18) ? s->exp_dial : 9;
    if (!force && eff_exp == s->lv_applied_exp && !s->lv_anim) {
        return;
    }
    s->lv_applied_exp = eff_exp;

    const size_t npix = (size_t)PVC02V_LV_W * (size_t)PVC02V_LV_H;
    if (eff_exp == 9 && !s->lv_anim) {
        memcpy(s->lv_fb, s->lv_base_fb, npix * sizeof(uint32_t));
        s->osd_dirty = true;
        return;
    }

    /* Build 256-entry filmic sRGB LUT for ev = (eff_exp - 9) / 3.0f (-3..+3 EV) */
    float ev = (float)(eff_exp - 9) / 3.0f;
    float gain = powf(2.0f, ev);
    uint8_t lut[256];

    for (int i = 0; i < 256; i++) {
        float c = (float)i / 255.0f;
        float lin = (c <= 0.04045f)
            ? (c / 12.92f)
            : powf((c + 0.055f) / 1.055f, 2.4f);
        lin *= gain;
        /* C1-continuous soft highlight shoulder above 0.75 linear */
        if (lin > 0.75f) {
            float over = lin - 0.75f;
            lin = 0.75f + 0.25f * (over / (over + 0.25f));
        }
        float out = (lin <= 0.0031308f)
            ? (12.92f * lin)
            : (1.055f * powf(lin, 1.0f / 2.4f) - 0.055f);
        int v = (int)(pvc02v_lv_clampf(out, 0.0f, 1.0f) * 255.0f + 0.5f);
        lut[i] = (uint8_t)v;
    }

    if (!s->lv_anim) {
        for (size_t i = 0; i < npix; i++) {
            uint32_t px = s->lv_base_fb[i];
            uint32_t r = lut[(px >> 16) & 0xFFu];
            uint32_t g = lut[(px >> 8) & 0xFFu];
            uint32_t b = lut[px & 0xFFu];
            s->lv_fb[i] = (r << 16) | (g << 8) | b;
        }
    } else {
        float phase = (float)s->lv_anim_phase * 0.45f;
        for (int y = 0; y < PVC02V_LV_H; y++) {
            int row_off = y * PVC02V_LV_W;
            int shift = 0;
            if (y >= 290 && y <= 365) {
                shift = (int)roundf(sinf(phase + (float)y * 0.35f) * 1.5f);
            }
            for (int x = 0; x < PVC02V_LV_W; x++) {
                int sx = x;
                /* Keep foreground test charts rock-steady while lake gently shimmers */
                if (shift != 0 && !(x >= 170 && x <= 486 && y >= 244 && y <= 408) &&
                    !(x >= 522 && x <= 694 && y >= 244 && y <= 408)) {
                    sx = x + shift;
                    if (sx < 0) {
                        sx = 0;
                    }
                    if (sx >= PVC02V_LV_W) {
                        sx = PVC02V_LV_W - 1;
                    }
                }
                uint32_t px = s->lv_base_fb[row_off + sx];
                uint32_t r = lut[(px >> 16) & 0xFFu];
                uint32_t g = lut[(px >> 8) & 0xFFu];
                uint32_t b = lut[px & 0xFFu];
                s->lv_fb[row_off + x] = (r << 16) | (g << 8) | b;
            }
        }
    }

    s->osd_dirty = true;
}

static void pvc02v_lv_anim_tick(void *opaque)
{
    PVC02VState *s = opaque;
    if (!s->lv_anim) {
        return;
    }
    s->lv_anim_phase++;
    if (pvc02v_lv_visible(s)) {
        pvc02v_lv_update_exposure(s, true);
    }
    timer_mod(s->lv_anim_timer,
              qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 125);
}

static void pvc02v_lv_init(PVC02VState *s)
{
    const char *env_lv = getenv("PVC02V_LIVEVIEW");
    const char *env_anim = getenv("PVC02V_LV_ANIM");
    const char *env_img = getenv("PVC02V_LV_IMAGE");

    s->lv_enabled = !(env_lv && strcmp(env_lv, "0") == 0);
    s->lv_anim = (env_anim && strcmp(env_anim, "1") == 0);
    s->lv_applied_exp = -999;
    s->lv_anim_phase = 0;
    s->lv_anim_timer = NULL;
    s->lv_base_fb = NULL;
    s->lv_fb = NULL;

    if (!s->lv_enabled) {
        return;
    }

    size_t npix = (size_t)PVC02V_LV_W * (size_t)PVC02V_LV_H;
    s->lv_base_fb = g_new0(uint32_t, npix);
    s->lv_fb = g_new0(uint32_t, npix);

    if (env_img && env_img[0] != '\0') {
        if (!pvc02v_lv_load_image(s, env_img)) {
            fprintf(stderr,
                    "[pvc02v] warning: failed to load PVC02V_LV_IMAGE='%s', "
                    "falling back to default scene\n",
                    env_img);
            pvc02v_lv_render_default_scene(s);
        }
    } else {
        pvc02v_lv_render_default_scene(s);
    }

    pvc02v_lv_update_exposure(s, true);

    if (s->lv_anim) {
        s->lv_anim_timer = timer_new_ms(QEMU_CLOCK_REALTIME,
                                        pvc02v_lv_anim_tick, s);
        timer_mod(s->lv_anim_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 125);
    }
}
