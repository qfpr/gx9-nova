/*
 * Panasonic LUMIX DC-GX9 (pvc02v) Still Capture & Hardware JPEG CODEC
 *
 * Implements:
 *   - CODEC-ch0 MMIO (0x7C060000, size 0x10000, GIC INTID 234 / SPI 202)
 *   - CODEC-ch1 MMIO (0x7C070000, size 0x10000, GIC INTID 240 / SPI 208)
 *       +0x0000..+0x0FFF: Top Control / Status / DDR Stream Addresses
 *       +0x4000..+0x4FFF: Stream Status
 *       +0x8000..+0x8FFF: JPEG Core (Kick, Subsampling, Dimensions, Byte Count)
 *   - Self-contained pure-C ISO/IEC 10918-1 Baseline DCT (SOF0) JPEG encoder
 *     supporting both YUV 4:2:2 (0x21) and YUV 4:2:0 (0x22), encoding directly
 *     from s->lv_fb (864x480 XRGB8888 with active EV applied), plus optional
 *     160x120 Stream 1 thumbnail.
 *   - 2-stage shutter helper (pvc02v_shutter_full_press) and lens-disabled
 *     "Shoot w/o Lens" tick ack (pvc02v_capture_tick_acks).
 *
 * Included by vcam/pvc02v.c after PVC02VState, PVC02V_RAM_SIZE, PVC02V_LV_W,
 * PVC02V_LV_H, and pvc02v_key_reschedule_timer() are defined.
 */

#define PVC02V_CODEC0_BASE   0x7C060000ULL
#define PVC02V_CODEC1_BASE   0x7C070000ULL
#define PVC02V_CODEC_SIZE    0x10000ULL
#define PVC02V_BUFPOOL_BASE  0x7C150320ULL
#define PVC02V_BUFPOOL_SIZE  0x20ULL
#define PVC02V_IRQ_CODEC0    (234 - 32)
#define PVC02V_IRQ_CODEC1    (240 - 32)

#define PVC02V_KEY_BIT_S1    0x00000200u /* KEY_SHUTTER_HALF */
#define PVC02V_KEY_BIT_S2    0x00000800u /* KEY_SHUTTER_FULL */

/* =========================================================================
 * Pure-C ISO/IEC 10918-1 Baseline DCT (SOF0) JPEG Encoder
 * ========================================================================= */

static const uint8_t pvc02v_jpeg_zz[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

/* Annex K.1 Luminance quantization table (natural order) */
static const uint8_t pvc02v_jpeg_std_luma_qt[64] = {
    16, 11, 10, 16,  24,  40,  51,  61,
    12, 12, 14, 19,  26,  58,  60,  55,
    14, 13, 16, 24,  40,  57,  69,  56,
    14, 17, 22, 29,  51,  87,  80,  62,
    18, 22, 37, 56,  68, 109, 103,  77,
    24, 35, 55, 64,  81, 104, 113,  92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103,  99
};

/* Annex K.2 Chrominance quantization table (natural order) */
static const uint8_t pvc02v_jpeg_std_chroma_qt[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99
};

/* Annex K.3.1 DC Luminance Huffman table */
static const uint8_t pvc02v_jpeg_dc_luma_bits[16] = {
    0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0
};
static const uint8_t pvc02v_jpeg_dc_luma_vals[12] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
};

/* Annex K.3.2 DC Chrominance Huffman table */
static const uint8_t pvc02v_jpeg_dc_chroma_bits[16] = {
    0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0
};
static const uint8_t pvc02v_jpeg_dc_chroma_vals[12] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
};

/* Annex K.3.3.1 AC Luminance Huffman table */
static const uint8_t pvc02v_jpeg_ac_luma_bits[16] = {
    0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d
};
static const uint8_t pvc02v_jpeg_ac_luma_vals[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12,
    0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xa1, 0x08,
    0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16,
    0x17, 0x18, 0x19, 0x1a, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39,
    0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59,
    0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79,
    0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98,
    0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3, 0xc4, 0xc5,
    0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4,
    0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2,
    0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea,
    0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa
};

/* Annex K.3.3.2 AC Chrominance Huffman table */
static const uint8_t pvc02v_jpeg_ac_chroma_bits[16] = {
    0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77
};
static const uint8_t pvc02v_jpeg_ac_chroma_vals[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21,
    0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91,
    0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0,
    0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34,
    0xe1, 0x25, 0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26,
    0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38,
    0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58,
    0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6a, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78,
    0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96,
    0x97, 0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5,
    0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4,
    0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2,
    0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda,
    0xe2, 0xe3, 0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9,
    0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8,
    0xf9, 0xfa
};

typedef struct PVC02VJpegTables {
    bool initialized;
    float cos_tbl[8][8];          /* 0.5 * C(u) * cos((2x+1)*u*pi/16) */
    uint8_t luma_qt_zz[64];       /* Q~85 quantization table in zigzag order */
    uint8_t chroma_qt_zz[64];
    float luma_inv_qt[64];        /* 1.0f / qt in natural order */
    float chroma_inv_qt[64];
    uint16_t dc_luma_code[256];
    uint8_t dc_luma_size[256];
    uint16_t ac_luma_code[256];
    uint8_t ac_luma_size[256];
    uint16_t dc_chroma_code[256];
    uint8_t dc_chroma_size[256];
    uint16_t ac_chroma_code[256];
    uint8_t ac_chroma_size[256];
} PVC02VJpegTables;

static PVC02VJpegTables g_pvc02v_jpeg_tbl;

static void pvc02v_jpeg_build_huff(const uint8_t bits[16],
                                   const uint8_t *vals,
                                   uint16_t code_lut[256],
                                   uint8_t size_lut[256])
{
    uint32_t code = 0;
    int p = 0;

    memset(code_lut, 0, 256 * sizeof(uint16_t));
    memset(size_lut, 0, 256 * sizeof(uint8_t));
    for (int len = 1; len <= 16; len++) {
        for (int i = 0; i < bits[len - 1]; i++) {
            uint8_t sym = vals[p++];
            code_lut[sym] = (uint16_t)code;
            size_lut[sym] = (uint8_t)len;
            code++;
        }
        code <<= 1;
    }
}

static void pvc02v_jpeg_init_tables(void)
{
    const float pi = 3.14159265358979323846f;
    const float inv_sqrt2 = 0.70710678118654752440f;
    const int scale = 30; /* IJG quality 85: 200 - 2 * 85 */
    uint8_t luma_qt_nat[64];
    uint8_t chroma_qt_nat[64];

    if (g_pvc02v_jpeg_tbl.initialized) {
        return;
    }

    for (int u = 0; u < 8; u++) {
        float cu = (u == 0) ? inv_sqrt2 : 1.0f;
        for (int x = 0; x < 8; x++) {
            g_pvc02v_jpeg_tbl.cos_tbl[u][x] =
                0.5f * cu * cosf((float)(2 * x + 1) * (float)u * pi / 16.0f);
        }
    }

    for (int i = 0; i < 64; i++) {
        int lv = (pvc02v_jpeg_std_luma_qt[i] * scale + 50) / 100;
        int cv = (pvc02v_jpeg_std_chroma_qt[i] * scale + 50) / 100;
        if (lv < 1) {
            lv = 1;
        } else if (lv > 255) {
            lv = 255;
        }
        if (cv < 1) {
            cv = 1;
        } else if (cv > 255) {
            cv = 255;
        }
        luma_qt_nat[i] = (uint8_t)lv;
        chroma_qt_nat[i] = (uint8_t)cv;
        g_pvc02v_jpeg_tbl.luma_inv_qt[i] = 1.0f / (float)lv;
        g_pvc02v_jpeg_tbl.chroma_inv_qt[i] = 1.0f / (float)cv;
    }

    for (int k = 0; k < 64; k++) {
        uint8_t nat = pvc02v_jpeg_zz[k];
        g_pvc02v_jpeg_tbl.luma_qt_zz[k] = luma_qt_nat[nat];
        g_pvc02v_jpeg_tbl.chroma_qt_zz[k] = chroma_qt_nat[nat];
    }

    pvc02v_jpeg_build_huff(pvc02v_jpeg_dc_luma_bits, pvc02v_jpeg_dc_luma_vals,
                           g_pvc02v_jpeg_tbl.dc_luma_code,
                           g_pvc02v_jpeg_tbl.dc_luma_size);
    pvc02v_jpeg_build_huff(pvc02v_jpeg_ac_luma_bits, pvc02v_jpeg_ac_luma_vals,
                           g_pvc02v_jpeg_tbl.ac_luma_code,
                           g_pvc02v_jpeg_tbl.ac_luma_size);
    pvc02v_jpeg_build_huff(pvc02v_jpeg_dc_chroma_bits, pvc02v_jpeg_dc_chroma_vals,
                           g_pvc02v_jpeg_tbl.dc_chroma_code,
                           g_pvc02v_jpeg_tbl.dc_chroma_size);
    pvc02v_jpeg_build_huff(pvc02v_jpeg_ac_chroma_bits, pvc02v_jpeg_ac_chroma_vals,
                           g_pvc02v_jpeg_tbl.ac_chroma_code,
                           g_pvc02v_jpeg_tbl.ac_chroma_size);

    g_pvc02v_jpeg_tbl.initialized = true;
}

typedef struct PVC02VJpegBitWriter {
    uint8_t *buf;
    size_t cap;
    size_t pos;
    uint64_t bitbuf;
    int bitcnt;
    bool overflow;
} PVC02VJpegBitWriter;

static inline void pvc02v_jbw_put_byte(PVC02VJpegBitWriter *bw, uint8_t b)
{
    if (bw->pos < bw->cap) {
        bw->buf[bw->pos++] = b;
    } else {
        bw->overflow = true;
    }
}

static inline void pvc02v_jbw_put_be16(PVC02VJpegBitWriter *bw, uint16_t v)
{
    pvc02v_jbw_put_byte(bw, (uint8_t)(v >> 8));
    pvc02v_jbw_put_byte(bw, (uint8_t)(v & 0xFFu));
}

static inline void pvc02v_jbw_put_bits(PVC02VJpegBitWriter *bw,
                                       uint64_t code, int nbits)
{
    if (nbits <= 0) {
        return;
    }
    bw->bitbuf = (bw->bitbuf << nbits) | (code & ((1ULL << nbits) - 1ULL));
    bw->bitcnt += nbits;
    while (bw->bitcnt >= 8) {
        bw->bitcnt -= 8;
        uint8_t byte = (uint8_t)((bw->bitbuf >> bw->bitcnt) & 0xFFu);
        pvc02v_jbw_put_byte(bw, byte);
        if (byte == 0xFFu) {
            pvc02v_jbw_put_byte(bw, 0x00u);
        }
    }
}

static inline void pvc02v_jbw_flush_bits(PVC02VJpegBitWriter *bw)
{
    if (bw->bitcnt > 0) {
        int pad = 8 - bw->bitcnt;
        pvc02v_jbw_put_bits(bw, (1u << pad) - 1u, pad);
    }
}

static void pvc02v_jpeg_write_dqt(PVC02VJpegBitWriter *bw,
                                  uint8_t table_id, const uint8_t qt_zz[64])
{
    pvc02v_jbw_put_be16(bw, 0xFFDB);
    pvc02v_jbw_put_be16(bw, 67); /* 2 + 1 + 64 */
    pvc02v_jbw_put_byte(bw, table_id & 0x0Fu); /* Pq=0 (8-bit), Tq=table_id */
    for (int i = 0; i < 64; i++) {
        pvc02v_jbw_put_byte(bw, qt_zz[i]);
    }
}

static void pvc02v_jpeg_write_dht(PVC02VJpegBitWriter *bw,
                                  uint8_t tc_th, const uint8_t bits[16],
                                  const uint8_t *vals, int nvals)
{
    pvc02v_jbw_put_be16(bw, 0xFFC4);
    pvc02v_jbw_put_be16(bw, (uint16_t)(2 + 1 + 16 + nvals));
    pvc02v_jbw_put_byte(bw, tc_th);
    for (int i = 0; i < 16; i++) {
        pvc02v_jbw_put_byte(bw, bits[i]);
    }
    for (int i = 0; i < nvals; i++) {
        pvc02v_jbw_put_byte(bw, vals[i]);
    }
}

static inline int pvc02v_jpeg_vli_cat(int val)
{
    unsigned int a = (unsigned int)(val < 0 ? -val : val);
    return a ? (32 - __builtin_clz(a)) : 0;
}

static inline uint32_t pvc02v_jpeg_vli_bits(int val, int cat)
{
    return (val < 0) ? (uint32_t)(val + ((1 << cat) - 1)) : (uint32_t)val;
}

/*
 * Fast 5-multiply Arai-Agui-Nakajima (AAN) separable butterfly 8x8 FDCT +
 * quantization into zigzag order. Scale factors (8 * aanscale[v] * aanscale[u])
 * are pre-folded into aan_inv_qt[64].
 */
static inline uint8_t pvc02v_jpeg_fdct_quant_block(const float block[64],
                                                   const float aan_inv_qt[64],
                                                   int16_t qzz[64])
{
    float tmp[64];
    float dct[64];

    /* Pass 1: 1D AAN FDCT across rows */
    for (int y = 0; y < 8; y++) {
        const float *row = block + y * 8;
        float *trow = tmp + y * 8;

        float tmp0 = row[0] + row[7];
        float tmp7 = row[0] - row[7];
        float tmp1 = row[1] + row[6];
        float tmp6 = row[1] - row[6];
        float tmp2 = row[2] + row[5];
        float tmp5 = row[2] - row[5];
        float tmp3 = row[3] + row[4];
        float tmp4 = row[3] - row[4];

        float tmp10 = tmp0 + tmp3;
        float tmp13 = tmp0 - tmp3;
        float tmp11 = tmp1 + tmp2;
        float tmp12 = tmp1 - tmp2;

        trow[0] = tmp10 + tmp11;
        trow[4] = tmp10 - tmp11;

        float z1 = (tmp12 + tmp13) * 0.707106781f;
        trow[2] = tmp13 + z1;
        trow[6] = tmp13 - z1;

        tmp10 = tmp4 + tmp5;
        tmp11 = tmp5 + tmp6;
        tmp12 = tmp6 + tmp7;

        float z5 = (tmp10 - tmp12) * 0.382683433f;
        float z2 = 0.541196100f * tmp10 + z5;
        float z4 = 1.306562965f * tmp12 + z5;
        float z3 = tmp11 * 0.707106781f;

        float z11 = tmp7 + z3;
        float z13 = tmp7 - z3;

        trow[5] = z13 + z2;
        trow[3] = z13 - z2;
        trow[1] = z11 + z4;
        trow[7] = z11 - z4;
    }

    /* Pass 2: 1D AAN FDCT down columns */
    for (int u = 0; u < 8; u++) {
        float tmp0 = tmp[0 * 8 + u] + tmp[7 * 8 + u];
        float tmp7 = tmp[0 * 8 + u] - tmp[7 * 8 + u];
        float tmp1 = tmp[1 * 8 + u] + tmp[6 * 8 + u];
        float tmp6 = tmp[1 * 8 + u] - tmp[6 * 8 + u];
        float tmp2 = tmp[2 * 8 + u] + tmp[5 * 8 + u];
        float tmp5 = tmp[2 * 8 + u] - tmp[5 * 8 + u];
        float tmp3 = tmp[3 * 8 + u] + tmp[4 * 8 + u];
        float tmp4 = tmp[3 * 8 + u] - tmp[4 * 8 + u];

        float tmp10 = tmp0 + tmp3;
        float tmp13 = tmp0 - tmp3;
        float tmp11 = tmp1 + tmp2;
        float tmp12 = tmp1 - tmp2;

        dct[0 * 8 + u] = tmp10 + tmp11;
        dct[4 * 8 + u] = tmp10 - tmp11;

        float z1 = (tmp12 + tmp13) * 0.707106781f;
        dct[2 * 8 + u] = tmp13 + z1;
        dct[6 * 8 + u] = tmp13 - z1;

        tmp10 = tmp4 + tmp5;
        tmp11 = tmp5 + tmp6;
        tmp12 = tmp6 + tmp7;

        float z5 = (tmp10 - tmp12) * 0.382683433f;
        float z2 = 0.541196100f * tmp10 + z5;
        float z4 = 1.306562965f * tmp12 + z5;
        float z3 = tmp11 * 0.707106781f;

        float z11 = tmp7 + z3;
        float z13 = tmp7 - z3;

        dct[5 * 8 + u] = z13 + z2;
        dct[3 * 8 + u] = z13 - z2;
        dct[1 * 8 + u] = z11 + z4;
        dct[7 * 8 + u] = z11 - z4;
    }

    uint8_t last_nz = 0;
    for (int k = 0; k < 64; k++) {
        uint8_t nat = pvc02v_jpeg_zz[k];
        float scaled = dct[nat] * aan_inv_qt[nat];
        int q = (int)(scaled >= 0.0f ? (scaled + 0.5f) : (scaled - 0.5f));
        if (q > 1023) {
            q = 1023;
        } else if (q < -1023) {
            q = -1023;
        }
        qzz[k] = (int16_t)q;
        if (k > 0 && q != 0) {
            last_nz = (uint8_t)k;
        }
    }
    return last_nz;
}

static inline void pvc02v_jpeg_emit_qblock(PVC02VJpegBitWriter *bw,
                                           const int16_t qzz[64],
                                           uint8_t last_nz,
                                           const uint16_t dc_code[256],
                                           const uint8_t dc_size[256],
                                           const uint16_t ac_code[256],
                                           const uint8_t ac_size[256],
                                           int *prev_dc)
{
    int dc = qzz[0];
    int diff = dc - *prev_dc;
    *prev_dc = dc;
    if (diff > 2047) {
        diff = 2047;
    } else if (diff < -2047) {
        diff = -2047;
    }
    int dcat = pvc02v_jpeg_vli_cat(diff);
    if (dcat > 0) {
        uint64_t bits = ((uint64_t)dc_code[dcat] << dcat) |
                        (uint64_t)pvc02v_jpeg_vli_bits(diff, dcat);
        pvc02v_jbw_put_bits(bw, bits, (int)dc_size[dcat] + dcat);
    } else {
        pvc02v_jbw_put_bits(bw, dc_code[0], dc_size[0]);
    }

    int zero_run = 0;
    for (int k = 1; k <= (int)last_nz; k++) {
        int val = qzz[k];
        if (val == 0) {
            zero_run++;
            if (zero_run == 16) {
                pvc02v_jbw_put_bits(bw, ac_code[0xF0], ac_size[0xF0]);
                zero_run = 0;
            }
        } else {
            int acat = pvc02v_jpeg_vli_cat(val);
            uint8_t sym = (uint8_t)((zero_run << 4) | acat);
            uint64_t bits = ((uint64_t)ac_code[sym] << acat) |
                            (uint64_t)pvc02v_jpeg_vli_bits(val, acat);
            pvc02v_jbw_put_bits(bw, bits, (int)ac_size[sym] + acat);
            zero_run = 0;
        }
    }

    if (last_nz < 63) {
        pvc02v_jbw_put_bits(bw, ac_code[0x00], ac_size[0x00]);
    }
}

static inline uint32_t pvc02v_jpeg_sample_rgb_fast(const uint32_t *xrgb,
                                                   int stride_px,
                                                   int src_w, int src_h,
                                                   int dst_w, int dst_h,
                                                   const int *sx_tab,
                                                   const int *sy_tab,
                                                   int x, int y)
{
    if (!xrgb || src_w <= 0 || src_h <= 0) {
        if (x >= dst_w) {
            x = dst_w - 1;
        }
        if (y >= dst_h) {
            y = dst_h - 1;
        }
        uint32_t r = (uint32_t)((x * 255) / (dst_w > 1 ? dst_w - 1 : 1));
        uint32_t g = (uint32_t)((y * 255) / (dst_h > 1 ? dst_h - 1 : 1));
        uint32_t b = (uint32_t)(((x + y) * 200) /
                                (dst_w + dst_h > 1 ? dst_w + dst_h : 1));
        return (r << 16) | (g << 8) | b;
    }
    return xrgb[(size_t)sy_tab[y] * (size_t)stride_px + (size_t)sx_tab[x]];
}

static inline void pvc02v_jpeg_rgb_to_ycbcr(uint32_t px,
                                            float *y_out,
                                            float *cb_out,
                                            float *cr_out)
{
    float r = (float)((px >> 16) & 0xFFu);
    float g = (float)((px >> 8) & 0xFFu);
    float b = (float)(px & 0xFFu);
    float y  =  0.299000f * r + 0.587000f * g + 0.114000f * b - 128.0f;
    float cb = -0.168736f * r - 0.331264f * g + 0.500000f * b;
    float cr =  0.500000f * r - 0.418688f * g - 0.081312f * b;

    if (y < -128.0f) {
        y = -128.0f;
    } else if (y > 127.0f) {
        y = 127.0f;
    }
    if (cb < -128.0f) {
        cb = -128.0f;
    } else if (cb > 127.0f) {
        cb = 127.0f;
    }
    if (cr < -128.0f) {
        cr = -128.0f;
    } else if (cr > 127.0f) {
        cr = 127.0f;
    }
    *y_out = y;
    *cb_out = cb;
    *cr_out = cr;
}

typedef struct Pvc02vJpegEncBatchCtx {
    const uint32_t *xrgb;
    int stride_px;
    int src_w;
    int src_h;
    int dst_w;
    int dst_h;
    bool yuv422;
    int mcu_row0;
    int mcu_cols;
    const int *sx_tab;
    const int *sy_tab;
    const float *luma_aan_inv_qt;
    const float *chroma_aan_inv_qt;
    int16_t (*qblocks)[64];
    uint8_t *last_nz_arr;
} Pvc02vJpegEncBatchCtx;

static void pvc02v_jpeg_enc_row_worker(size_t rel_row, void *opaque)
{
    const Pvc02vJpegEncBatchCtx *ctx = (const Pvc02vJpegEncBatchCtx *)opaque;
    const int mcu_cols = ctx->mcu_cols;
    const int mcu_row = ctx->mcu_row0 + (int)rel_row;

    if (ctx->yuv422) {
        const int my = mcu_row * 8;
        size_t blk_base = rel_row * (size_t)mcu_cols * 4u;
        for (int mc = 0; mc < mcu_cols; mc++) {
            const int mx = mc * 16;
            float y0[64], y1[64], cb[64], cr[64];
            for (int r = 0; r < 8; r++) {
                const int py = my + r;
                for (int c = 0; c < 8; c++) {
                    const int px0 = mx + c * 2;
                    float ya, cba, cra, yb, cbb, crb;
                    uint32_t rgb0 = pvc02v_jpeg_sample_rgb_fast(
                        ctx->xrgb, ctx->stride_px, ctx->src_w, ctx->src_h,
                        ctx->dst_w, ctx->dst_h, ctx->sx_tab, ctx->sy_tab,
                        px0, py);
                    uint32_t rgb1 = pvc02v_jpeg_sample_rgb_fast(
                        ctx->xrgb, ctx->stride_px, ctx->src_w, ctx->src_h,
                        ctx->dst_w, ctx->dst_h, ctx->sx_tab, ctx->sy_tab,
                        px0 + 1, py);
                    pvc02v_jpeg_rgb_to_ycbcr(rgb0, &ya, &cba, &cra);
                    pvc02v_jpeg_rgb_to_ycbcr(rgb1, &yb, &cbb, &crb);
                    if (c < 4) {
                        y0[r * 8 + c * 2]     = ya;
                        y0[r * 8 + c * 2 + 1] = yb;
                    } else {
                        y1[r * 8 + (c - 4) * 2]     = ya;
                        y1[r * 8 + (c - 4) * 2 + 1] = yb;
                    }
                    cb[r * 8 + c] = 0.5f * (cba + cbb);
                    cr[r * 8 + c] = 0.5f * (cra + crb);
                }
            }
            size_t bi = blk_base + (size_t)mc * 4u;
            ctx->last_nz_arr[bi + 0] = pvc02v_jpeg_fdct_quant_block(
                y0, ctx->luma_aan_inv_qt, ctx->qblocks[bi + 0]);
            ctx->last_nz_arr[bi + 1] = pvc02v_jpeg_fdct_quant_block(
                y1, ctx->luma_aan_inv_qt, ctx->qblocks[bi + 1]);
            ctx->last_nz_arr[bi + 2] = pvc02v_jpeg_fdct_quant_block(
                cb, ctx->chroma_aan_inv_qt, ctx->qblocks[bi + 2]);
            ctx->last_nz_arr[bi + 3] = pvc02v_jpeg_fdct_quant_block(
                cr, ctx->chroma_aan_inv_qt, ctx->qblocks[bi + 3]);
        }
    } else {
        const int my = mcu_row * 16;
        size_t blk_base = rel_row * (size_t)mcu_cols * 6u;
        for (int mc = 0; mc < mcu_cols; mc++) {
            const int mx = mc * 16;
            float yblk[4][64], cb[64], cr[64];
            for (int r = 0; r < 8; r++) {
                const int py0 = my + r * 2;
                const int py1 = py0 + 1;
                const int by = (r < 4) ? 0 : 2;
                const int ry = (r & 3) * 2;
                for (int c = 0; c < 8; c++) {
                    const int px0 = mx + c * 2;
                    const int px1 = px0 + 1;
                    const int bx = (c < 4) ? 0 : 1;
                    const int rx = (c & 3) * 2;
                    float y00, cb00, cr00, y01, cb01, cr01;
                    float y10, cb10, cr10, y11, cb11, cr11;
                    pvc02v_jpeg_rgb_to_ycbcr(
                        pvc02v_jpeg_sample_rgb_fast(
                            ctx->xrgb, ctx->stride_px, ctx->src_w, ctx->src_h,
                            ctx->dst_w, ctx->dst_h, ctx->sx_tab, ctx->sy_tab,
                            px0, py0),
                        &y00, &cb00, &cr00);
                    pvc02v_jpeg_rgb_to_ycbcr(
                        pvc02v_jpeg_sample_rgb_fast(
                            ctx->xrgb, ctx->stride_px, ctx->src_w, ctx->src_h,
                            ctx->dst_w, ctx->dst_h, ctx->sx_tab, ctx->sy_tab,
                            px1, py0),
                        &y01, &cb01, &cr01);
                    pvc02v_jpeg_rgb_to_ycbcr(
                        pvc02v_jpeg_sample_rgb_fast(
                            ctx->xrgb, ctx->stride_px, ctx->src_w, ctx->src_h,
                            ctx->dst_w, ctx->dst_h, ctx->sx_tab, ctx->sy_tab,
                            px0, py1),
                        &y10, &cb10, &cr10);
                    pvc02v_jpeg_rgb_to_ycbcr(
                        pvc02v_jpeg_sample_rgb_fast(
                            ctx->xrgb, ctx->stride_px, ctx->src_w, ctx->src_h,
                            ctx->dst_w, ctx->dst_h, ctx->sx_tab, ctx->sy_tab,
                            px1, py1),
                        &y11, &cb11, &cr11);
                    float *yb = yblk[by + bx];
                    yb[ry * 8 + rx]           = y00;
                    yb[ry * 8 + rx + 1]       = y01;
                    yb[(ry + 1) * 8 + rx]     = y10;
                    yb[(ry + 1) * 8 + rx + 1] = y11;
                    cb[r * 8 + c] = 0.25f * (cb00 + cb01 + cb10 + cb11);
                    cr[r * 8 + c] = 0.25f * (cr00 + cr01 + cr10 + cr11);
                }
            }
            size_t bi = blk_base + (size_t)mc * 6u;
            for (int b = 0; b < 4; b++) {
                ctx->last_nz_arr[bi + (size_t)b] = pvc02v_jpeg_fdct_quant_block(
                    yblk[b], ctx->luma_aan_inv_qt, ctx->qblocks[bi + (size_t)b]);
            }
            ctx->last_nz_arr[bi + 4] = pvc02v_jpeg_fdct_quant_block(
                cb, ctx->chroma_aan_inv_qt, ctx->qblocks[bi + 4]);
            ctx->last_nz_arr[bi + 5] = pvc02v_jpeg_fdct_quant_block(
                cr, ctx->chroma_aan_inv_qt, ctx->qblocks[bi + 5]);
        }
    }
}

/*
 * Encode an XRGB8888 (0xFFRRGGBB / 0x00RRGGBB) framebuffer into a standard
 * ISO/IEC 10918-1 Baseline DCT (SOF0) JPEG bitstream.
 *
 * Returns encoded byte length, or 0 on error / buffer overflow.
 */
static size_t pvc02v_jpeg_encode_rgb_q(const uint32_t *xrgb,
                                       int stride_px,
                                       int src_w, int src_h,
                                       int dst_w, int dst_h,
                                       bool yuv422,
                                       int quality,
                                       uint8_t *out, size_t out_cap)
{
    PVC02VJpegBitWriter bw;
    int prev_dc_y = 0, prev_dc_cb = 0, prev_dc_cr = 0;

    if (!out || out_cap < 1024) {
        return 0;
    }

    pvc02v_jpeg_init_tables();

    if (quality < 50) {
        quality = 50;
    } else if (quality > 98) {
        quality = 98;
    }
    static const float aanscales[8] = {
        1.0f, 1.387039845f, 1.306562965f, 1.175875602f,
        1.0f, 0.785694958f, 0.541196100f, 0.275899379f
    };
    int scale = (quality < 50) ? (5000 / quality) : (200 - 2 * quality);
    uint8_t luma_qt_nat[64], chroma_qt_nat[64];
    uint8_t luma_qt_zz[64], chroma_qt_zz[64];
    float luma_aan_inv_qt[64], chroma_aan_inv_qt[64];
    for (int i = 0; i < 64; i++) {
        int lv = (pvc02v_jpeg_std_luma_qt[i] * scale + 50) / 100;
        int cv = (pvc02v_jpeg_std_chroma_qt[i] * scale + 50) / 100;
        if (lv < 1) { lv = 1; } else if (lv > 255) { lv = 255; }
        if (cv < 1) { cv = 1; } else if (cv > 255) { cv = 255; }
        luma_qt_nat[i] = (uint8_t)lv;
        chroma_qt_nat[i] = (uint8_t)cv;
        float aan_denom = aanscales[i >> 3] * aanscales[i & 7] * 8.0f;
        luma_aan_inv_qt[i] = 1.0f / ((float)lv * aan_denom);
        chroma_aan_inv_qt[i] = 1.0f / ((float)cv * aan_denom);
    }
    for (int k = 0; k < 64; k++) {
        uint8_t nat = pvc02v_jpeg_zz[k];
        luma_qt_zz[k] = luma_qt_nat[nat];
        chroma_qt_zz[k] = chroma_qt_nat[nat];
    }

    /* Clamp dimensions to sensible [16, 6144] range (MCU loop pads partial
     * edge MCUs by repeating boundary pixels per ISO/IEC 10918-1). */
    dst_w = (dst_w < 16) ? 16 : (dst_w > 6144 ? 6144 : dst_w);
    dst_h = (dst_h < 16) ? 16 : (dst_h > 6144 ? 6144 : dst_h);

    memset(&bw, 0, sizeof(bw));
    bw.buf = out;
    bw.cap = out_cap;

    /* SOI */
    pvc02v_jbw_put_be16(&bw, 0xFFD8);

    /* APP0 (JFIF 1.01) */
    pvc02v_jbw_put_be16(&bw, 0xFFE0);
    pvc02v_jbw_put_be16(&bw, 16);
    pvc02v_jbw_put_byte(&bw, 'J');
    pvc02v_jbw_put_byte(&bw, 'F');
    pvc02v_jbw_put_byte(&bw, 'I');
    pvc02v_jbw_put_byte(&bw, 'F');
    pvc02v_jbw_put_byte(&bw, 0x00);
    pvc02v_jbw_put_byte(&bw, 1);
    pvc02v_jbw_put_byte(&bw, 1);
    pvc02v_jbw_put_byte(&bw, 0);
    pvc02v_jbw_put_be16(&bw, 1);
    pvc02v_jbw_put_be16(&bw, 1);
    pvc02v_jbw_put_byte(&bw, 0);
    pvc02v_jbw_put_byte(&bw, 0);

    /* DQT (Luma id=0, Chroma id=1) */
    pvc02v_jpeg_write_dqt(&bw, 0, luma_qt_zz);
    pvc02v_jpeg_write_dqt(&bw, 1, chroma_qt_zz);

    /* SOF0 (Baseline DCT) */
    pvc02v_jbw_put_be16(&bw, 0xFFC0);
    pvc02v_jbw_put_be16(&bw, 17);
    pvc02v_jbw_put_byte(&bw, 8);
    pvc02v_jbw_put_be16(&bw, (uint16_t)dst_h);
    pvc02v_jbw_put_be16(&bw, (uint16_t)dst_w);
    pvc02v_jbw_put_byte(&bw, 3);
    /* Comp 1: Y */
    pvc02v_jbw_put_byte(&bw, 1);
    pvc02v_jbw_put_byte(&bw, yuv422 ? 0x21u : 0x22u);
    pvc02v_jbw_put_byte(&bw, 0);
    /* Comp 2: Cb */
    pvc02v_jbw_put_byte(&bw, 2);
    pvc02v_jbw_put_byte(&bw, 0x11u);
    pvc02v_jbw_put_byte(&bw, 1);
    /* Comp 3: Cr */
    pvc02v_jbw_put_byte(&bw, 3);
    pvc02v_jbw_put_byte(&bw, 0x11u);
    pvc02v_jbw_put_byte(&bw, 1);

    /* DHT (DC Luma, AC Luma, DC Chroma, AC Chroma) */
    pvc02v_jpeg_write_dht(&bw, 0x00, pvc02v_jpeg_dc_luma_bits,
                          pvc02v_jpeg_dc_luma_vals, 12);
    pvc02v_jpeg_write_dht(&bw, 0x10, pvc02v_jpeg_ac_luma_bits,
                          pvc02v_jpeg_ac_luma_vals, 162);
    pvc02v_jpeg_write_dht(&bw, 0x01, pvc02v_jpeg_dc_chroma_bits,
                          pvc02v_jpeg_dc_chroma_vals, 12);
    pvc02v_jpeg_write_dht(&bw, 0x11, pvc02v_jpeg_ac_chroma_bits,
                          pvc02v_jpeg_ac_chroma_vals, 162);

    /* SOS */
    pvc02v_jbw_put_be16(&bw, 0xFFDA);
    pvc02v_jbw_put_be16(&bw, 12);
    pvc02v_jbw_put_byte(&bw, 3);
    pvc02v_jbw_put_byte(&bw, 1);
    pvc02v_jbw_put_byte(&bw, 0x00);
    pvc02v_jbw_put_byte(&bw, 2);
    pvc02v_jbw_put_byte(&bw, 0x11);
    pvc02v_jbw_put_byte(&bw, 3);
    pvc02v_jbw_put_byte(&bw, 0x11);
    pvc02v_jbw_put_byte(&bw, 0);  /* Ss */
    pvc02v_jbw_put_byte(&bw, 63); /* Se */
    pvc02v_jbw_put_byte(&bw, 0);  /* Ah/Al */

    /* Precompute X/Y source-pixel LUTs (including boundary padding for partial
     * edge MCUs) and encode MCU rows in L2-cache-hot parallel batches. */
    const int mcu_h = yuv422 ? 8 : 16;
    const int mcu_cols = (dst_w + 15) / 16;
    const int mcu_rows = (dst_h + mcu_h - 1) / mcu_h;
    const int pad_w = mcu_cols * 16;
    const int pad_h = mcu_rows * mcu_h;
    const size_t blocks_per_mcu = yuv422 ? 4u : 6u;
    const int batch_rows = MIN(mcu_rows, 32);

    int *sx_tab = g_new(int, pad_w);
    int *sy_tab = g_new(int, pad_h);
    if (src_w > 0 && src_h > 0) {
        for (int x = 0; x < pad_w; x++) {
            int cx = (x >= dst_w) ? (dst_w - 1) : x;
            int sx = (src_w == dst_w) ? cx : (int)(((int64_t)cx * src_w) / dst_w);
            sx_tab[x] = (sx >= src_w) ? (src_w - 1) : sx;
        }
        for (int y = 0; y < pad_h; y++) {
            int cy = (y >= dst_h) ? (dst_h - 1) : y;
            int sy = (src_h == dst_h) ? cy : (int)(((int64_t)cy * src_h) / dst_h);
            sy_tab[y] = (sy >= src_h) ? (src_h - 1) : sy;
        }
    }

    size_t batch_blocks = (size_t)batch_rows * (size_t)mcu_cols * blocks_per_mcu;
    int16_t (*qblocks)[64] = g_malloc(batch_blocks * sizeof(*qblocks));
    uint8_t *last_nz_arr = g_new(uint8_t, batch_blocks);

    Pvc02vJpegEncBatchCtx ectx = {
        .xrgb = xrgb,
        .stride_px = stride_px,
        .src_w = src_w,
        .src_h = src_h,
        .dst_w = dst_w,
        .dst_h = dst_h,
        .yuv422 = yuv422,
        .mcu_row0 = 0,
        .mcu_cols = mcu_cols,
        .sx_tab = sx_tab,
        .sy_tab = sy_tab,
        .luma_aan_inv_qt = luma_aan_inv_qt,
        .chroma_aan_inv_qt = chroma_aan_inv_qt,
        .qblocks = qblocks,
        .last_nz_arr = last_nz_arr,
    };

    for (int row0 = 0; row0 < mcu_rows && !bw.overflow; row0 += batch_rows) {
        int cur_rows = MIN(batch_rows, mcu_rows - row0);
        ectx.mcu_row0 = row0;
        if (cur_rows >= 2 && (cur_rows * mcu_cols) >= 32) {
            pvc02v_parallel_for((size_t)cur_rows,
                                pvc02v_jpeg_enc_row_worker, &ectx);
        } else {
            for (int r = 0; r < cur_rows; r++) {
                pvc02v_jpeg_enc_row_worker((size_t)r, &ectx);
            }
        }

        size_t cur_mcus = (size_t)cur_rows * (size_t)mcu_cols;
        if (yuv422) {
            for (size_t m = 0; m < cur_mcus && !bw.overflow; m++) {
                size_t bi = m * 4u;
                pvc02v_jpeg_emit_qblock(&bw, qblocks[bi + 0], last_nz_arr[bi + 0],
                                        g_pvc02v_jpeg_tbl.dc_luma_code,
                                        g_pvc02v_jpeg_tbl.dc_luma_size,
                                        g_pvc02v_jpeg_tbl.ac_luma_code,
                                        g_pvc02v_jpeg_tbl.ac_luma_size,
                                        &prev_dc_y);
                pvc02v_jpeg_emit_qblock(&bw, qblocks[bi + 1], last_nz_arr[bi + 1],
                                        g_pvc02v_jpeg_tbl.dc_luma_code,
                                        g_pvc02v_jpeg_tbl.dc_luma_size,
                                        g_pvc02v_jpeg_tbl.ac_luma_code,
                                        g_pvc02v_jpeg_tbl.ac_luma_size,
                                        &prev_dc_y);
                pvc02v_jpeg_emit_qblock(&bw, qblocks[bi + 2], last_nz_arr[bi + 2],
                                        g_pvc02v_jpeg_tbl.dc_chroma_code,
                                        g_pvc02v_jpeg_tbl.dc_chroma_size,
                                        g_pvc02v_jpeg_tbl.ac_chroma_code,
                                        g_pvc02v_jpeg_tbl.ac_chroma_size,
                                        &prev_dc_cb);
                pvc02v_jpeg_emit_qblock(&bw, qblocks[bi + 3], last_nz_arr[bi + 3],
                                        g_pvc02v_jpeg_tbl.dc_chroma_code,
                                        g_pvc02v_jpeg_tbl.dc_chroma_size,
                                        g_pvc02v_jpeg_tbl.ac_chroma_code,
                                        g_pvc02v_jpeg_tbl.ac_chroma_size,
                                        &prev_dc_cr);
            }
        } else {
            for (size_t m = 0; m < cur_mcus && !bw.overflow; m++) {
                size_t bi = m * 6u;
                for (size_t b = 0; b < 4u; b++) {
                    pvc02v_jpeg_emit_qblock(&bw, qblocks[bi + b], last_nz_arr[bi + b],
                                            g_pvc02v_jpeg_tbl.dc_luma_code,
                                            g_pvc02v_jpeg_tbl.dc_luma_size,
                                            g_pvc02v_jpeg_tbl.ac_luma_code,
                                            g_pvc02v_jpeg_tbl.ac_luma_size,
                                            &prev_dc_y);
                }
                pvc02v_jpeg_emit_qblock(&bw, qblocks[bi + 4], last_nz_arr[bi + 4],
                                        g_pvc02v_jpeg_tbl.dc_chroma_code,
                                        g_pvc02v_jpeg_tbl.dc_chroma_size,
                                        g_pvc02v_jpeg_tbl.ac_chroma_code,
                                        g_pvc02v_jpeg_tbl.ac_chroma_size,
                                        &prev_dc_cb);
                pvc02v_jpeg_emit_qblock(&bw, qblocks[bi + 5], last_nz_arr[bi + 5],
                                        g_pvc02v_jpeg_tbl.dc_chroma_code,
                                        g_pvc02v_jpeg_tbl.dc_chroma_size,
                                        g_pvc02v_jpeg_tbl.ac_chroma_code,
                                        g_pvc02v_jpeg_tbl.ac_chroma_size,
                                        &prev_dc_cr);
            }
        }
    }

    g_free(last_nz_arr);
    g_free(qblocks);
    g_free(sy_tab);
    g_free(sx_tab);

    pvc02v_jbw_flush_bits(&bw);

    /* EOI */
    pvc02v_jbw_put_be16(&bw, 0xFFD9);

    return bw.overflow ? 0 : bw.pos;
}

static size_t pvc02v_jpeg_encode_rgb_stride(const uint32_t *xrgb,
                                            int stride_px,
                                            int src_w, int src_h,
                                            int dst_w, int dst_h,
                                            bool yuv422,
                                            uint8_t *out, size_t out_cap)
{
    return pvc02v_jpeg_encode_rgb_q(xrgb, stride_px, src_w, src_h,
                                    dst_w, dst_h, yuv422, 85, out, out_cap);
}

/* =========================================================================
 * Hardware JPEG CODEC MMIO (CODEC-ch0 @ 0x7C060000, CODEC-ch1 @ 0x7C070000)
 * ========================================================================= */

static void pvc02v_codec_irq_lower_cb(void *opaque)
{
    PVC02VCodecCtx *ctx = opaque;
    PVC02VState *s = ctx->s;
    int ch = ctx->ch;

    if (s->codec_irq[ch]) {
        qemu_irq_lower(s->codec_irq[ch]);
    }
    if (s->codec_dma_irq[ch]) {
        qemu_irq_lower(s->codec_dma_irq[ch]);
    }
}

static void pvc02v_codec_complete_cb(void *opaque)
{
    PVC02VCodecCtx *ctx = opaque;
    PVC02VState *s = ctx->s;
    int ch = ctx->ch;
    uint32_t dma_intid = (ch == 0) ? 231u : 237u;

    s->codec_busy[ch] = false;
    s->codec_last_done_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    /* Set IRQ pending bit 8 (0x0100) and ensure bit 1 == 0 for JPEG ISR */
    s->codec_top[ch][0x000 / 2] =
        (s->codec_top[ch][0x000 / 2] & (uint16_t)~0x0002u) | 0x0100u;
    /* Stream completion status: bits 13:8 == 0x00 (success),
     * +0x4010 bit 2 (0x0004) == 1 (normal JPEG decode done, checked by 0x04206484). */
    s->codec_stream[ch][0x008 / 2] = 0;
    s->codec_stream[ch][0x010 / 2] = 0x0004u;
    /* Clear JPEG core kick bit 15 & stream decode kick bit 0 */
    s->codec_jpeg[ch][0x000 / 2] &= (uint16_t)~0x8000u;
    s->codec_stream[ch][0x002 / 2] &= (uint16_t)~0x0001u;

    if (s->codec_trace) {
        fprintf(stderr,
                "[codec%d] complete -> top0=0x%04x pulse INTID=%d dma=%d\n",
                ch, s->codec_top[ch][0x000 / 2],
                ch == 0 ? 234 : 240,
                pvc02v_gic_irq_is_enabled(dma_intid) ? (int)dma_intid : 0);
    }

    if (s->codec_irq[ch]) {
        qemu_irq_lower(s->codec_irq[ch]);
        qemu_irq_raise(s->codec_irq[ch]);
    }
    if (s->codec_dma_irq[ch] && pvc02v_gic_irq_is_enabled(dma_intid)) {
        qemu_irq_lower(s->codec_dma_irq[ch]);
        qemu_irq_raise(s->codec_dma_irq[ch]);
    }
    timer_mod_ns(s->codec_irq_lower_timer[ch],
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 200000);
}

static bool pvc02v_codec_dim_sensible(uint16_t w, uint16_t h)
{
    return w >= 160 && w <= 4096 && h >= 120 && h <= 4096 &&
           (uint32_t)w <= (uint32_t)h * 4u &&
           (uint32_t)h <= (uint32_t)w * 4u;
}

static void pvc02v_codec_kick(PVC02VState *s, int ch)
{
    pvc02v_codec_lower_irqs(s, ch);

    uint32_t raw0 = (uint32_t)s->codec_top[ch][0x084 / 2] |
                    ((uint32_t)s->codec_top[ch][0x086 / 2] << 16);
    uint32_t raw0_end = (uint32_t)s->codec_top[ch][0x088 / 2] |
                        ((uint32_t)s->codec_top[ch][0x08A / 2] << 16);
    uint32_t raw1 = (uint32_t)s->codec_top[ch][0x08C / 2] |
                    ((uint32_t)s->codec_top[ch][0x08E / 2] << 16);
    uint32_t raw1_end = (uint32_t)s->codec_top[ch][0x090 / 2] |
                        ((uint32_t)s->codec_top[ch][0x092 / 2] << 16);
    uint32_t pa0 = raw0 & 0x3FFFFFFFu;
    uint32_t pa0_end = raw0_end & 0x3FFFFFFFu;
    uint32_t pa1 = raw1 & 0x3FFFFFFFu;
    uint32_t pa1_end = raw1_end & 0x3FFFFFFFu;

    uint16_t fmt = (s->codec_jpeg[ch][0x008 / 2] >> 8) & 0x3Fu;
    bool yuv422 = (fmt == 0x21u);

    /* Determine target dimensions: default to liveview 864x480 unless firmware
     * configured sensible dimensions in JPEG core +0x20C..+0x214. */
    int dst_w = PVC02V_LV_W;
    int dst_h = PVC02V_LV_H;
    uint16_t req_w0 = s->codec_jpeg[ch][0x20C / 2];
    uint16_t req_h0 = s->codec_jpeg[ch][0x20E / 2];
    uint16_t req_w1 = s->codec_jpeg[ch][0x210 / 2];
    uint16_t req_h1 = s->codec_jpeg[ch][0x212 / 2];
    if (pvc02v_codec_dim_sensible(req_w0, req_h0)) {
        dst_w = req_w0 & ~15;
        dst_h = req_h0 & ~15;
    } else if (pvc02v_codec_dim_sensible(req_w1, req_h1)) {
        dst_w = req_w1 & ~15;
        dst_h = req_h1 & ~15;
    }

    size_t buf0_cap = 2 * 1024 * 1024;
    if (pa0_end > pa0 && (size_t)(pa0_end - pa0) < buf0_cap) {
        buf0_cap = (size_t)(pa0_end - pa0);
    }
    if (pa0 < PVC02V_RAM_SIZE && buf0_cap > PVC02V_RAM_SIZE - pa0) {
        buf0_cap = PVC02V_RAM_SIZE - pa0;
    }

    const uint32_t *src_fb = s->lv_fb;
    int src_stride = PVC02V_LV_W;
    int src_w = PVC02V_LV_W;
    if (s->raw_loaded && s->lv_fb && s->lv_active_w > 0 &&
        s->lv_active_x0 + s->lv_active_w <= PVC02V_LV_W) {
        src_fb = s->lv_fb + s->lv_active_x0;
        src_w = s->lv_active_w;
    }

    uint8_t *enc_buf = g_malloc(buf0_cap > 0 ? buf0_cap : 1);
    size_t enc_len = 0;
    if (buf0_cap >= 1024) {
        enc_len = pvc02v_jpeg_encode_rgb_stride(src_fb, src_stride, src_w, PVC02V_LV_H,
                                                dst_w, dst_h, yuv422,
                                                enc_buf, buf0_cap);
        if (enc_len == 0 && (dst_w != PVC02V_LV_W || dst_h != PVC02V_LV_H)) {
            dst_w = PVC02V_LV_W;
            dst_h = PVC02V_LV_H;
            enc_len = pvc02v_jpeg_encode_rgb_stride(src_fb, src_stride, src_w, PVC02V_LV_H,
                                                    dst_w, dst_h, yuv422,
                                                    enc_buf, buf0_cap);
        }
    }

    if (enc_len > 0 && pa0 >= 0x00100000u &&
        (uint64_t)pa0 + enc_len < PVC02V_RAM_SIZE) {
        address_space_write(&address_space_memory, pa0,
                            MEMTXATTRS_UNSPECIFIED, enc_buf, enc_len);
    }
    g_free(enc_buf);

    /* Optional Stream 1 thumbnail (160x120 DCF standard) */
    size_t thumb_len = 0;
    if (pa1 >= 0x00100000u && pa1 != pa0 && pa1 < PVC02V_RAM_SIZE) {
        size_t buf1_cap = 256 * 1024;
        if (pa1_end > pa1 && (size_t)(pa1_end - pa1) < buf1_cap) {
            buf1_cap = (size_t)(pa1_end - pa1);
        }
        if (buf1_cap > PVC02V_RAM_SIZE - pa1) {
            buf1_cap = PVC02V_RAM_SIZE - pa1;
        }
        if (buf1_cap >= 1024) {
            uint8_t *tbuf = g_malloc(buf1_cap);
            thumb_len = pvc02v_jpeg_encode_rgb_stride(src_fb, src_stride,
                                                      src_w, PVC02V_LV_H,
                                                      160, 120, yuv422,
                                                      tbuf, buf1_cap);
            if (thumb_len > 0 &&
                (uint64_t)pa1 + thumb_len < PVC02V_RAM_SIZE) {
                address_space_write(&address_space_memory, pa1,
                                    MEMTXATTRS_UNSPECIFIED, tbuf, thumb_len);
            }
            g_free(tbuf);
        }
    }

    /* Publish encoded Stream 0 byte length into JPEG core counters */
    uint32_t len32 = (uint32_t)enc_len;
    s->codec_jpeg[ch][0x304 / 2] = (uint16_t)(len32 & 0xFFFFu);
    s->codec_jpeg[ch][0x306 / 2] = (uint16_t)((len32 >> 16) & 0xFFFFu);
    s->codec_jpeg[ch][0x5B8 / 2] = (uint16_t)(len32 & 0xFFFFu);
    s->codec_jpeg[ch][0x5BA / 2] = (uint16_t)((len32 >> 16) & 0xFFFFu);

    s->codec_enc_count++;

    /* Trigger brief ~60 ms shutter-blackout visual feedback */
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->lv_shutter_blink_until_ns = now + 60LL * SCALE_MS;
    s->osd_dirty = true;

    if (s->codec_trace) {
        fprintf(stderr,
                "[codec%d] KICK #%u fmt=0x%02x(%s) %dx%d "
                "pa0=0x%08x(raw=0x%08x) len=%zu "
                "pa1=0x%08x thumb=%zu\n",
                ch, s->codec_enc_count, fmt, yuv422 ? "422" : "420",
                dst_w, dst_h, pa0, raw0, enc_len, pa1, thumb_len);
    }

    /* Schedule completion IRQ in 2 ms virtual time */
    s->codec_busy[ch] = true;
    timer_mod_ns(s->codec_timer[ch], now + 2LL * SCALE_MS);
}

static inline uint32_t pvc02v_codec_bus_to_cpu(uint32_t raw_addr)
{
    uint32_t hi = raw_addr & 0xF0000000u;
    if (hi == 0x50000000u) {
        /* Bank 5 -> DDR offset 0x20000000 (CPU 0xA0000000 / bank-5 0xE0000000) */
        return 0xA0000000u | (raw_addr & 0x0FFFFFFFu);
    }
    if (hi == 0x60000000u) {
        /* Bank 6 -> DDR offset 0x30000000 (CPU 0xB0000000 / bank-6 0xE0000000) */
        return 0xB0000000u | (raw_addr & 0x0FFFFFFFu);
    }
    return raw_addr & 0x3FFFFFFFu;
}

static void pvc02v_codec_stream_encode_kick(PVC02VState *s, int ch)
{
    pvc02v_codec_lower_irqs(s, ch);

    uint32_t raw_dst = (uint32_t)s->codec_top[ch][0x00E / 2] |
                       ((uint32_t)s->codec_top[ch][0x010 / 2] << 16);
    bool is_bank6 = ((raw_dst & 0xF0000000u) == 0x60000000u);
    uint32_t dst_cpu = pvc02v_codec_bus_to_cpu(raw_dst);
    uint32_t pa_low28 = raw_dst & 0x0FFFFFFFu;
    uint32_t end28 = ((uint32_t)s->codec_top[ch][0x01A / 2] |
                      (((uint32_t)s->codec_top[ch][0x01C / 2] & 0x0FFFu) << 16));
    uint32_t cap = (end28 - pa_low28) & 0x0FFFFFFFu;
    bool writable = false;

    if (cap == 0 || cap > 24u * 1024u * 1024u) {
        cap = 256u * 1024u;
    }
    if (is_bank6 && s->bank6_ptr) {
        uint32_t avail = 0x10000000u - pa_low28;
        if (cap > avail) {
            cap = avail;
        }
        writable = true;
    } else if (dst_cpu >= 0x80000000u && dst_cpu < 0xC0000000u) {
        uint32_t avail = 0xC0000000u - dst_cpu;
        if (cap > avail) {
            cap = avail;
        }
        writable = true;
    } else if (dst_cpu >= 0x00100000u && dst_cpu < PVC02V_RAM_SIZE) {
        uint32_t avail = (uint32_t)(PVC02V_RAM_SIZE - dst_cpu);
        if (cap > avail) {
            cap = avail;
        }
        writable = true;
    }

    int dst_w = PVC02V_LV_W;
    int dst_h = PVC02V_LV_H;
    uint8_t *enc_buf = g_malloc(cap > 0 ? cap : 1u);
    size_t enc_len = 0;
    const uint32_t *src_fb = s->lv_fb;
    int src_stride = PVC02V_LV_W;
    int src_w = PVC02V_LV_W;
    if (s->raw_loaded && s->lv_fb && s->lv_active_w > 0 &&
        s->lv_active_x0 + s->lv_active_w <= PVC02V_LV_W) {
        src_fb = s->lv_fb + s->lv_active_x0;
        src_w = s->lv_active_w;
    }

    if (cap > 3u * 1024u * 1024u) {
        /* Case A: KICK #2 Main Still Photo (~15 MiB DDR stream buffer) */
        uint16_t aspect = 0x0100u;
        uint8_t qual = 0u;
        if (s->ram_ptr) {
            memcpy(&aspect, s->ram_ptr + 0x06138470u, 2);
            qual = s->ram_ptr[0x06138114u];
        }
        switch (aspect) {
        case 0x0200u: dst_w = 5184; dst_h = 3456; break; /* 3:2 */
        case 0x0300u: dst_w = 5184; dst_h = 2912; break; /* 16:9 */
        case 0x0400u: dst_w = 3888; dst_h = 3888; break; /* 1:1 */
        default:      dst_w = 5184; dst_h = 3888; break; /* 4:3 */
        }
        bool is_std = (qual == 1u || qual == 5u);
        bool use_422 = !is_std;
        int base_q = is_std ? 86 : 96;

        if (s->raw_loaded) {
            s->nd_shot_seq++;
            uint32_t *still_rgb = g_malloc((size_t)dst_w * (size_t)dst_h * 4u);
            if (pvc02v_raw_isp_render_still(s, dst_w, dst_h, still_rgb)) {
                enc_len = pvc02v_jpeg_encode_rgb_q(still_rgb, dst_w,
                                                   dst_w, dst_h, dst_w, dst_h,
                                                   use_422, base_q, enc_buf, cap);
                if (enc_len == 0) {
                    enc_len = pvc02v_jpeg_encode_rgb_q(still_rgb, dst_w,
                                                       dst_w, dst_h, dst_w, dst_h,
                                                       false, 90, enc_buf, cap);
                }
                if (enc_len == 0) {
                    enc_len = pvc02v_jpeg_encode_rgb_q(still_rgb, dst_w,
                                                       dst_w, dst_h, dst_w, dst_h,
                                                       false, 80, enc_buf, cap);
                }
                if (enc_len == 0) {
                    int hw = (dst_w / 2) & ~15;
                    int hh = (dst_h / 2) & ~15;
                    enc_len = pvc02v_jpeg_encode_rgb_q(still_rgb, dst_w,
                                                       dst_w, dst_h, hw, hh,
                                                       false, 85, enc_buf, cap);
                    if (enc_len > 0) {
                        dst_w = hw;
                        dst_h = hh;
                    }
                }
            }
            g_free(still_rgb);
            /* Increment live shutter count in NOVA IO mailbox (0x11518000 + 36) */
            if (enc_len > 0 && s->ram_ptr && 0x01518028u <= PVC02V_RAM_SIZE) {
                uint32_t sc = 0;
                memcpy(&sc, s->ram_ptr + 0x01518000u + 36u, 4);
                sc++;
                memcpy(s->ram_ptr + 0x01518000u + 36u, &sc, 4);
            }
        } else if (s->lv_fb != NULL) {
            dst_w = 1920;
            dst_h = 1080;
            enc_len = pvc02v_jpeg_encode_rgb_q(src_fb, src_stride,
                                               src_w, PVC02V_LV_H,
                                               dst_w, dst_h,
                                               false, 92, enc_buf, cap);
            if (enc_len == 0) {
                dst_w = PVC02V_LV_W;
                dst_h = PVC02V_LV_H;
                enc_len = pvc02v_jpeg_encode_rgb_stride(src_fb, src_stride,
                                                        src_w, PVC02V_LV_H,
                                                        dst_w, dst_h, false,
                                                        enc_buf, cap);
            }
        }
    } else if (cap >= 512u * 1024u) {
        /* Case B: KICK #3 MPF ScreenNail preview (cap ~2 MiB): keep width=1440
         * (0x05A0, matching GX9 SOF0 patcher) while preserving shooting aspect ratio. */
        uint16_t aspect = 0x0100u;
        if (s->ram_ptr) {
            memcpy(&aspect, s->ram_ptr + 0x06138470u, 2);
        }
        dst_w = 1440;
        switch (aspect) {
        case 0x0200u: dst_h = 960;  break; /* 3:2 */
        case 0x0300u: dst_h = 810;  break; /* 16:9 */
        case 0x0400u: dst_h = 1440; break; /* 1:1 */
        default:      dst_h = 1080; break; /* 4:3 */
        }
        if (s->raw_loaded) {
            uint32_t *sn_rgb = g_malloc((size_t)dst_w * (size_t)dst_h * 4u);
            if (pvc02v_raw_isp_render_still(s, dst_w, dst_h, sn_rgb)) {
                enc_len = pvc02v_jpeg_encode_rgb_q(sn_rgb, dst_w,
                                                   dst_w, dst_h, dst_w, dst_h,
                                                   false, 88, enc_buf, cap);
                if (enc_len == 0) {
                    enc_len = pvc02v_jpeg_encode_rgb_q(sn_rgb, dst_w,
                                                       dst_w, dst_h, dst_w, dst_h,
                                                       false, 80, enc_buf, cap);
                }
            }
            g_free(sn_rgb);
        }
        if (enc_len == 0 && s->lv_fb != NULL) {
            enc_len = pvc02v_jpeg_encode_rgb_stride(src_fb, src_stride,
                                                    src_w, PVC02V_LV_H,
                                                    dst_w, dst_h, false,
                                                    enc_buf, cap);
        }
    } else {
        /* Case C/D: KICK #4 EXIF 160x120 thumbnail or KICK #1 dry-run */
        static const int fallback_w[3] = { 640, 320, 160 };
        static const int fallback_h[3] = { 480, 240, 120 };
        if (cap <= 32768u) {
            dst_w = 160;
            dst_h = 120;
        } else {
            dst_w = PVC02V_LV_W;
            dst_h = PVC02V_LV_H;
        }
        if (cap >= 1024u && s->lv_fb != NULL) {
            enc_len = pvc02v_jpeg_encode_rgb_stride(src_fb, src_stride,
                                                    src_w, PVC02V_LV_H,
                                                    dst_w, dst_h, false,
                                                    enc_buf, cap);
            for (int i = 0; enc_len == 0 && i < 3; i++) {
                if (fallback_w[i] < dst_w) {
                    dst_w = fallback_w[i];
                    dst_h = fallback_h[i];
                    enc_len = pvc02v_jpeg_encode_rgb_stride(src_fb, src_stride,
                                                            src_w, PVC02V_LV_H,
                                                            dst_w, dst_h, false,
                                                            enc_buf, cap);
                }
            }
        }
    }

    if (enc_len > 0 && writable) {
        if (is_bank6 && s->bank6_ptr) {
            memcpy(s->bank6_ptr + pa_low28, enc_buf, enc_len);
        } else {
            address_space_write(&address_space_memory, dst_cpu,
                                MEMTXATTRS_UNSPECIFIED, enc_buf, enc_len);
        }
    }
    g_free(enc_buf);

    uint32_t len32 = (uint32_t)enc_len;
    s->codec_stream[ch][0x008 / 2] = 0;
    s->codec_stream[ch][0x020 / 2] = (uint16_t)(len32 & 0xFFFFu);
    s->codec_stream[ch][0x022 / 2] = (uint16_t)((len32 >> 16) & 0xFFFFu);
    s->codec_stream[ch][0x030 / 2] = 0;
    s->codec_jpeg[ch][0x304 / 2] = (uint16_t)(len32 & 0xFFFFu);
    s->codec_jpeg[ch][0x306 / 2] = (uint16_t)((len32 >> 16) & 0xFFFFu);
    s->codec_jpeg[ch][0x5B8 / 2] = (uint16_t)(len32 & 0xFFFFu);
    s->codec_jpeg[ch][0x5BA / 2] = (uint16_t)((len32 >> 16) & 0xFFFFu);

    s->codec_enc_count++;

    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->lv_shutter_blink_until_ns = now + 60LL * SCALE_MS;
    s->osd_dirty = true;

    if (s->codec_trace) {
        fprintf(stderr,
                "[codec%d] KICK #%u (stream-enc) %dx%d raw=0x%08x dst=0x%08x cap=%u len=%zu top1c=0x%04x\n",
                ch, s->codec_enc_count, dst_w, dst_h, raw_dst, dst_cpu, cap, enc_len,
                s->codec_top[ch][0x01C / 2]);
    }

    s->codec_busy[ch] = true;
    timer_mod_ns(s->codec_timer[ch], now + 2LL * SCALE_MS);
}

static uint16_t pvc02v_codec_read16(PVC02VState *s, int ch, hwaddr offset)
{
    if (offset < 0x4000) {
        uint32_t idx = (uint32_t)(offset >> 1);
        if (idx < ARRAY_SIZE(s->codec_top[ch])) {
            return s->codec_top[ch][idx];
        }
        return 0;
    } else if (offset < 0x8000) {
        uint32_t idx = (uint32_t)((offset - 0x4000) >> 1);
        if (idx < ARRAY_SIZE(s->codec_stream[ch])) {
            uint16_t v = s->codec_stream[ch][idx];
            if (offset == 0x4008) {
                /* Ensure error code bits 13:8 are always 0 (success) */
                v &= (uint16_t)~0x3F00u;
            }
            return v;
        }
        return 0;
    } else {
        uint32_t idx = (uint32_t)((offset - 0x8000) >> 1);
        if (idx < ARRAY_SIZE(s->codec_jpeg[ch])) {
            return s->codec_jpeg[ch][idx];
        }
        return 0;
    }
}

static void pvc02v_codec_write16(PVC02VState *s, int ch,
                                 hwaddr offset, uint16_t val)
{
    if (offset < 0x4000) {
        uint32_t idx = (uint32_t)(offset >> 1);
        if (idx < ARRAY_SIZE(s->codec_top[ch])) {
            s->codec_top[ch][idx] = val;
            if (offset == 0x000) {
                if ((val & 0x0100u) == 0 && s->codec_irq[ch]) {
                    qemu_irq_lower(s->codec_irq[ch]);
                }
            } else if (offset == 0x002) {
                if ((val & 0x8000u) != 0) {
                    s->codec_top[ch][0x000 / 2] &= (uint16_t)~0x0100u;
                    if (s->codec_irq[ch]) {
                        qemu_irq_lower(s->codec_irq[ch]);
                    }
                    if (s->codec_trace) {
                        fprintf(stderr, "[codec%d] IRQ ack (+0x002 <- 0x%04x)\n",
                                ch, val);
                    }
                }
            } else if (s->codec_trace &&
                       (offset >= 0x084 && offset <= 0x092)) {
                fprintf(stderr, "[codec%d] top+0x%03x <- 0x%04x\n",
                        ch, (unsigned)offset, val);
            }
        }
    } else if (offset < 0x8000) {
        uint32_t idx = (uint32_t)((offset - 0x4000) >> 1);
        if (idx < ARRAY_SIZE(s->codec_stream[ch])) {
            s->codec_stream[ch][idx] = val;
            if (offset == 0x4002 && (val & 0x0001u) != 0 &&
                (s->codec_stream[ch][0] & 0x0040u) != 0) {
                if (s->codec_busy[ch]) {
                    if (s->codec_timer[ch]) {
                        timer_del(s->codec_timer[ch]);
                    }
                    s->codec_busy[ch] = false;
                    if (s->codec_trace) {
                        fprintf(stderr, "[codec%d] re-kick while busy\n", ch);
                    }
                }
                uint32_t op_mode = 0;
                if (s->ram_ptr) {
                    memcpy(&op_mode, s->ram_ptr + 0x05EC7098, 4);
                }
                s->codec_stream[ch][0x010 / 2] = 0;
                if (op_mode == 2u) {
                    pvc02v_codec_decode_kick(s, ch);
                } else {
                    pvc02v_codec_stream_encode_kick(s, ch);
                }
            }
        }
    } else {
        hwaddr joff = offset - 0x8000;
        uint32_t idx = (uint32_t)(joff >> 1);
        if (idx < ARRAY_SIZE(s->codec_jpeg[ch])) {
            s->codec_jpeg[ch][idx] = val;
            if (joff == 0x000) {
                if ((val & 0x8000u) != 0 && !s->codec_busy[ch]) {
                    pvc02v_codec_kick(s, ch);
                }
            } else if (s->codec_trace &&
                       (joff == 0x008 ||
                        (joff >= 0x20C && joff <= 0x214))) {
                fprintf(stderr, "[codec%d] jpeg+0x%03x <- 0x%04x\n",
                        ch, (unsigned)joff, val);
            }
        }
    }
}

static uint64_t pvc02v_codec_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VCodecCtx *ctx = opaque;
    PVC02VState *s = ctx->s;
    int ch = ctx->ch;

    if (size == 2) {
        return pvc02v_codec_read16(s, ch, offset & ~1ULL);
    } else if (size == 4) {
        uint32_t lo = pvc02v_codec_read16(s, ch, offset & ~1ULL);
        uint32_t hi = pvc02v_codec_read16(s, ch, (offset & ~1ULL) + 2);
        return lo | (hi << 16);
    } else {
        uint16_t v = pvc02v_codec_read16(s, ch, offset & ~1ULL);
        return (offset & 1ULL) ? (v >> 8) : (v & 0xFFu);
    }
}

static void pvc02v_codec_write(void *opaque, hwaddr offset,
                               uint64_t value, unsigned size)
{
    PVC02VCodecCtx *ctx = opaque;
    PVC02VState *s = ctx->s;
    int ch = ctx->ch;

    if (size == 2) {
        pvc02v_codec_write16(s, ch, offset & ~1ULL, (uint16_t)value);
    } else if (size == 4) {
        pvc02v_codec_write16(s, ch, offset & ~1ULL, (uint16_t)(value & 0xFFFFu));
        pvc02v_codec_write16(s, ch, (offset & ~1ULL) + 2,
                             (uint16_t)((value >> 16) & 0xFFFFu));
    } else {
        hwaddr aligned = offset & ~1ULL;
        uint16_t cur = pvc02v_codec_read16(s, ch, aligned);
        if (offset & 1ULL) {
            cur = (uint16_t)((cur & 0x00FFu) | ((value & 0xFFu) << 8));
        } else {
            cur = (uint16_t)((cur & 0xFF00u) | (value & 0xFFu));
        }
        pvc02v_codec_write16(s, ch, aligned, cur);
    }
}

static const MemoryRegionOps pvc02v_codec_ops = {
    .read = pvc02v_codec_read,
    .write = pvc02v_codec_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* =========================================================================
 * 2-Stage Shutter Helper (S1 half-press -> S1+S2 full-press -> release)
 * ========================================================================= */

static void pvc02v_shutter_stage_tick(void *opaque)
{
    PVC02VState *s = opaque;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    int idx_s1 = ctz32(PVC02V_KEY_BIT_S1);
    int idx_s2 = ctz32(PVC02V_KEY_BIT_S2);

    if (s->shutter_stage == 1) {
        /* Stage 2: assert S2 while keeping S1 held */
        s->shutter_stage = 2;
        s->key_latched_state |= (PVC02V_KEY_BIT_S1 | PVC02V_KEY_BIT_S2);
        s->key_scan_cnt[idx_s2] = 0;
        s->key_last_scan_ns[idx_s2] = 0;
        s->key_release_ns[idx_s1] = now + 350LL * SCALE_MS;
        s->key_release_ns[idx_s2] = now + 200LL * SCALE_MS;
        s->key_state = s->key_phys_state | s->key_latched_state;
        pvc02v_key_reschedule_timer(s);
        timer_mod_ns(s->shutter_stage_timer, now + 90LL * SCALE_MS);
    } else if (s->shutter_stage == 2) {
        /* Stage 3: release S2, keep S1 briefly */
        s->shutter_stage = 3;
        s->key_latched_state &= ~PVC02V_KEY_BIT_S2;
        s->key_release_ns[idx_s1] = now + 200LL * SCALE_MS;
        s->key_state = s->key_phys_state | s->key_latched_state;
        pvc02v_key_reschedule_timer(s);
        timer_mod_ns(s->shutter_stage_timer, now + 60LL * SCALE_MS);
    } else {
        /* Stage 4: release S1 and return to idle */
        s->shutter_stage = 0;
        s->key_latched_state &= ~(PVC02V_KEY_BIT_S1 | PVC02V_KEY_BIT_S2);
        s->key_state = s->key_phys_state | s->key_latched_state;
        pvc02v_key_reschedule_timer(s);
    }
}

static void G_GNUC_UNUSED pvc02v_shutter_full_press(PVC02VState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    int idx_s1 = ctz32(PVC02V_KEY_BIT_S1);

    if (!s || !s->shutter_stage_timer) {
        return;
    }

    /* Stage 1: press S1 (half-shutter) for AF/AE lock */
    s->shutter_stage = 1;
    s->key_latched_state |= PVC02V_KEY_BIT_S1;
    s->key_scan_cnt[idx_s1] = 0;
    s->key_last_scan_ns[idx_s1] = 0;
    s->key_release_ns[idx_s1] = now + 900LL * SCALE_MS;
    s->key_state = s->key_phys_state | s->key_latched_state;
    pvc02v_key_reschedule_timer(s);
    timer_mod_ns(s->shutter_stage_timer, now + 350LL * SCALE_MS);
}

/* =========================================================================
 * Lens-Init Fallback ("Shoot w/o Lens" when PVC02V_LENS=0)
 * ========================================================================= */

static void pvc02v_capture_tick_acks(PVC02VState *s)
{
    uint32_t hud_ready = 0;
    address_space_read(&address_space_memory, 0x05EC7090,
                       MEMTXATTRS_UNSPECIFIED, &hud_ready, 4);
    if ((hud_ready & 0xFFFFu) != 0xFFFFu) {
        return;
    }

    if (!s->lens_enabled) {
        uint8_t lens_flag = 0;
        address_space_read(&address_space_memory, 0x05EC6F98,
                           MEMTXATTRS_UNSPECIFIED, &lens_flag, 1);
        if (lens_flag == 0xFFu) {
            uint8_t zero = 0x00u;
            address_space_write(&address_space_memory, 0x05EC6F98,
                                MEMTXATTRS_UNSPECIFIED, &zero, 1);
            if (s->codec_trace) {
                fprintf(stderr,
                        "[codec] cleared [0x05EC6F98]=0x00 (Shoot w/o Lens)\n");
            }
        }
    }

    /* Seed burst-buffer remaining-frame counters (0x05ECD6F4/F8/FC) so
     * 0x0418D264 does not abort shutter release with r0. */
    {
        uint32_t slots[3] = { 0, 0, 0 };
        address_space_read(&address_space_memory, 0x05ECD6F4,
                           MEMTXATTRS_UNSPECIFIED, slots, sizeof(slots));
        if (slots[0] == 0 && slots[1] == 0 && slots[2] == 0) {
            uint32_t init_slots[3] = { 20u, 20u, 20u };
            address_space_write(&address_space_memory, 0x05ECD6F4,
                                MEMTXATTRS_UNSPECIFIED, init_slots,
                                sizeof(init_slots));
        }
    }

    if (s->lens_enabled) {
        /* Unblock AF pause predicates checked by 0x040A253C every frame:
         *  - 0x04063B3C: expects [0x05ECE120] == 1 when [0x05ECE118] == 4
         *  - 0x041C3AEA: expects [0x05EC5CDC] == 0 (IBIS/OIS settled)
         * Then advance AF engine (0x040A2B46 -> 0x040A318E) from state 2 -> 3
         * when AF is actively requested ([0x0634FC88] == 1), letting firmware
         * post AF_DONE (0x000E8101) -> 0x041900A0 -> 0x041A76A8 natively so
         * the green AF confirmation box and focus dot render on HUD. */
        uint32_t lv_st[3] = { 0, 0, 0 };
        uint32_t ois_busy = 0;
        address_space_read(&address_space_memory, 0x05ECE118,
                           MEMTXATTRS_UNSPECIFIED, lv_st, sizeof(lv_st));
        if (lv_st[0] == 4u && lv_st[2] == 0u) {
            uint32_t one = 1u;
            address_space_write(&address_space_memory, 0x05ECE120,
                                MEMTXATTRS_UNSPECIFIED, &one, 4);
        }
        address_space_read(&address_space_memory, 0x05EC5CDC,
                           MEMTXATTRS_UNSPECIFIED, &ois_busy, 4);
        if (ois_busy == 1u) {
            uint32_t zero = 0u;
            address_space_write(&address_space_memory, 0x05EC5CDC,
                                MEMTXATTRS_UNSPECIFIED, &zero, 4);
        }

        uint32_t af_state = 0;
        uint32_t af_req = 0;
        address_space_read(&address_space_memory, 0x05ECDF44,
                           MEMTXATTRS_UNSPECIFIED, &af_state, 4);
        address_space_read(&address_space_memory, 0x0634FC88,
                           MEMTXATTRS_UNSPECIFIED, &af_req, 4);
        if (af_state == 2u && af_req == 1u) {
            uint32_t locked = 1u;
            uint32_t busy = 0u;
            int16_t rect[4] = { 0, 0, 0, 0 };
            address_space_read(&address_space_memory, 0x06129658,
                               MEMTXATTRS_UNSPECIFIED, rect, sizeof(rect));
            if (rect[0] == 0 && rect[1] == 0 && rect[2] == 0 && rect[3] == 0) {
                int16_t center_rect[4] = { 382, 190, 482, 290 };
                address_space_write(&address_space_memory, 0x06129658,
                                    MEMTXATTRS_UNSPECIFIED, center_rect,
                                    sizeof(center_rect));
            }
            address_space_write(&address_space_memory, 0x0635031C,
                                MEMTXATTRS_UNSPECIFIED, &locked, 4);
            address_space_write(&address_space_memory, 0x06350324,
                                MEMTXATTRS_UNSPECIFIED, &busy, 4);
        }

        /* After Single-Shot capture finishes (all CODEC kicks done + shutter
         * released + 500ms idle), clear stuck capture-busy bit 4 (0x0010) in
         * 0x05EC75B2 so subsequent shots are not gated by 0x0418D264. */
        if (s->codec_enc_count > 0 && !s->codec_busy[0] && !s->codec_busy[1] &&
            s->shutter_stage == 0 &&
            (s->key_state & (PVC02V_KEY_BIT_S1 | PVC02V_KEY_BIT_S2)) == 0 &&
            qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) >
                s->codec_last_done_ns + 500LL * SCALE_MS) {
            uint16_t aeaf[4] = { 0, 0, 0, 0 };
            address_space_read(&address_space_memory, 0x05EC75AC,
                               MEMTXATTRS_UNSPECIFIED, aeaf, sizeof(aeaf));
            if (aeaf[0] == 0u && aeaf[1] == 0u && (aeaf[3] & 0x0010u) != 0u) {
                aeaf[3] &= (uint16_t)~0x0010u;
                address_space_write(&address_space_memory, 0x05EC75B2,
                                    MEMTXATTRS_UNSPECIFIED, &aeaf[3], 2);
                if (s->codec_trace) {
                    fprintf(stderr,
                            "[codec] cleared post-capture busy [0x05EC75B2]=0x%04x\n",
                            aeaf[3]);
                }
            }
        }
    } else {
        /* Complete in-flight AF (0x05EC75AC: 1/3 -> 2, result 0x05EC75BC: 0 -> 3)
         * and AE (0x05EC75AE: 1 -> 2) and clear busy bits (0x05EC75B2 &= ~0x000C),
         * matching firmware 0x0417EC6A / 0x0417EC94 so 0x0418D264 returns 1 and
         * 0x0418D820 posts CAPTURE_START (0x0002C305) to mailbox 0x5A. */
        uint16_t aeaf[4] = { 0, 0, 0, 0 }; /* +0: AF, +2: AE, +4: sub, +6: busy */
        address_space_read(&address_space_memory, 0x05EC75AC,
                           MEMTXATTRS_UNSPECIFIED, aeaf, sizeof(aeaf));
        bool dirty = false;
        if (aeaf[0] == 1u || aeaf[0] == 3u) {
            aeaf[0] = 2u; /* AF_DONE */
            aeaf[2] = 0u; /* AF sub = 0 */
            aeaf[3] &= (uint16_t)~0x0004u;
            uint32_t af_res = 0;
            address_space_read(&address_space_memory, 0x05EC75BC,
                               MEMTXATTRS_UNSPECIFIED, &af_res, 4);
            if (af_res == 0u) {
                af_res = 3u; /* AF locked (accepted by 0x0417E6D0 & 0x0417E710) */
                address_space_write(&address_space_memory, 0x05EC75BC,
                                    MEMTXATTRS_UNSPECIFIED, &af_res, 4);
            }
            dirty = true;
        }
        if (aeaf[1] == 1u) {
            aeaf[1] = 2u; /* AE_DONE */
            aeaf[3] &= (uint16_t)~0x0008u;
            dirty = true;
        }
        if (aeaf[3] & 0x000Cu) {
            aeaf[3] &= (uint16_t)~0x000Cu;
            dirty = true;
        }
        if (dirty) {
            address_space_write(&address_space_memory, 0x05EC75AC,
                                MEMTXATTRS_UNSPECIFIED, aeaf, sizeof(aeaf));
        }
    }
}

/* =========================================================================
 * Hardware DDR / Frame-Buffer Free-Pool Status MMIO (0x7C150320..0x7C15033F)
 * Placed at +0x320 so it never shadows PVC02V_BOOTWIN_ADDR (0x7C15024C).
 * ========================================================================= */

static uint64_t pvc02v_bufpool_read(void *opaque, hwaddr offset, unsigned size)
{
    uint32_t val = 0;
    if (offset == 0x00u) {
        /* 0x7C150320: 128 free DDR frame-buffer blocks (sum == 0x80 for
         * 0x040287F6, and *(uint16_t *)0x7C150320 > 6 for 0x04028C44). */
        val = 0x00000080u;
    }
    if (size == 1) {
        return val & 0xFFu;
    } else if (size == 2) {
        return val & 0xFFFFu;
    }
    return val;
}

static void pvc02v_bufpool_write(void *opaque, hwaddr offset,
                                 uint64_t value, unsigned size)
{
    /* Read-only free-pool count; ignore writes so 0x7C150320 stays 0x80. */
}

static const MemoryRegionOps pvc02v_bufpool_ops = {
    .read = pvc02v_bufpool_read,
    .write = pvc02v_bufpool_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* =========================================================================
 * Initialization
 * ========================================================================= */

static void pvc02v_capture_init(PVC02VState *s, MemoryRegion *sysmem)
{
    static const hwaddr bases[2] = { PVC02V_CODEC0_BASE, PVC02V_CODEC1_BASE };
    static const int irqs[2] = { PVC02V_IRQ_CODEC0, PVC02V_IRQ_CODEC1 };
    static const char *const names[2] = { "pvc02v.codec0", "pvc02v.codec1" };

    s->codec_trace = (getenv("PVC02V_CODEC_TRACE") != NULL &&
                      strcmp(getenv("PVC02V_CODEC_TRACE"), "0") != 0);
    s->codec_enc_count = 0;
    s->lv_shutter_blink_until_ns = 0;
    s->codec_last_done_ns = 0;
    s->shutter_stage = 0;
    s->shutter_stage_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                          pvc02v_shutter_stage_tick, s);

    pvc02v_jpeg_init_tables();

    for (int ch = 0; ch < 2; ch++) {
        s->codec_ctx[ch].s = s;
        s->codec_ctx[ch].ch = ch;
        s->codec_busy[ch] = false;
    s->codec_last_done_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        memset(s->codec_top[ch], 0, sizeof(s->codec_top[ch]));
        memset(s->codec_stream[ch], 0, sizeof(s->codec_stream[ch]));
        memset(s->codec_jpeg[ch], 0, sizeof(s->codec_jpeg[ch]));

        s->codec_irq[ch] = qdev_get_gpio_in(s->gic, irqs[ch]);
        s->codec_dma_irq[ch] = qdev_get_gpio_in(s->gic, (ch == 0 ? 231 : 237) - 32);
        s->codec_timer[ch] = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                          pvc02v_codec_complete_cb,
                                          &s->codec_ctx[ch]);
        s->codec_irq_lower_timer[ch] = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                                    pvc02v_codec_irq_lower_cb,
                                                    &s->codec_ctx[ch]);

        memory_region_init_io(&s->codec_mr[ch], NULL, &pvc02v_codec_ops,
                              &s->codec_ctx[ch], names[ch], PVC02V_CODEC_SIZE);
        memory_region_add_subregion_overlap(sysmem, bases[ch],
                                            &s->codec_mr[ch], 2);
    }

    memory_region_init_io(&s->bufpool_mr, NULL, &pvc02v_bufpool_ops, s,
                          "pvc02v.bufpool", PVC02V_BUFPOOL_SIZE);
    memory_region_add_subregion_overlap(sysmem, PVC02V_BUFPOOL_BASE,
                                        &s->bufpool_mr, 2);
}
