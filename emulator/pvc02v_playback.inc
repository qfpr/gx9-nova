/*
 * Panasonic LUMIX DC-GX9 (pvc02v) Hardware JPEG Decoder & Playback Plane.
 *
 * Implements:
 *   1. Venus Hardware JPEG Decoder MMIO (0x7C156000..0x7C157FFF, 8 KiB)
 *      with a self-contained, zero-dependency pure-C baseline JPEG decoder
 *      that decodes guest DDR JPEG bitstreams to Y + NV16/NV12/444 planes.
 *   2. AVIO Playback video plane renderer (pvc02v_playback_render_plane)
 *      that reads AVIO PicSource structs (0x05F8DC10/DC60/DCB0) when in
 *      Playback mode ([0x05EC7098] == 2) and outputs 864x480 XRGB8888.
 *
 * Included by vcam/pvc02v.c after PVC02VState, PVC02V_RAM_SIZE,
 * PVC02V_GIC_DIST, PVC02V_LV_W (864), and PVC02V_LV_H (480) are defined.
 */

#define PVC02V_JDEC_BASE        0x7C156000ULL
#define PVC02V_JDEC_SIZE        0x2000ULL
#define PVC02V_IRQ_JDEC_145     (145 - 32)
#define PVC02V_IRQ_JDEC_148     (148 - 32)
#define PVC02V_IRQ_JDEC_150     (150 - 32)

/* =========================================================================
 * Part 1: Self-contained Pure-C Baseline JPEG Decoder (SOF0/SOF1 -> YCbCr)
 * ========================================================================= */

typedef struct PVC02VJpegHuff {
    uint8_t fast_sym[256];
    uint8_t fast_len[256];      /* 0 = miss (code > 8 bits or invalid) */
    int32_t mincode[17];
    int32_t maxcode[17];
    int32_t valptr[17];
    uint8_t syms[256];
    int total_syms;
    bool valid;
} PVC02VJpegHuff;

typedef struct PVC02VJpegComp {
    uint8_t id;
    uint8_t h;
    uint8_t v;
    uint8_t tq;
    uint8_t td;
    uint8_t ta;
    int dc_pred;
} PVC02VJpegComp;

typedef struct PVC02VJpegImage {
    int width;
    int height;
    int ncomp;
    uint8_t *y;
    uint8_t *cb;
    uint8_t *cr;
} PVC02VJpegImage;

typedef struct PVC02VJpegBits {
    const uint8_t *data;
    size_t len;
    size_t pos;
    uint32_t buf;
    int cnt;
    int marker;                 /* non-zero when a 0xFFxx marker was seen */
} PVC02VJpegBits;

static const uint8_t pvc02v_jpeg_zigzag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

static inline uint8_t pvc02v_clamp_u8(int v)
{
    if (v < 0) {
        return 0;
    }
    if (v > 255) {
        return 255;
    }
    return (uint8_t)v;
}

static inline uint16_t pvc02v_jpeg_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void pvc02v_jpeg_huff_build(PVC02VJpegHuff *h, const uint8_t counts[16],
                                   const uint8_t *syms, int total)
{
    memset(h, 0, sizeof(*h));
    if (total > 256) {
        total = 256;
    }
    memcpy(h->syms, syms, (size_t)total);
    h->total_syms = total;

    int code = 0;
    int idx = 0;
    for (int bits = 1; bits <= 16; bits++) {
        int c = counts[bits - 1];
        if (c == 0) {
            h->mincode[bits] = 0;
            h->maxcode[bits] = -1;
            h->valptr[bits] = idx;
        } else {
            h->valptr[bits] = idx;
            h->mincode[bits] = code;
            for (int i = 0; i < c && idx < total; i++) {
                if (bits <= 8) {
                    int shift = 8 - bits;
                    int base = code << shift;
                    int fill = 1 << shift;
                    for (int k = 0; k < fill; k++) {
                        int slot = base + k;
                        if (slot >= 0 && slot < 256) {
                            h->fast_sym[slot] = syms[idx];
                            h->fast_len[slot] = (uint8_t)bits;
                        }
                    }
                }
                code++;
                idx++;
            }
            h->maxcode[bits] = code - 1;
        }
        code <<= 1;
    }
    h->valid = true;
}

static void pvc02v_jpeg_fill_bits(PVC02VJpegBits *b)
{
    while (b->cnt <= 24) {
        uint8_t byte = 0;
        if (b->marker == 0 && b->pos < b->len) {
            byte = b->data[b->pos++];
            if (byte == 0xFF) {
                while (b->pos < b->len && b->data[b->pos] == 0xFF) {
                    b->pos++;
                }
                if (b->pos >= b->len) {
                    b->marker = 0xD9;
                    byte = 0;
                } else {
                    uint8_t next = b->data[b->pos++];
                    if (next == 0x00) {
                        byte = 0xFF; /* stuffed literal 0xFF */
                    } else {
                        b->marker = next;
                        byte = 0;
                    }
                }
            }
        }
        b->buf = (b->buf << 8) | (uint32_t)byte;
        b->cnt += 8;
    }
}

static inline uint32_t pvc02v_jpeg_peek_bits(PVC02VJpegBits *b, int n)
{
    if (b->cnt < n) {
        pvc02v_jpeg_fill_bits(b);
    }
    return (b->buf >> (b->cnt - n)) & ((1u << n) - 1u);
}

static inline uint32_t pvc02v_jpeg_get_bits(PVC02VJpegBits *b, int n)
{
    if (n == 0) {
        return 0;
    }
    if (b->cnt < n) {
        pvc02v_jpeg_fill_bits(b);
    }
    b->cnt -= n;
    return (b->buf >> b->cnt) & ((1u << n) - 1u);
}

static inline int pvc02v_jpeg_extend(int v, int nbits)
{
    if (nbits == 0) {
        return 0;
    }
    int vt = 1 << (nbits - 1);
    if (v < vt) {
        v += (-1 << nbits) + 1;
    }
    return v;
}

static int pvc02v_jpeg_decode_huff(PVC02VJpegBits *b, const PVC02VJpegHuff *h)
{
    if (!h->valid) {
        return -1;
    }
    if (b->cnt < 16) {
        pvc02v_jpeg_fill_bits(b);
    }
    uint32_t peek8 = (b->buf >> (b->cnt - 8)) & 0xFFu;
    uint8_t flen = h->fast_len[peek8];
    if (flen != 0) {
        b->cnt -= flen;
        return h->fast_sym[peek8];
    }

    int code = (int)pvc02v_jpeg_get_bits(b, 8);
    for (int bits = 9; bits <= 16; bits++) {
        code = (code << 1) | (int)pvc02v_jpeg_get_bits(b, 1);
        if (code <= h->maxcode[bits]) {
            int idx = h->valptr[bits] + (code - h->mincode[bits]);
            if (idx >= 0 && idx < h->total_syms) {
                return h->syms[idx];
            }
            return -1;
        }
    }
    return -1;
}

static void pvc02v_idct_init_table(void)
{
}

/*
 * Fast 32/64-bit fixed-point Loeffler-Ligtenberg-Moschytz (IJG jidctint)
 * 8x8 IDCT. Zero float ops, zero lrintf(), exact 13-bit cosine precision.
 */
static void pvc02v_jpeg_idct8x8(const int32_t in[64], uint8_t out[64])
{
    int32_t ws[64];

    /* Pass 1: 1D IDCT across rows (output scaled by 2*sqrt(2)*2^2 = 8*sqrt(2)) */
    for (int y = 0; y < 8; y++) {
        const int32_t *row = in + y * 8;
        int32_t *wrow = ws + y * 8;

        if ((row[1] | row[2] | row[3] | row[4] |
             row[5] | row[6] | row[7]) == 0) {
            int32_t dcval = row[0] << 2;
            wrow[0] = dcval; wrow[1] = dcval; wrow[2] = dcval; wrow[3] = dcval;
            wrow[4] = dcval; wrow[5] = dcval; wrow[6] = dcval; wrow[7] = dcval;
            continue;
        }

        int64_t z2 = row[2];
        int64_t z3 = row[6];
        int64_t z1 = (z2 + z3) * 4433;
        int64_t tmp2 = z1 - z3 * 15137;
        int64_t tmp3 = z1 + z2 * 6270;
        int64_t tmp0 = ((int64_t)row[0] + (int64_t)row[4]) << 13;
        int64_t tmp1 = ((int64_t)row[0] - (int64_t)row[4]) << 13;
        int64_t tmp10 = tmp0 + tmp3;
        int64_t tmp13 = tmp0 - tmp3;
        int64_t tmp11 = tmp1 + tmp2;
        int64_t tmp12 = tmp1 - tmp2;

        tmp0 = row[7];
        tmp1 = row[5];
        tmp2 = row[3];
        tmp3 = row[1];
        z1 = tmp0 + tmp3;
        z2 = tmp1 + tmp2;
        z3 = tmp0 + tmp2;
        int64_t z4 = tmp1 + tmp3;
        int64_t z5 = (z3 + z4) * 9633;

        tmp0 *= 2446;
        tmp1 *= 16819;
        tmp2 *= 25172;
        tmp3 *= 12299;
        z1 *= -7373;
        z2 *= -20995;
        z3 = z3 * -16069 + z5;
        z4 = z4 * -3196 + z5;

        tmp0 += z1 + z3;
        tmp1 += z2 + z4;
        tmp2 += z2 + z3;
        tmp3 += z1 + z4;

        wrow[0] = (int32_t)((tmp10 + tmp3 + 1024) >> 11);
        wrow[7] = (int32_t)((tmp10 - tmp3 + 1024) >> 11);
        wrow[1] = (int32_t)((tmp11 + tmp2 + 1024) >> 11);
        wrow[6] = (int32_t)((tmp11 - tmp2 + 1024) >> 11);
        wrow[2] = (int32_t)((tmp12 + tmp1 + 1024) >> 11);
        wrow[5] = (int32_t)((tmp12 - tmp1 + 1024) >> 11);
        wrow[3] = (int32_t)((tmp13 + tmp0 + 1024) >> 11);
        wrow[4] = (int32_t)((tmp13 - tmp0 + 1024) >> 11);
    }

    /* Pass 2: 1D IDCT down columns, descale by 2^18, and level-shift (+128) */
    for (int x = 0; x < 8; x++) {
        const int32_t *col = ws + x;

        if ((col[8 * 1] | col[8 * 2] | col[8 * 3] | col[8 * 4] |
             col[8 * 5] | col[8 * 6] | col[8 * 7]) == 0) {
            uint8_t dc_px = pvc02v_clamp_u8(((col[0] + 16) >> 5) + 128);
            out[0 * 8 + x] = dc_px; out[1 * 8 + x] = dc_px;
            out[2 * 8 + x] = dc_px; out[3 * 8 + x] = dc_px;
            out[4 * 8 + x] = dc_px; out[5 * 8 + x] = dc_px;
            out[6 * 8 + x] = dc_px; out[7 * 8 + x] = dc_px;
            continue;
        }

        int64_t z2 = col[8 * 2];
        int64_t z3 = col[8 * 6];
        int64_t z1 = (z2 + z3) * 4433;
        int64_t tmp2 = z1 - z3 * 15137;
        int64_t tmp3 = z1 + z2 * 6270;
        int64_t tmp0 = ((int64_t)col[8 * 0] + (int64_t)col[8 * 4]) << 13;
        int64_t tmp1 = ((int64_t)col[8 * 0] - (int64_t)col[8 * 4]) << 13;
        int64_t tmp10 = tmp0 + tmp3;
        int64_t tmp13 = tmp0 - tmp3;
        int64_t tmp11 = tmp1 + tmp2;
        int64_t tmp12 = tmp1 - tmp2;

        tmp0 = col[8 * 7];
        tmp1 = col[8 * 5];
        tmp2 = col[8 * 3];
        tmp3 = col[8 * 1];
        z1 = tmp0 + tmp3;
        z2 = tmp1 + tmp2;
        z3 = tmp0 + tmp2;
        int64_t z4 = tmp1 + tmp3;
        int64_t z5 = (z3 + z4) * 9633;

        tmp0 *= 2446;
        tmp1 *= 16819;
        tmp2 *= 25172;
        tmp3 *= 12299;
        z1 *= -7373;
        z2 *= -20995;
        z3 = z3 * -16069 + z5;
        z4 = z4 * -3196 + z5;

        tmp0 += z1 + z3;
        tmp1 += z2 + z4;
        tmp2 += z2 + z3;
        tmp3 += z1 + z4;

        out[0 * 8 + x] = pvc02v_clamp_u8((int)((tmp10 + tmp3 + 131072) >> 18) + 128);
        out[7 * 8 + x] = pvc02v_clamp_u8((int)((tmp10 - tmp3 + 131072) >> 18) + 128);
        out[1 * 8 + x] = pvc02v_clamp_u8((int)((tmp11 + tmp2 + 131072) >> 18) + 128);
        out[6 * 8 + x] = pvc02v_clamp_u8((int)((tmp11 - tmp2 + 131072) >> 18) + 128);
        out[2 * 8 + x] = pvc02v_clamp_u8((int)((tmp12 + tmp1 + 131072) >> 18) + 128);
        out[5 * 8 + x] = pvc02v_clamp_u8((int)((tmp12 - tmp1 + 131072) >> 18) + 128);
        out[3 * 8 + x] = pvc02v_clamp_u8((int)((tmp13 + tmp0 + 131072) >> 18) + 128);
        out[4 * 8 + x] = pvc02v_clamp_u8((int)((tmp13 - tmp0 + 131072) >> 18) + 128);
    }
}

static bool pvc02v_jpeg_decode_block(PVC02VJpegBits *b,
                                     const PVC02VJpegHuff *h_dc,
                                     const PVC02VJpegHuff *h_ac,
                                     const uint16_t qt[64],
                                     int *dc_pred,
                                     uint8_t out[64])
{
    int32_t coeff[64];
    bool has_ac = false;

    int s = pvc02v_jpeg_decode_huff(b, h_dc);
    if (s < 0 || s > 15) {
        return false;
    }
    int diff = (s > 0) ? pvc02v_jpeg_extend((int)pvc02v_jpeg_get_bits(b, s), s) : 0;
    *dc_pred += diff;
    int32_t dc_val = (*dc_pred) * (int32_t)qt[0];

    for (int k = 1; k < 64; ) {
        int rs = pvc02v_jpeg_decode_huff(b, h_ac);
        if (rs < 0) {
            return false;
        }
        int r = (rs >> 4) & 0xF;
        int sz = rs & 0xF;
        if (sz == 0) {
            if (r == 15) {
                k += 16; /* ZRL: 16 zeros */
                continue;
            }
            break; /* EOB */
        }
        k += r;
        if (k >= 64) {
            break;
        }
        int val = pvc02v_jpeg_extend((int)pvc02v_jpeg_get_bits(b, sz), sz);
        if (!has_ac) {
            memset(coeff, 0, sizeof(coeff));
            coeff[0] = dc_val;
            has_ac = true;
        }
        coeff[pvc02v_jpeg_zigzag[k]] = val * (int32_t)qt[k];
        k++;
    }

    if (!has_ac) {
        uint8_t dc_px = pvc02v_clamp_u8(((dc_val + 4) >> 3) + 128);
        memset(out, dc_px, 64);
        return true;
    }

    pvc02v_jpeg_idct8x8(coeff, out);
    return true;
}

static void pvc02v_jpeg_free(PVC02VJpegImage *img)
{
    g_free(img->y);
    g_free(img->cb);
    g_free(img->cr);
    memset(img, 0, sizeof(*img));
}

static bool pvc02v_jpeg_decode_to_yuv(const uint8_t *buf, size_t len,
                                      PVC02VJpegImage *out)
{
    memset(out, 0, sizeof(*out));
    if (!buf || len < 4 || buf[0] != 0xFF || buf[1] != 0xD8) {
        return false;
    }

    pvc02v_idct_init_table();

    uint16_t qtables[4][64];
    bool qt_valid[4] = { false, false, false, false };
    PVC02VJpegHuff huff_dc[4];
    PVC02VJpegHuff huff_ac[4];
    memset(huff_dc, 0, sizeof(huff_dc));
    memset(huff_ac, 0, sizeof(huff_ac));

    PVC02VJpegComp comps[4];
    memset(comps, 0, sizeof(comps));
    int ncomp = 0;
    int width = 0, height = 0;
    int max_h = 1, max_v = 1;
    int restart_interval = 0;
    bool sof_seen = false;
    bool sos_seen = false;
    size_t pos = 2;

    int scan_ncomp = 0;
    int scan_order[4] = { 0, 1, 2, 3 };

    while (pos + 1 < len) {
        if (buf[pos] != 0xFF) {
            pos++;
            continue;
        }
        while (pos < len && buf[pos] == 0xFF) {
            pos++;
        }
        if (pos >= len) {
            break;
        }
        uint8_t marker = buf[pos++];
        if (marker == 0x00 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) {
            continue;
        }
        if (marker == 0xD9) {
            break;
        }
        if (pos + 2 > len) {
            return false;
        }
        uint16_t seglen = pvc02v_jpeg_be16(buf + pos);
        if (seglen < 2 || pos + seglen > len) {
            return false;
        }
        const uint8_t *seg = buf + pos + 2;
        size_t pay = seglen - 2;

        if (marker == 0xDB) {
            /* DQT */
            size_t off = 0;
            while (off < pay) {
                uint8_t pqtq = seg[off++];
                int pq = (pqtq >> 4) & 0xF;
                int tq = pqtq & 0xF;
                if (tq >= 4 || (pq != 0 && pq != 1)) {
                    return false;
                }
                size_t need = (pq == 0) ? 64u : 128u;
                if (off + need > pay) {
                    return false;
                }
                if (pq == 0) {
                    for (int i = 0; i < 64; i++) {
                        qtables[tq][i] = seg[off + i];
                    }
                } else {
                    for (int i = 0; i < 64; i++) {
                        qtables[tq][i] = pvc02v_jpeg_be16(seg + off + i * 2);
                    }
                }
                qt_valid[tq] = true;
                off += need;
            }
        } else if (marker == 0xC4) {
            /* DHT */
            size_t off = 0;
            while (off < pay) {
                uint8_t tcth = seg[off++];
                int tc = (tcth >> 4) & 0xF;
                int th = tcth & 0xF;
                if (tc > 1 || th >= 4 || off + 16 > pay) {
                    return false;
                }
                const uint8_t *counts = seg + off;
                off += 16;
                int total = 0;
                for (int i = 0; i < 16; i++) {
                    total += counts[i];
                }
                if (off + (size_t)total > pay) {
                    return false;
                }
                pvc02v_jpeg_huff_build(tc == 0 ? &huff_dc[th] : &huff_ac[th],
                                       counts, seg + off, total);
                off += (size_t)total;
            }
        } else if (marker == 0xDD) {
            /* DRI */
            if (pay < 2) {
                return false;
            }
            restart_interval = pvc02v_jpeg_be16(seg);
        } else if (marker == 0xC0 || marker == 0xC1) {
            /* SOF0 / SOF1 */
            if (pay < 6) {
                return false;
            }
            uint8_t prec = seg[0];
            height = pvc02v_jpeg_be16(seg + 1);
            width = pvc02v_jpeg_be16(seg + 3);
            ncomp = seg[5];
            if (prec != 8 || width <= 0 || height <= 0 ||
                width > 16384 || height > 16384 ||
                (ncomp != 1 && ncomp != 3) ||
                pay < (size_t)(6 + ncomp * 3)) {
                return false;
            }
            max_h = 1;
            max_v = 1;
            for (int c = 0; c < ncomp; c++) {
                comps[c].id = seg[6 + c * 3];
                uint8_t hv = seg[6 + c * 3 + 1];
                comps[c].h = (hv >> 4) & 0xF;
                comps[c].v = hv & 0xF;
                comps[c].tq = seg[6 + c * 3 + 2];
                if (comps[c].h == 0 || comps[c].h > 4 ||
                    comps[c].v == 0 || comps[c].v > 4 ||
                    comps[c].tq >= 4) {
                    return false;
                }
                if (comps[c].h > max_h) {
                    max_h = comps[c].h;
                }
                if (comps[c].v > max_v) {
                    max_v = comps[c].v;
                }
            }
            sof_seen = true;
        } else if (marker == 0xDA) {
            /* SOS */
            if (!sof_seen || pay < 4) {
                return false;
            }
            scan_ncomp = seg[0];
            if ((scan_ncomp != 1 && scan_ncomp != ncomp) ||
                pay < (size_t)(1 + scan_ncomp * 2 + 3)) {
                return false;
            }
            for (int i = 0; i < scan_ncomp; i++) {
                uint8_t cid = seg[1 + i * 2];
                uint8_t tdta = seg[1 + i * 2 + 1];
                int found = -1;
                for (int c = 0; c < ncomp; c++) {
                    if (comps[c].id == cid) {
                        found = c;
                        break;
                    }
                }
                if (found < 0) {
                    found = (i < ncomp) ? i : 0;
                }
                scan_order[i] = found;
                comps[found].td = (tdta >> 4) & 0xF;
                comps[found].ta = tdta & 0xF;
                if (comps[found].td >= 4 || comps[found].ta >= 4) {
                    return false;
                }
            }
            pos += seglen;
            sos_seen = true;
            break;
        }
        /* APP0..APP15, COM, etc. are skipped cleanly */
        pos += seglen;
    }

    if (!sof_seen || !sos_seen) {
        return false;
    }
    for (int i = 0; i < scan_ncomp; i++) {
        int c = scan_order[i];
        if (!qt_valid[comps[c].tq] ||
            !huff_dc[comps[c].td].valid ||
            !huff_ac[comps[c].ta].valid) {
            return false;
        }
    }

    size_t npix = (size_t)width * (size_t)height;
    out->width = width;
    out->height = height;
    out->ncomp = ncomp;
    out->y = g_malloc0(npix);
    out->cb = g_malloc(npix);
    out->cr = g_malloc(npix);
    memset(out->cb, 128, npix);
    memset(out->cr, 128, npix);

    PVC02VJpegBits bits;
    memset(&bits, 0, sizeof(bits));
    bits.data = buf;
    bits.len = len;
    bits.pos = pos;

    int mcu_w = max_h * 8;
    int mcu_h = max_v * 8;
    int mcus_x = (width + mcu_w - 1) / mcu_w;
    int mcus_y = (height + mcu_h - 1) / mcu_h;
    int mcu_count = 0;
    uint8_t blk[64];

    for (int my = 0; my < mcus_y; my++) {
        for (int mx = 0; mx < mcus_x; mx++) {
            if (restart_interval > 0 && mcu_count > 0 &&
                (mcu_count % restart_interval) == 0) {
                for (int c = 0; c < ncomp; c++) {
                    comps[c].dc_pred = 0;
                }
                bits.buf = 0;
                bits.cnt = 0;
                if (bits.marker >= 0xD0 && bits.marker <= 0xD7) {
                    bits.marker = 0;
                } else {
                    while (bits.pos + 1 < bits.len) {
                        if (bits.data[bits.pos] == 0xFF) {
                            uint8_t m = bits.data[bits.pos + 1];
                            if (m >= 0xD0 && m <= 0xD7) {
                                bits.pos += 2;
                                bits.marker = 0;
                                break;
                            }
                        }
                        bits.pos++;
                    }
                }
            }

            int base_x = mx * mcu_w;
            int base_y = my * mcu_h;

            for (int si = 0; si < scan_ncomp; si++) {
                int c = scan_order[si];
                PVC02VJpegComp *cp = &comps[c];
                uint8_t *plane = (c == 0) ? out->y : ((c == 1) ? out->cb : out->cr);
                int sx = max_h / cp->h;
                int sy = max_v / cp->v;

                for (int bv = 0; bv < cp->v; bv++) {
                    for (int bh = 0; bh < cp->h; bh++) {
                        if (!pvc02v_jpeg_decode_block(&bits,
                                                      &huff_dc[cp->td],
                                                      &huff_ac[cp->ta],
                                                      qtables[cp->tq],
                                                      &cp->dc_pred,
                                                      blk)) {
                            /* Tolerate truncated tail gracefully */
                            return true;
                        }

                        int ox = base_x + bh * 8 * sx;
                        int oy = base_y + bv * 8 * sy;
                        if (sx == 1 && sy == 1) {
                            for (int py = 0; py < 8; py++) {
                                int dy = oy + py;
                                if (dy >= height) {
                                    break;
                                }
                                int copy_w = width - ox;
                                if (copy_w > 8) {
                                    copy_w = 8;
                                }
                                if (copy_w > 0) {
                                    memcpy(plane + (size_t)dy * (size_t)width + ox,
                                           blk + py * 8, (size_t)copy_w);
                                }
                            }
                        } else {
                            for (int py = 0; py < 8; py++) {
                                for (int ry = 0; ry < sy; ry++) {
                                    int dy = oy + py * sy + ry;
                                    if (dy >= height) {
                                        break;
                                    }
                                    uint8_t *dst_row = plane + (size_t)dy * (size_t)width;
                                    for (int px = 0; px < 8; px++) {
                                        uint8_t v = blk[py * 8 + px];
                                        int dx0 = ox + px * sx;
                                        for (int rx = 0; rx < sx; rx++) {
                                            int dx = dx0 + rx;
                                            if (dx >= width) {
                                                break;
                                            }
                                            dst_row[dx] = v;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
            mcu_count++;
        }
    }

    return true;
}

/* Bilinear sample from a uint8_t plane (w x h) at fixed-point 16.16 coords. */
static inline uint8_t pvc02v_sample_bilinear(const uint8_t *plane, int w, int h,
                                             uint32_t fx16, uint32_t fy16)
{
    int x0 = (int)(fx16 >> 16);
    int y0 = (int)(fy16 >> 16);
    if (x0 >= w - 1) {
        x0 = w - 1;
    }
    if (y0 >= h - 1) {
        y0 = h - 1;
    }
    int x1 = (x0 + 1 < w) ? (x0 + 1) : x0;
    int y1 = (y0 + 1 < h) ? (y0 + 1) : y0;
    uint32_t ax = (fx16 & 0xFFFFu) >> 8; /* 0..255 */
    uint32_t ay = (fy16 & 0xFFFFu) >> 8;
    uint32_t iax = 256u - ax;
    uint32_t iay = 256u - ay;

    const uint8_t *r0 = plane + (size_t)y0 * (size_t)w;
    const uint8_t *r1 = plane + (size_t)y1 * (size_t)w;
    uint32_t top = r0[x0] * iax + r0[x1] * ax;
    uint32_t bot = r1[x0] * iax + r1[x1] * ax;
    return (uint8_t)((top * iay + bot * ay + 32768u) >> 16);
}

/* =========================================================================
 * Part 2: Venus Hardware JPEG Decoder MMIO (0x7C156000..0x7C157FFF)
 * ========================================================================= */

static inline uint32_t pvc02v_jdec_rd32(const PVC02VState *s, hwaddr off)
{
    if (off + 4 > sizeof(s->jdec_regs)) {
        return 0;
    }
    uint32_t v = 0;
    memcpy(&v, s->jdec_regs + off, 4);
    return v;
}

static inline void pvc02v_jdec_wr32(PVC02VState *s, hwaddr off, uint32_t v)
{
    if (off + 4 <= sizeof(s->jdec_regs)) {
        memcpy(s->jdec_regs + off, &v, 4);
    }
}

static bool pvc02v_gic_irq_is_enabled(uint32_t intid)
{
    uint32_t isen = 0;
    hwaddr reg = PVC02V_GIC_DIST + 0x100u + (hwaddr)(intid / 32u) * 4u;
    address_space_read(&address_space_memory, reg,
                       MEMTXATTRS_UNSPECIFIED, &isen, 4);
    return (isen & (1u << (intid & 31u))) != 0;
}

static void pvc02v_jdec_irq_lower_cb(void *opaque)
{
    PVC02VState *s = opaque;
    if (s->jdec_irq_145) {
        qemu_irq_lower(s->jdec_irq_145);
    }
    if (s->jdec_irq_148) {
        qemu_irq_lower(s->jdec_irq_148);
    }
    if (s->jdec_irq_150) {
        qemu_irq_lower(s->jdec_irq_150);
    }
}

static void pvc02v_jdec_execute(PVC02VState *s)
{
    uint32_t ctrl         = pvc02v_jdec_rd32(s, 0x0000);
    uint32_t src_jpeg_pa  = pvc02v_jdec_rd32(s, 0x1060) & 0x3FFFFFFFu;
    uint32_t src_jpeg_sz  = pvc02v_jdec_rd32(s, 0x1064) & 0x1FFFFFFFu;
    uint32_t dst_y_pa     = pvc02v_jdec_rd32(s, 0x1078) & 0x3FFFFFFFu;
    uint32_t dst_y_stride = pvc02v_jdec_rd32(s, 0x107C);
    uint32_t dst_y_height = pvc02v_jdec_rd32(s, 0x1080);
    uint32_t dst_c_pa     = pvc02v_jdec_rd32(s, 0x1084) & 0x3FFFFFFFu;
    uint32_t dst_c_stride = pvc02v_jdec_rd32(s, 0x1088);
    uint32_t dst_c_height = pvc02v_jdec_rd32(s, 0x108C);
    uint32_t img_width    = pvc02v_jdec_rd32(s, 0x10A4);
    uint32_t img_height   = pvc02v_jdec_rd32(s, 0x10A8);
    uint32_t color_fmt    = pvc02v_jdec_rd32(s, 0x10AC) & 0x7u;
    bool is_encode        = ((ctrl >> 3) & 1u) != 0;

    if (color_fmt == 0 && (ctrl & 0x7u) != 0) {
        color_fmt = ctrl & 0x7u;
    }

    if (s->jdec_trace) {
        fprintf(stderr,
                "[jdec] exec %s src=0x%08x(%uB) dstY=0x%08x(%ux%u) "
                "dstC=0x%08x(%ux%u) img=%ux%u fmt=%u\n",
                is_encode ? "ENCODE" : "DECODE",
                src_jpeg_pa, src_jpeg_sz,
                dst_y_pa, dst_y_stride, dst_y_height,
                dst_c_pa, dst_c_stride, dst_c_height,
                img_width, img_height, color_fmt);
    }

    if (is_encode || !s->ram_ptr) {
        return;
    }

    if (src_jpeg_sz < 4 ||
        (uint64_t)src_jpeg_pa + (uint64_t)src_jpeg_sz > PVC02V_RAM_SIZE) {
        if (s->jdec_trace) {
            fprintf(stderr, "[jdec] invalid src range 0x%08x+%u\n",
                    src_jpeg_pa, src_jpeg_sz);
        }
        return;
    }

    uint8_t *src_copy = g_malloc(src_jpeg_sz);
    memcpy(src_copy, s->ram_ptr + src_jpeg_pa, src_jpeg_sz);

    PVC02VJpegImage dec;
    bool ok = pvc02v_jpeg_decode_to_yuv(src_copy, src_jpeg_sz, &dec);
    g_free(src_copy);

    if (!ok || dec.width <= 0 || dec.height <= 0) {
        if (s->jdec_trace) {
            fprintf(stderr, "[jdec] JPEG decode failed (src=0x%08x sz=%u)\n",
                    src_jpeg_pa, src_jpeg_sz);
        }
        pvc02v_jpeg_free(&dec);
        return;
    }

    uint32_t out_w = img_width ? img_width : (dst_y_stride ? dst_y_stride : (uint32_t)dec.width);
    uint32_t out_h = img_height ? img_height : (dst_y_height ? dst_y_height : (uint32_t)dec.height);
    if (dst_y_stride == 0) {
        dst_y_stride = out_w;
    }
    if (dst_y_height == 0) {
        dst_y_height = out_h;
    }
    if (dst_c_stride == 0) {
        dst_c_stride = (color_fmt == 0) ? (out_w * 2u) : dst_y_stride;
    }
    if (dst_c_height == 0) {
        dst_c_height = (color_fmt == 2) ? (out_h / 2u) : out_h;
    }

    uint32_t write_w = MIN(out_w, dst_y_stride);
    uint32_t write_h = MIN(out_h, dst_y_height);

    /* Write scaled Luma Y plane */
    if (dst_y_pa != 0 && write_w > 0 && write_h > 0 &&
        (uint64_t)dst_y_pa + (uint64_t)dst_y_height * dst_y_stride <= PVC02V_RAM_SIZE) {
        uint32_t step_x = (write_w > 1)
            ? (uint32_t)(((uint64_t)(dec.width - 1) << 16) / (write_w - 1)) : 0;
        uint32_t step_y = (write_h > 1)
            ? (uint32_t)(((uint64_t)(dec.height - 1) << 16) / (write_h - 1)) : 0;

        for (uint32_t y = 0; y < write_h; y++) {
            uint8_t *dst_row = s->ram_ptr + dst_y_pa + (size_t)y * dst_y_stride;
            uint32_t fy = y * step_y;
            uint32_t fx = 0;
            for (uint32_t x = 0; x < write_w; x++, fx += step_x) {
                dst_row[x] = pvc02v_sample_bilinear(dec.y, dec.width, dec.height, fx, fy);
            }
        }
    }

    /* Write scaled semi-planar interleaved CbCr chroma plane */
    if (dst_c_pa != 0 && write_w > 0 && write_h > 0 &&
        (uint64_t)dst_c_pa + (uint64_t)dst_c_height * dst_c_stride <= PVC02V_RAM_SIZE) {
        if (color_fmt == 2) {
            /* NV12 (4:2:0): half width pairs, half height rows */
            uint32_t cw = MIN(write_w / 2u, dst_c_stride / 2u);
            uint32_t ch = MIN(write_h / 2u, dst_c_height);
            uint32_t step_x = (cw > 1)
                ? (uint32_t)(((uint64_t)(dec.width - 1) << 16) / (cw - 1)) : 0;
            uint32_t step_y = (ch > 1)
                ? (uint32_t)(((uint64_t)(dec.height - 1) << 16) / (ch - 1)) : 0;
            for (uint32_t y = 0; y < ch; y++) {
                uint8_t *dst_row = s->ram_ptr + dst_c_pa + (size_t)y * dst_c_stride;
                uint32_t fy = y * step_y;
                uint32_t fx = 0;
                for (uint32_t x = 0; x < cw; x++, fx += step_x) {
                    dst_row[x * 2 + 0] = pvc02v_sample_bilinear(dec.cb, dec.width, dec.height, fx, fy);
                    dst_row[x * 2 + 1] = pvc02v_sample_bilinear(dec.cr, dec.width, dec.height, fx, fy);
                }
            }
        } else if (color_fmt == 1) {
            /* NV16 (4:2:2): half width pairs, full height rows */
            uint32_t cw = MIN(write_w / 2u, dst_c_stride / 2u);
            uint32_t ch = MIN(write_h, dst_c_height);
            uint32_t step_x = (cw > 1)
                ? (uint32_t)(((uint64_t)(dec.width - 1) << 16) / (cw - 1)) : 0;
            uint32_t step_y = (ch > 1)
                ? (uint32_t)(((uint64_t)(dec.height - 1) << 16) / (ch - 1)) : 0;
            for (uint32_t y = 0; y < ch; y++) {
                uint8_t *dst_row = s->ram_ptr + dst_c_pa + (size_t)y * dst_c_stride;
                uint32_t fy = y * step_y;
                uint32_t fx = 0;
                for (uint32_t x = 0; x < cw; x++, fx += step_x) {
                    dst_row[x * 2 + 0] = pvc02v_sample_bilinear(dec.cb, dec.width, dec.height, fx, fy);
                    dst_row[x * 2 + 1] = pvc02v_sample_bilinear(dec.cr, dec.width, dec.height, fx, fy);
                }
            }
        } else {
            /* 4:4:4 semi-planar CbCr: full width pairs, full height rows */
            uint32_t cw = MIN(write_w, dst_c_stride / 2u);
            uint32_t ch = MIN(write_h, dst_c_height);
            uint32_t step_x = (cw > 1)
                ? (uint32_t)(((uint64_t)(dec.width - 1) << 16) / (cw - 1)) : 0;
            uint32_t step_y = (ch > 1)
                ? (uint32_t)(((uint64_t)(dec.height - 1) << 16) / (ch - 1)) : 0;
            for (uint32_t y = 0; y < ch; y++) {
                uint8_t *dst_row = s->ram_ptr + dst_c_pa + (size_t)y * dst_c_stride;
                uint32_t fy = y * step_y;
                uint32_t fx = 0;
                for (uint32_t x = 0; x < cw; x++, fx += step_x) {
                    dst_row[x * 2 + 0] = pvc02v_sample_bilinear(dec.cb, dec.width, dec.height, fx, fy);
                    dst_row[x * 2 + 1] = pvc02v_sample_bilinear(dec.cr, dec.width, dec.height, fx, fy);
                }
            }
        }
    }

    if (s->jdec_trace) {
        fprintf(stderr, "[jdec] decoded %dx%d (%dch) -> %ux%u OK\n",
                dec.width, dec.height, dec.ncomp, write_w, write_h);
    }

    pvc02v_jpeg_free(&dec);
}

static void pvc02v_jdec_complete_cb(void *opaque)
{
    PVC02VState *s = opaque;

    pvc02v_jdec_execute(s);

    /* Mark normal decode completion */
    pvc02v_jdec_wr32(s, 0x003C, 0x40u);
    pvc02v_jdec_wr32(s, 0x1808, 1u);
    pvc02v_jdec_wr32(s, 0x0004, pvc02v_jdec_rd32(s, 0x0004) & ~1u);
    pvc02v_jdec_wr32(s, 0x1800, pvc02v_jdec_rd32(s, 0x1800) & ~1u);
    s->jdec_triggered = false;
    s->osd_dirty = true;

    /* Check firmware IRQ status word 0x0458FF24 & pulse enabled JDEC INTIDs */
    uint32_t fw_irq_cfg = 0;
    if (s->ram_ptr) {
        memcpy(&fw_irq_cfg, s->ram_ptr + 0x0458FF24, 4);
    }

    bool pulsed = false;
    if (s->jdec_irq_145 && pvc02v_gic_irq_is_enabled(145)) {
        qemu_irq_raise(s->jdec_irq_145);
        pulsed = true;
    }
    if (s->jdec_irq_148 && pvc02v_gic_irq_is_enabled(148)) {
        qemu_irq_raise(s->jdec_irq_148);
        pulsed = true;
    }
    if (s->jdec_irq_150 && pvc02v_gic_irq_is_enabled(150)) {
        qemu_irq_raise(s->jdec_irq_150);
        pulsed = true;
    }
    if (pulsed && s->jdec_irq_lower_timer) {
        timer_mod_ns(s->jdec_irq_lower_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 2000000);
    }

    if (s->jdec_trace) {
        fprintf(stderr,
                "[jdec] done: 0x003C=0x40 0x1808=1 fw[0x0458FF24]=0x%08x pulsed=%d\n",
                fw_irq_cfg, pulsed ? 1 : 0);
    }
}

static void pvc02v_jdec_schedule(PVC02VState *s)
{
    s->jdec_triggered = true;
    pvc02v_jdec_wr32(s, 0x003C, 0u);
    pvc02v_jdec_wr32(s, 0x1808, 0u);
    if (s->jdec_timer) {
        timer_mod_ns(s->jdec_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
    } else {
        pvc02v_jdec_complete_cb(s);
    }
}

static uint64_t pvc02v_jdec_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint64_t val = 0;

    for (unsigned i = 0; i < size; i++) {
        hwaddr idx = offset + i;
        if (idx < sizeof(s->jdec_regs)) {
            val |= ((uint64_t)s->jdec_regs[idx]) << (i * 8);
        }
    }
    if (s->jdec_trace && (offset == 0x0000 || offset == 0x0004 ||
                          offset == 0x003C || offset == 0x1800 ||
                          offset == 0x1808)) {
        fprintf(stderr, "[jdec] RD off=0x%04" HWADDR_PRIx " sz=%u -> 0x%" PRIx64 "\n",
                offset, size, val);
    }
    return val;
}

static void pvc02v_jdec_write(void *opaque, hwaddr offset, uint64_t value,
                              unsigned size)
{
    PVC02VState *s = opaque;

    for (unsigned i = 0; i < size; i++) {
        hwaddr idx = offset + i;
        if (idx < sizeof(s->jdec_regs)) {
            s->jdec_regs[idx] = (uint8_t)((value >> (i * 8)) & 0xFFu);
        }
    }

    if (s->jdec_trace && (offset == 0x0000 || offset == 0x0004 ||
                          offset == 0x003C || offset == 0x1034 ||
                          offset == 0x1800 || offset == 0x1808)) {
        fprintf(stderr, "[jdec] WR off=0x%04" HWADDR_PRIx " sz=%u <- 0x%" PRIx64 "\n",
                offset, size, value);
    }

    /* Soft reset (0x7C157034) */
    if (offset <= 0x1034 && offset + size > 0x1034 && value != 0) {
        if (s->jdec_timer) {
            timer_del(s->jdec_timer);
        }
        pvc02v_jdec_irq_lower_cb(s);
        pvc02v_jdec_wr32(s, 0x0004, 0u);
        pvc02v_jdec_wr32(s, 0x003C, 0u);
        pvc02v_jdec_wr32(s, 0x1800, 0u);
        pvc02v_jdec_wr32(s, 0x1808, 0u);
        s->jdec_triggered = false;
        return;
    }

    /* Start / IRQ ACK (0x7C156004) */
    if (offset <= 0x0004 && offset + size > 0x0004) {
        uint32_t r04 = pvc02v_jdec_rd32(s, 0x0004);
        if (r04 & 0x04u) {
            /* IRQ ACK */
            pvc02v_jdec_wr32(s, 0x003C, 0u);
            pvc02v_jdec_wr32(s, 0x1808, 0u);
            pvc02v_jdec_wr32(s, 0x0004, r04 & ~0x04u);
            pvc02v_jdec_irq_lower_cb(s);
        }
        if ((r04 & 0x01u) && !s->jdec_triggered &&
            (pvc02v_jdec_rd32(s, 0x1800) & 0x01u)) {
            pvc02v_jdec_schedule(s);
        }
        return;
    }

    /* Decode start trigger (0x7C157800) */
    if (offset <= 0x1800 && offset + size > 0x1800) {
        uint32_t r1800 = pvc02v_jdec_rd32(s, 0x1800);
        if ((r1800 & 0x01u) && !s->jdec_triggered &&
            (pvc02v_jdec_rd32(s, 0x0004) & 0x01u)) {
            pvc02v_jdec_schedule(s);
        }
    }
}

static const MemoryRegionOps pvc02v_jdec_ops = {
    .read = pvc02v_jdec_read,
    .write = pvc02v_jdec_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* =========================================================================
 * Part 2B: Venus Image Processor / Scaler MMIO (0x7C02C000, INTID 222/223)
 * ========================================================================= */

#define PVC02V_IMGPROC_BASE     0x7C02C000ULL
#define PVC02V_IMGPROC_SIZE     0x1000ULL
#define PVC02V_IRQ_IMGPROC_CH0  (222 - 32)
#define PVC02V_IRQ_IMGPROC_CH1  (223 - 32)

static void pvc02v_imgproc_lower_ch(PVC02VState *s, int ch)
{
    if (s->imgproc_irq[ch]) {
        qemu_irq_lower(s->imgproc_irq[ch]);
    }
}

static void pvc02v_imgproc_ch0_lower_cb(void *opaque)
{
    pvc02v_imgproc_lower_ch(opaque, 0);
}

static void pvc02v_imgproc_ch1_lower_cb(void *opaque)
{
    pvc02v_imgproc_lower_ch(opaque, 1);
}

static void pvc02v_imgproc_fire_ch(PVC02VState *s, int ch)
{
    if (s->imgproc_lower_timer[ch]) {
        timer_del(s->imgproc_lower_timer[ch]);
    }
    if (s->imgproc_irq[ch]) {
        qemu_irq_lower(s->imgproc_irq[ch]);
        qemu_irq_raise(s->imgproc_irq[ch]);
    }
    timer_mod_ns(s->imgproc_lower_timer[ch],
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 50000LL);
}

static void pvc02v_imgproc_ch0_fire_cb(void *opaque)
{
    pvc02v_imgproc_fire_ch(opaque, 0);
}

static void pvc02v_imgproc_ch1_fire_cb(void *opaque)
{
    pvc02v_imgproc_fire_ch(opaque, 1);
}

static uint64_t pvc02v_imgproc_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint64_t v = 0;
    if (offset + size <= sizeof(s->imgproc_regs)) {
        memcpy(&v, s->imgproc_regs + offset, size);
    }
    return v;
}

static uint32_t pvc02v_imgproc_dst_y_pa(int ch)
{
    hwaddr base = 0x7C02D000ULL + (ch ? 0x200ULL : 0ULL);
    uint16_t r5c = 0, r6a = 0, r6c = 0;
    address_space_read(&address_space_memory, base + 0x5Cu,
                       MEMTXATTRS_UNSPECIFIED, &r5c, 2);
    address_space_read(&address_space_memory, base + 0x6Au,
                       MEMTXATTRS_UNSPECIFIED, &r6a, 2);
    address_space_read(&address_space_memory, base + 0x6Cu,
                       MEMTXATTRS_UNSPECIFIED, &r6c, 2);
    uint32_t hi16 = ((uint32_t)r5c & 0xF000u) | ((uint32_t)r6c & 0x0FFFu);
    return ((hi16 << 16) | (uint32_t)r6a) & 0x3FFFFFFFu;
}

static void pvc02v_pb_bind_slot_y(PVC02VState *s, int slot, uint32_t y_pa)
{
    if (slot < 0 || slot >= PVC02V_PB_SLOTS || y_pa == 0) {
        return;
    }
    for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
        if (i != slot && s->pb_slot_valid[i] && s->pb_slot_y_addr[i] == y_pa) {
            s->pb_slot_valid[i] = false;
            s->pb_slot_y_addr[i] = 0;
        }
    }
    s->pb_slot_y_addr[slot] = y_pa;
}

static void pvc02v_imgproc_write(void *opaque, hwaddr offset, uint64_t value,
                                 unsigned size)
{
    PVC02VState *s = opaque;
    if (offset + size <= sizeof(s->imgproc_regs)) {
        memcpy(s->imgproc_regs + offset, &value, size);
    }
    if (offset == 0x016 && (value & 0xFFFFu) != 0) {
        uint32_t dst_y = pvc02v_imgproc_dst_y_pa(0);
        if ((value & 0x0400u) != 0 && s->pb_pending_slot[0] >= 0) {
            int pslot = s->pb_pending_slot[0];
            s->pb_pending_slot[0] = -1;
            if (dst_y != 0 && s->pb_slot_valid[pslot]) {
                pvc02v_pb_bind_slot_y(s, pslot, dst_y);
                s->osd_dirty = true;
            }
        }
        if (s->imgproc_lower_timer[0]) {
            timer_del(s->imgproc_lower_timer[0]);
        }
        if (s->imgproc_irq[0]) {
            qemu_irq_lower(s->imgproc_irq[0]);
        }
        timer_mod_ns(s->imgproc_timer[0],
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 100000LL);
        if (s->jdec_trace) {
            fprintf(stderr, "[imgproc] ch0 kick val=0x%x dstY=0x%08x -> INTID 222\n",
                    (unsigned)(value & 0xFFFFu), dst_y);
        }
    } else if (offset == 0x816 && (value & 0xFFFFu) != 0) {
        uint32_t dst_y = pvc02v_imgproc_dst_y_pa(1);
        if ((value & 0x0400u) != 0 && s->pb_pending_slot[1] >= 0) {
            int pslot = s->pb_pending_slot[1];
            s->pb_pending_slot[1] = -1;
            if (dst_y != 0 && s->pb_slot_valid[pslot]) {
                pvc02v_pb_bind_slot_y(s, pslot, dst_y);
                s->osd_dirty = true;
            }
        }
        if (s->imgproc_lower_timer[1]) {
            timer_del(s->imgproc_lower_timer[1]);
        }
        if (s->imgproc_irq[1]) {
            qemu_irq_lower(s->imgproc_irq[1]);
        }
        /* Give still-capture scaler 15 ms (~20MP pass latency, 5-10x margin over
         * cold TCG JIT) so codec pops each job before the next pass completes,
         * keeping the firmware imgproc -> codec queue depth <= 1. */
        timer_mod_ns(s->imgproc_timer[1],
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 15000000LL);
        if (s->jdec_trace) {
            fprintf(stderr, "[imgproc] ch1 kick val=0x%x dstY=0x%08x -> INTID 223\n",
                    (unsigned)(value & 0xFFFFu), dst_y);
        }
    }
}

static const MemoryRegionOps pvc02v_imgproc_ops = {
    .read = pvc02v_imgproc_read,
    .write = pvc02v_imgproc_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

static void pvc02v_playback_init(PVC02VState *s, MemoryRegion *sysmem)
{
    memset(s->jdec_regs, 0, sizeof(s->jdec_regs));
    s->jdec_triggered = false;
    s->jdec_trace = (getenv("PVC02V_JDEC_TRACE") != NULL &&
                     strcmp(getenv("PVC02V_JDEC_TRACE"), "0") != 0);

    if (s->gic) {
        s->jdec_irq_145 = qdev_get_gpio_in(s->gic, PVC02V_IRQ_JDEC_145);
        s->jdec_irq_148 = qdev_get_gpio_in(s->gic, PVC02V_IRQ_JDEC_148);
        s->jdec_irq_150 = qdev_get_gpio_in(s->gic, PVC02V_IRQ_JDEC_150);
        s->imgproc_irq[0] = qdev_get_gpio_in(s->gic, PVC02V_IRQ_IMGPROC_CH0);
        s->imgproc_irq[1] = qdev_get_gpio_in(s->gic, PVC02V_IRQ_IMGPROC_CH1);
    }

    s->jdec_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                 pvc02v_jdec_complete_cb, s);
    s->jdec_irq_lower_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                           pvc02v_jdec_irq_lower_cb, s);

    memset(s->imgproc_regs, 0, sizeof(s->imgproc_regs));
    s->imgproc_timer[0] = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                       pvc02v_imgproc_ch0_fire_cb, s);
    s->imgproc_timer[1] = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                       pvc02v_imgproc_ch1_fire_cb, s);
    s->imgproc_lower_timer[0] = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                             pvc02v_imgproc_ch0_lower_cb, s);
    s->imgproc_lower_timer[1] = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                             pvc02v_imgproc_ch1_lower_cb, s);

    if (!s->pb_fb) {
        s->pb_fb = g_new0(uint32_t, (size_t)PVC02V_LV_W * (size_t)PVC02V_LV_H);
    }
    if (!s->pb_pipe_fb) {
        s->pb_pipe_fb = g_new0(uint32_t, (size_t)PVC02V_LV_W * (size_t)PVC02V_LV_H);
    }
    for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
        if (!s->pb_slot_fb[i]) {
            s->pb_slot_fb[i] = g_new0(uint32_t, (size_t)PVC02V_LV_W * (size_t)PVC02V_LV_H);
        }
        s->pb_slot_y_addr[i] = 0;
        s->pb_slot_seq[i] = 0;
        s->pb_slot_valid[i] = false;
    }
    s->pb_slot_seq_next = 0;
    s->pb_pending_slot[0] = -1;
    s->pb_pending_slot[1] = -1;
    s->pb_active_y_addr = 0;
    s->pb_active_mute = 0;
    s->pb_decoded_valid = false;

    memory_region_init_io(&s->jdec_mr, NULL, &pvc02v_jdec_ops, s,
                          "pvc02v.jdec", PVC02V_JDEC_SIZE);
    memory_region_add_subregion_overlap(sysmem, PVC02V_JDEC_BASE,
                                        &s->jdec_mr, 2);

    memory_region_init_io(&s->imgproc_mr, NULL, &pvc02v_imgproc_ops, s,
                          "pvc02v.imgproc", PVC02V_IMGPROC_SIZE);
    memory_region_add_subregion_overlap(sysmem, PVC02V_IMGPROC_BASE,
                                        &s->imgproc_mr, 2);
}

/* =========================================================================
 * Part 2C: CODEC-ch0/1 Playback JPEG Decode Kick (0x7C064002 bit 0)
 * ========================================================================= */

/* Clear pending codec top + DMA IRQs before arming a new kick or on FW ack. */
static inline void pvc02v_codec_lower_irqs(PVC02VState *s, int ch)
{
    if (s->codec_irq_lower_timer[ch]) {
        timer_del(s->codec_irq_lower_timer[ch]);
    }
    if (s->codec_irq[ch]) {
        qemu_irq_lower(s->codec_irq[ch]);
    }
    if (s->codec_dma_irq[ch]) {
        qemu_irq_lower(s->codec_dma_irq[ch]);
    }
}

typedef struct Pvc02vPbScaleCtx {
    const PVC02VJpegImage *dec;
    uint32_t *dst_fb;
    const int *sx_tab;
    int dst_w;
    int dst_h;
    int box_x;
    int box_y;
    int box_w;
    int box_h;
    int n_stripes;
} Pvc02vPbScaleCtx;

static void pvc02v_pb_scale_stripe(size_t stripe_idx, void *opaque)
{
    const Pvc02vPbScaleCtx *ctx = (const Pvc02vPbScaleCtx *)opaque;
    int dy0 = (int)((stripe_idx * (size_t)ctx->box_h) / (size_t)ctx->n_stripes);
    int dy1 = (int)(((stripe_idx + 1) * (size_t)ctx->box_h) / (size_t)ctx->n_stripes);
    const int dst_w = ctx->dst_w;
    const int box_x = ctx->box_x;
    const int box_w = ctx->box_w;
    const int box_h = ctx->box_h;
    const int dec_w = ctx->dec->width;
    const int dec_h = ctx->dec->height;
    const uint8_t *py = ctx->dec->y;
    const uint8_t *pcb = ctx->dec->cb;
    const uint8_t *pcr = ctx->dec->cr;
    const int *sx_tab = ctx->sx_tab;

    for (int dy = dy0; dy < dy1; dy++) {
        int sy = (int)(((int64_t)dy * dec_h) / box_h);
        if (sy >= dec_h) {
            sy = dec_h - 1;
        }
        uint32_t *full_row = ctx->dst_fb + (size_t)(ctx->box_y + dy) * dst_w;
        for (int lx = 0; lx < box_x; lx++) {
            full_row[lx] = 0xFF000000u;
        }
        for (int rx = box_x + box_w; rx < dst_w; rx++) {
            full_row[rx] = 0xFF000000u;
        }
        uint32_t *drow = full_row + box_x;
        const size_t row_off = (size_t)sy * (size_t)dec_w;
        for (int dx = 0; dx < box_w; dx++) {
            size_t idx = row_off + (size_t)sx_tab[dx];
            int yv = (int)py[idx];
            int cb = (int)pcb[idx] - 128;
            int cr = (int)pcr[idx] - 128;
            int r = yv + ((359 * cr + 128) >> 8);
            int g = yv - ((88 * cb + 183 * cr + 128) >> 8);
            int b = yv + ((454 * cb + 128) >> 8);
            drow[dx] = 0xFF000000u |
                       ((uint32_t)pvc02v_clamp_u8(r) << 16) |
                       ((uint32_t)pvc02v_clamp_u8(g) << 8) |
                       (uint32_t)pvc02v_clamp_u8(b);
        }
    }
}

static void pvc02v_codec_decode_kick(PVC02VState *s, int ch)
{
    pvc02v_codec_lower_irqs(s, ch);

    uint32_t raw_src = (uint32_t)s->codec_top[ch][0x00E / 2] |
                       ((uint32_t)s->codec_top[ch][0x010 / 2] << 16);
    uint32_t hi = raw_src & 0xF0000000u;
    uint32_t src_addr = (hi == 0x50000000u)
                            ? (0xA0000000u | (raw_src & 0x0FFFFFFFu))
                            : ((hi == 0x60000000u)
                                   ? (0xB0000000u | (raw_src & 0x0FFFFFFFu))
                                   : (raw_src & 0x3FFFFFFFu));
    uint32_t end28  = ((uint32_t)s->codec_top[ch][0x01A / 2] |
                       (((uint32_t)s->codec_top[ch][0x01C / 2] & 0x0FFFu) << 16));
    uint32_t src_len = (end28 - (raw_src & 0x0FFFFFFFu)) & 0x0FFFFFFFu;
    uint32_t dst_y_raw = (uint32_t)s->codec_top[ch][0x006 / 2] |
                         ((uint32_t)s->codec_top[ch][0x008 / 2] << 16);
    uint32_t dst_c_raw = (uint32_t)s->codec_top[ch][0x00A / 2] |
                         ((uint32_t)s->codec_top[ch][0x00C / 2] << 16);
    bool is_bank6 = (hi == 0x60000000u);
    uint32_t pa_low28 = raw_src & 0x0FFFFFFFu;
    bool readable = false;

    if (src_len == 0 || src_len > 24u * 1024u * 1024u) {
        src_len = 256u * 1024u;
    }
    if (is_bank6 && s->bank6_ptr) {
        uint32_t avail = 0x10000000u - pa_low28;
        if (src_len > avail) {
            src_len = avail;
        }
        readable = true;
    } else if (src_addr >= 0x80000000u && src_addr < 0xC0000000u) {
        uint32_t avail = 0xC0000000u - src_addr;
        if (src_len > avail) {
            src_len = avail;
        }
        readable = true;
    } else if (src_addr < PVC02V_RAM_SIZE) {
        uint32_t avail = (uint32_t)(PVC02V_RAM_SIZE - src_addr);
        if (src_len > avail) {
            src_len = avail;
        }
        readable = true;
    }

    if (s->ram_ptr && readable) {
        uint8_t *src_copy = g_malloc(src_len);
        if (is_bank6 && s->bank6_ptr) {
            memcpy(src_copy, s->bank6_ptr + pa_low28, src_len);
        } else {
            /* Use address_space_read so 0x10000000..0x1FFFFFFF (s->alias1),
             * 0xE0000000..0xEFFFFFFF (aliasC), and 0xF0000000+ (venus) resolve
             * transparently! */
            address_space_read(&address_space_memory, src_addr,
                               MEMTXATTRS_UNSPECIFIED, src_copy, src_len);
        }

        PVC02VJpegImage dec;
        bool ok = pvc02v_jpeg_decode_to_yuv(src_copy, src_len, &dec);
        g_free(src_copy);

        if (ok && dec.width > 0 && dec.height > 0) {
            bool is_inline_pipe = ((dst_y_raw & 0xF0000000u) == 0xB0000000u);
            /* Choose an unused or oldest non-active, non-pending playback slot
             * so background prefetch decodes never clobber the active frame. */
            int slot = -1;
            uint32_t best_seq = UINT32_MAX;
            for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
                if (!s->pb_slot_valid[i]) {
                    slot = i;
                    break;
                }
            }
            if (slot < 0) {
                for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
                    if (s->pb_slot_y_addr[i] != s->pb_active_y_addr &&
                        i != s->pb_pending_slot[0] &&
                        i != s->pb_pending_slot[1] &&
                        s->pb_slot_seq[i] < best_seq) {
                        best_seq = s->pb_slot_seq[i];
                        slot = i;
                    }
                }
            }
            if (slot < 0) {
                slot = 0;
            }
            uint32_t *dst_fb = s->pb_slot_fb[slot] ? s->pb_slot_fb[slot] : s->pb_pipe_fb;
            if (dst_fb) {
                int dst_w = PVC02V_LV_W;
                int dst_h = PVC02V_LV_H;
                size_t npix = (size_t)dst_w * (size_t)dst_h;
                int box_w, box_h;
                if ((int64_t)dec.width * dst_h >= (int64_t)dst_w * dec.height) {
                    box_w = dst_w;
                    box_h = (int)(((int64_t)dst_w * dec.height + dec.width / 2) / dec.width);
                } else {
                    box_h = dst_h;
                    box_w = (int)(((int64_t)dst_h * dec.width + dec.height / 2) / dec.height);
                }
                box_w = MAX(1, MIN(dst_w, box_w));
                box_h = MAX(1, MIN(dst_h, box_h));
                int box_x = (dst_w - box_w) / 2;
                int box_y = (dst_h - box_h) / 2;
                for (int ty = 0; ty < box_y; ty++) {
                    uint32_t *trow = dst_fb + (size_t)ty * dst_w;
                    for (int tx = 0; tx < dst_w; tx++) {
                        trow[tx] = 0xFF000000u;
                    }
                }
                for (int ty = box_y + box_h; ty < dst_h; ty++) {
                    uint32_t *brow = dst_fb + (size_t)ty * dst_w;
                    for (int tx = 0; tx < dst_w; tx++) {
                        brow[tx] = 0xFF000000u;
                    }
                }
                int sx_tab[PVC02V_LV_W];
                for (int dx = 0; dx < box_w; dx++) {
                    int sx = (int)(((int64_t)dx * dec.width) / box_w);
                    sx_tab[dx] = (sx >= dec.width) ? (dec.width - 1) : sx;
                }
                Pvc02vPbScaleCtx sctx = {
                    .dec = &dec,
                    .dst_fb = dst_fb,
                    .sx_tab = sx_tab,
                    .dst_w = dst_w,
                    .dst_h = dst_h,
                    .box_x = box_x,
                    .box_y = box_y,
                    .box_w = box_w,
                    .box_h = box_h,
                    .n_stripes = (box_h >= 64) ? 8 : 1,
                };
                if (sctx.n_stripes > 1) {
                    pvc02v_parallel_for((size_t)sctx.n_stripes,
                                        pvc02v_pb_scale_stripe, &sctx);
                } else {
                    pvc02v_pb_scale_stripe(0, &sctx);
                }
                if (s->pb_slot_fb[slot]) {
                    s->pb_slot_valid[slot] = true;
                    s->pb_slot_y_addr[slot] = 0;
                    s->pb_slot_seq[slot] = ++s->pb_slot_seq_next;
                    if (is_inline_pipe) {
                        s->pb_pending_slot[ch & 1] = slot;
                    }
                }
                if (s->pb_pipe_fb && dst_fb != s->pb_pipe_fb) {
                    memcpy(s->pb_pipe_fb, dst_fb, npix * sizeof(uint32_t));
                }
                s->pb_decoded_valid = true;
                s->osd_dirty = true;
            }
            /* codec_top[ch][+0x06..+0x0C] holds Venus codec-bus addresses (e.g.
             * 0x88400000 / 0x80000000 during Playback zoom, where 0x80000000 &
             * 0x3FFFFFFF == 0 aliases DDR vector 0). Never write speculative NV12
             * into CPU DDR from these registers; host pb_slot_fb[] renders the
             * Playback display plane. */
            if (s->jdec_trace || s->codec_trace) {
                fprintf(stderr,
                        "[codec%d-dec] decoded %dx%d raw=0x%08x src=0x%08x (%uB) dstY=0x%08x dstC=0x%08x slot=%d\n",
                        ch, dec.width, dec.height, raw_src, src_addr, src_len,
                        dst_y_raw, dst_c_raw, slot);
            }
            g_free(dec.y);
            g_free(dec.cb);
            g_free(dec.cr);
        } else if (s->jdec_trace || s->codec_trace) {
            fprintf(stderr, "[codec%d-dec] decode failed raw=0x%08x src=0x%08x (%uB)\n",
                    ch, raw_src, src_addr, src_len);
        }
    }

    s->codec_stream[ch][0x008 / 2] = 0;
    s->codec_stream[ch][0x020 / 2] = (uint16_t)(src_len & 0xFFFFu);
    s->codec_stream[ch][0x022 / 2] = (uint16_t)((src_len >> 16) & 0xFFFFu);
    s->codec_stream[ch][0x030 / 2] = 0;
    s->codec_busy[ch] = true;
    timer_mod_ns(s->codec_timer[ch],
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 2LL * SCALE_MS);
}

/* =========================================================================
 * Part 3: AVIO Playback Video Plane Renderer (864x480 XRGB8888 0xFFRRGGBB)
 * ========================================================================= */

static inline uint32_t pvc02v_pb_ram_rd32(const uint8_t *ram, uint32_t addr)
{
    uint32_t v = 0;
    memcpy(&v, ram + addr, 4);
    return v;
}

static uint32_t pvc02v_pb_current_y_addr(PVC02VState *s)
{
    static const uint32_t y_addrs[3] = {
        0x05F8DCB8u, 0x05F8DC18u, 0x05F8DC68u
    };
    if (!s->ram_ptr) {
        return 0;
    }
    for (int i = 0; i < 3; i++) {
        uint32_t ya = pvc02v_pb_ram_rd32(s->ram_ptr, y_addrs[i]) & 0x3FFFFFFFu;
        if (ya != 0) {
            return ya;
        }
    }
    return 0;
}

static void pvc02v_playback_check_dirty(PVC02VState *s)
{
    if (!s || !s->ram_ptr) {
        return;
    }
    uint32_t mode = pvc02v_pb_ram_rd32(s->ram_ptr, 0x05EC7098u);
    if (mode != 2u) {
        return;
    }
    uint8_t pic_mute = s->ram_ptr[0x05EC41BCu];
    uint32_t cur_y = pvc02v_pb_current_y_addr(s);
    if (pic_mute != s->pb_active_mute ||
        (pic_mute != 1u && cur_y != 0 && cur_y != s->pb_active_y_addr)) {
        s->osd_dirty = true;
    }
}

static bool pvc02v_playback_render_plane(PVC02VState *s, uint32_t *dst_xrgb,
                                         int dst_w, int dst_h)
{
    if (!s || !s->ram_ptr || !dst_xrgb || dst_w <= 0 || dst_h <= 0) {
        return false;
    }

    /* Check camera operating mode: 2 == Playback */
    uint32_t mode = pvc02v_pb_ram_rd32(s->ram_ptr, 0x05EC7098u);
    if (mode != 2u) {
        s->pb_decoded_valid = false;
        s->pb_active_y_addr = 0;
        s->pb_active_mute = 0;
        s->pb_pending_slot[0] = -1;
        s->pb_pending_slot[1] = -1;
        for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
            s->pb_slot_valid[i] = false;
            s->pb_slot_y_addr[i] = 0;
            s->pb_slot_seq[i] = 0;
        }
        return false;
    }

    /* Check AVIO PIC0 mute flag */
    uint8_t pic_mute = s->ram_ptr[0x05EC41BCu];
    s->pb_active_mute = pic_mute;

    /* Probe AVIO PicSource structs (0x50 bytes each):
     *   0x05F8DCB0 (Output 1 PIC0 - active playback display plane)
     *   0x05F8DC10 (Output 0 PIC0)
     *   0x05F8DC60 (Output 0 PIC1)
     */
    static const uint32_t pic_bases[3] = {
        0x05F8DCB0u, 0x05F8DC10u, 0x05F8DC60u
    };
    uint32_t y_addr = 0, c_addr = 0;
    uint32_t y_stride = 0, c_stride = 0;
    uint32_t crop_x = 0, crop_y = 0;
    uint32_t width = 0, height = 0;
    uint32_t chroma_mode = 0;

    for (int i = 0; i < 3; i++) {
        uint32_t base = pic_bases[i];
        uint32_t ya = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x08u) & 0x3FFFFFFFu;
        if (ya != 0) {
            y_addr      = ya;
            c_addr      = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x0Cu) & 0x3FFFFFFFu;
            y_stride    = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x10u);
            c_stride    = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x14u);
            crop_x      = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x18u);
            crop_y      = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x1Cu);
            width       = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x20u);
            height      = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x24u);
            chroma_mode = pvc02v_pb_ram_rd32(s->ram_ptr, base + 0x28u);
            break;
        }
    }

    size_t npix = (size_t)dst_w * (size_t)dst_h;
    /* Do not bind decoded slots while AVIO PIC0 is muted (transitioning from
     * Live View or empty-SD blanking), so stale Out1 addresses never steal slots. */
    if (pic_mute == 1u) {
        s->pb_active_y_addr = 0;
        for (size_t i = 0; i < npix; i++) {
            dst_xrgb[i] = 0xFF000000u;
        }
        return true;
    }

    uint32_t cur_y = y_addr;
    if (dst_w == PVC02V_LV_W && dst_h == PVC02V_LV_H) {
        int matched = -1;
        if (cur_y != 0) {
            for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
                if (s->pb_slot_valid[i] && s->pb_slot_y_addr[i] == cur_y) {
                    matched = i;
                    break;
                }
            }
            if (matched < 0) {
                /* Fallback for non-inline-pipe decodes (e.g. Playback zoom
                 * where dst_y_raw != 0xB0000000 leaves pb_slot_y_addr == 0):
                 * pick the newest unbound non-pending slot without stealing
                 * any slot already bound to another DDR buffer. */
                uint32_t newest_seq = 0;
                for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
                    if (s->pb_slot_valid[i] && s->pb_slot_y_addr[i] == 0 &&
                        i != s->pb_pending_slot[0] &&
                        i != s->pb_pending_slot[1] &&
                        s->pb_slot_seq[i] >= newest_seq) {
                        newest_seq = s->pb_slot_seq[i];
                        matched = i;
                    }
                }
                if (matched >= 0) {
                    pvc02v_pb_bind_slot_y(s, matched, cur_y);
                }
            }
        }
        if (matched >= 0 && s->pb_slot_fb[matched]) {
            s->pb_active_y_addr = cur_y;
            memcpy(dst_xrgb, s->pb_slot_fb[matched], npix * sizeof(uint32_t));
            return true;
        }
        if (s->pb_active_y_addr != 0) {
            for (int i = 0; i < PVC02V_PB_SLOTS; i++) {
                if (s->pb_slot_valid[i] &&
                    s->pb_slot_y_addr[i] == s->pb_active_y_addr &&
                    s->pb_slot_fb[i]) {
                    memcpy(dst_xrgb, s->pb_slot_fb[i], npix * sizeof(uint32_t));
                    return true;
                }
            }
        }
        if (cur_y == 0 && s->pb_decoded_valid && s->pb_pipe_fb) {
            memcpy(dst_xrgb, s->pb_pipe_fb, npix * sizeof(uint32_t));
            return true;
        }
    }

    for (size_t i = 0; i < npix; i++) {
        dst_xrgb[i] = 0xFF000000u;
    }

    if (y_addr == 0 || c_addr == 0 || y_addr == c_addr ||
        width == 0 || height == 0 || (pic_mute & 1u) != 0) {
        return true;
    }

    if (y_stride == 0) {
        y_stride = width;
    }
    if (c_stride == 0) {
        c_stride = y_stride;
    }

    uint64_t y_end = (uint64_t)y_addr + (uint64_t)(crop_y + height) * y_stride;
    uint32_t c_rows = (chroma_mode == 0) ? ((crop_y + height + 1u) >> 1) : (crop_y + height);
    uint64_t c_end = (uint64_t)c_addr + (uint64_t)c_rows * c_stride;
    if (y_end > PVC02V_RAM_SIZE || c_end > PVC02V_RAM_SIZE ||
        crop_x + width > y_stride) {
        return true;
    }

    /* Aspect-ratio preserving letterbox rectangle inside dst_w x dst_h */
    int box_w, box_h;
    if ((int64_t)width * dst_h >= (int64_t)dst_w * height) {
        box_w = dst_w;
        box_h = (int)(((int64_t)dst_w * height + width / 2) / width);
    } else {
        box_h = dst_h;
        box_w = (int)(((int64_t)dst_h * width + height / 2) / height);
    }
    if (box_w < 1) {
        box_w = 1;
    }
    if (box_w > dst_w) {
        box_w = dst_w;
    }
    if (box_h < 1) {
        box_h = 1;
    }
    if (box_h > dst_h) {
        box_h = dst_h;
    }
    int box_x = (dst_w - box_w) / 2;
    int box_y = (dst_h - box_h) / 2;

    const uint8_t *y_plane = s->ram_ptr + y_addr;
    const uint8_t *c_plane = s->ram_ptr + c_addr;

    /* If firmware used the 0xB0000000 internal-pipe decode path, PIC0 Y plane
     * in DDR remains zeroed while s->pb_pipe_fb holds the decoded photo. */
    if (s->pb_decoded_valid && s->pb_pipe_fb &&
        dst_w == PVC02V_LV_W && dst_h == PVC02V_LV_H) {
        bool y_all_zero = true;
        uint32_t step_y = (height > 16u) ? (height / 16u) : 1u;
        uint32_t step_x = (width > 16u) ? (width / 16u) : 1u;
        for (uint32_t sy = crop_y; sy < crop_y + height && y_all_zero; sy += step_y) {
            const uint8_t *yr = y_plane + (size_t)sy * y_stride;
            for (uint32_t sx = crop_x; sx < crop_x + width; sx += step_x) {
                if (yr[sx] != 0) {
                    y_all_zero = false;
                    break;
                }
            }
        }
        if (y_all_zero) {
            memcpy(dst_xrgb, s->pb_pipe_fb, npix * sizeof(uint32_t));
            return true;
        }
    }

    for (int dy = 0; dy < box_h; dy++) {
        uint32_t sy = crop_y + (uint32_t)(((uint64_t)dy * height) / (uint32_t)box_h);
        if (sy >= crop_y + height) {
            sy = crop_y + height - 1u;
        }
        uint32_t cy = (chroma_mode == 0) ? (sy >> 1) : sy;
        const uint8_t *y_row = y_plane + (size_t)sy * y_stride;
        const uint8_t *c_row = c_plane + (size_t)cy * c_stride;
        uint32_t *dst_row = dst_xrgb + (size_t)(box_y + dy) * (size_t)dst_w + box_x;

        for (int dx = 0; dx < box_w; dx++) {
            uint32_t sx = crop_x + (uint32_t)(((uint64_t)dx * width) / (uint32_t)box_w);
            if (sx >= crop_x + width) {
                sx = crop_x + width - 1u;
            }
            uint32_t cx = sx & ~1u;
            if (cx + 1u >= c_stride) {
                cx = (c_stride >= 2u) ? (c_stride - 2u) : 0u;
            }

            int yv = (int)y_row[sx];
            int cb = (int)c_row[cx] - 128;
            int cr = (int)c_row[cx + 1u] - 128;

            /* BT.601 full-range YCbCr -> RGB888 */
            int r = yv + ((359 * cr + 128) >> 8);
            int g = yv - ((88 * cb + 183 * cr + 128) >> 8);
            int b = yv + ((454 * cb + 128) >> 8);

            dst_row[dx] = 0xFF000000u |
                          ((uint32_t)pvc02v_clamp_u8(r) << 16) |
                          ((uint32_t)pvc02v_clamp_u8(g) << 8) |
                          (uint32_t)pvc02v_clamp_u8(b);
        }
    }

    return true;
}
