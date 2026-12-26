/*
 * gx9_perm_tool — Clean-room zero-Panasonic-byte USB RAM Pubkey Unlocker &
 * Live Camera Cryptographic Material Extractor for Panasonic LUMIX DC-GX9
 * (DC-GX7 Mark III), Firmware V1.5 (USB Service Interface 04DA:2370).
 *
 * CLEAN-ROOM / BYOF COMPLIANCE GUARANTEE:
 *   - Contains ZERO bytes of Panasonic firmware, ROM slices, AES keys, or
 *     Panasonic public keys.
 *   - Verifies genuine DC-GX9 V1.5 RAM solely via FIPS 180-4 SHA-256 digests.
 *   - Extracts the 16-byte firmware cipher key directly from the owner's own
 *     connected camera RAM (0x047502C4) into a local git-ignored JSON file
 *     on the owner's computer so packages can be built locally from the
 *     owner's downloaded official GX9__V15.bin.
 *   - Patches only volatile RAM @ 0x04622BAA (64 bytes, restored on power-off);
 *     NEVER writes NAND Flash or EEPROM directly.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gx9_usb.h"

#define SERVICE_BASE        0x80000000u
#define KEY_BLK_ADDR        0x04622800u
#define KEY_BLK_SIZE        1024u
#define PUBKEY_BLK_OFF      0x3AAu
#define PUBKEY_ADDR         (KEY_BLK_ADDR + PUBKEY_BLK_OFF) /* 0x04622BAA */
#define AES5_BLK_ADDR       0x04750000u
#define AES5_BLK_OFF        0x2C4u
#define AES5_KEY_ADDR       (AES5_BLK_ADDR + AES5_BLK_OFF)  /* 0x047502C4 */
#define HOOK_BLK_ADDR       0x041B5C00u
#define HOOK_BLK_OFF        0x12u
#define KEY_HOOK_ADDR       (HOOK_BLK_ADDR + HOOK_BLK_OFF)  /* 0x041B5C12 */
#define PERM_STUB_V2_ADDR   0x04762000u
#define PERM_STUB_V1_ADDR   0x04760000u

#define DEFAULT_MATERIAL_FILE "gx9_camera_material.local.json"

/* SHA-256 verification digests (zero proprietary plaintext bytes stored!) */
static const char *SHA256_OFFICIAL_KEY_BLK = "3a2845f62a7b0afeaba2bdac8d5ece1902f296b4219b193004c3dbcc398ff6cc";
static const char *SHA256_OFFICIAL_PUBKEY  = "9f1c0f68e2bad2b265fae5b36d625bf9bc0a9e6c49302542fa4a1815730829d1";
static const char *SHA256_SURROUND_960     = "8e6260aec45df7193946b85fce7ba0a24946898793aba21f38a4291b0990f2c9";
static const char *SHA256_AES5_KEY         = "527bb069f7940900d77f3878a71e9c8bc9a4ac39145a505a4b6fda83c331ac9b";
static const char *SHA256_ORIG_HOOK_4B     = "bf3ae9691af284bed803b33de0078ca07651afeafb7199266d4a2cb5559992ee";

/* Shared open-source project ECDSA P-256 public key (64 B little-endian X||Y) */
static const uint8_t GX9_PROJECT_PUBKEY[64] = {
    0xA5, 0x17, 0x81, 0x16, 0xE0, 0x33, 0x7D, 0x87, 0x21, 0x9C, 0x65, 0x32, 0x3D, 0x2B, 0x0F, 0x5B,
    0xCC, 0x59, 0x64, 0xB5, 0x71, 0x64, 0x69, 0x53, 0x59, 0x55, 0x72, 0xF4, 0x47, 0xC1, 0x3A, 0x94,
    0xAD, 0xB3, 0xF7, 0xD5, 0xCE, 0xF9, 0xC5, 0x17, 0xBB, 0x7C, 0xEC, 0xC7, 0xD5, 0x9E, 0x74, 0xF1,
    0xC7, 0x1C, 0x21, 0x51, 0x85, 0xDE, 0x36, 0x7D, 0x56, 0xDD, 0xE8, 0x3B, 0x9B, 0xC0, 0x28, 0x4D,
};

static const uint8_t WRITE_ACK[16] = {
    0x08, 0x00, 0xFF, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

/* ---------------- Minimal Clean-Room FIPS 180-4 SHA-256 ---------------- */

typedef struct {
    uint32_t state[8];
    uint64_t bitcount;
    uint8_t  buf[64];
    size_t   buflen;
} sha256_ctx_t;

static const uint32_t SHA256_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t rotr32(uint32_t x, unsigned n) { return (x >> n) | (x << (32u - n)); }

static void sha256_transform(uint32_t state[8], const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + SHA256_K[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

static void sha256_init(sha256_ctx_t *ctx) {
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
    ctx->bitcount = 0;
    ctx->buflen = 0;
}

static void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        ctx->buf[ctx->buflen++] = data[i];
        if (ctx->buflen == 64u) {
            sha256_transform(ctx->state, ctx->buf);
            ctx->bitcount += 512u;
            ctx->buflen = 0;
        }
    }
}

static void sha256_final_hex(sha256_ctx_t *ctx, char hex_out[65]) {
    ctx->bitcount += (uint64_t)ctx->buflen * 8u;
    ctx->buf[ctx->buflen++] = 0x80u;
    if (ctx->buflen > 56u) {
        while (ctx->buflen < 64u) ctx->buf[ctx->buflen++] = 0u;
        sha256_transform(ctx->state, ctx->buf);
        ctx->buflen = 0;
    }
    while (ctx->buflen < 56u) ctx->buf[ctx->buflen++] = 0u;
    for (int i = 7; i >= 0; i--) {
        ctx->buf[ctx->buflen++] = (uint8_t)((ctx->bitcount >> (i * 8)) & 0xFFu);
    }
    sha256_transform(ctx->state, ctx->buf);
    for (int i = 0; i < 8; i++) {
        snprintf(hex_out + i * 8, 9, "%08x", ctx->state[i]);
    }
    hex_out[64] = '\0';
}

static void sha256_bytes_hex(const uint8_t *data, size_t len, char hex_out[65]) {
    sha256_ctx_t c;
    sha256_init(&c);
    sha256_update(&c, data, len);
    sha256_final_hex(&c, hex_out);
}

static void sha256_surround_960_hex(const uint8_t blk[1024], char hex_out[65]) {
    sha256_ctx_t c;
    sha256_init(&c);
    sha256_update(&c, blk, PUBKEY_BLK_OFF);
    sha256_update(&c, blk + PUBKEY_BLK_OFF + 64u, KEY_BLK_SIZE - (PUBKEY_BLK_OFF + 64u));
    sha256_final_hex(&c, hex_out);
}

/* ---------------- Endian, Hex & Thumb-2 BL Helpers ---------------- */

static void put_u16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_u32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void bytes_to_hex(const uint8_t *b, size_t n, char *out) {
    static const char H[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2]     = H[(b[i] >> 4) & 0xFu];
        out[i * 2 + 1] = H[b[i] & 0xFu];
    }
    out[n * 2] = '\0';
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int hex_to_bytes(const char *hex, uint8_t *out, size_t expected_bytes) {
    for (size_t i = 0; i < expected_bytes; i++) {
        int hi = hex_val(hex[i * 2]);
        int lo = hex_val(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

static void encode_thumb_bl(uint32_t pc_addr, uint32_t target_addr, uint8_t out[4]) {
    int32_t disp = (int32_t)(target_addr - (pc_addr + 4u));
    uint32_t u = ((uint32_t)disp) & 0x1FFFFFFu;
    uint32_t s  = (u >> 24) & 1u;
    uint32_t i1 = (u >> 23) & 1u;
    uint32_t i2 = (u >> 22) & 1u;
    uint32_t j1 = (1u - i1) ^ s;
    uint32_t j2 = (1u - i2) ^ s;
    uint32_t imm10 = (u >> 12) & 0x3FFu;
    uint32_t imm11 = (u >> 1) & 0x7FFu;
    uint16_t hw1 = (uint16_t)(0xF000u | (s << 10) | imm10);
    uint16_t hw2 = (uint16_t)(0xD000u | (j1 << 13) | (j2 << 11) | imm11);
    put_u16_le(out, hw1);
    put_u16_le(out + 2, hw2);
}

/* ---------------- Service Mode USB Transport (04DA:2370) ---------------- */

static int build_read_1k_packet(uint32_t aligned_service_addr, uint8_t out[1030]) {
    if ((aligned_service_addr & 0x3FFu) != 0u) return -1;
    memset(out, 0, 1030);
    out[0] = 0x01;
    out[1] = 0x00;
    out[2] = 0xFF;
    out[3] = 0x5C;
    put_u32_le(out + 4, aligned_service_addr);
    put_u32_le(out + 8, aligned_service_addr + 1024u);
    uint32_t sum = 0;
    for (int i = 1; i <= 1027; i++) sum += out[i];
    out[1028] = (uint8_t)(sum & 0xFFu);
    out[1029] = 0x00;
    return 0;
}

static int parse_read_1k_reply(const uint8_t rep[1030], uint8_t payload[1024], char *err, size_t err_sz) {
    if (rep[0] != 0x01 || rep[1] != 0x00 || rep[2] != 0xFF || rep[3] != 0x05) {
        snprintf(err, err_sz, "Read reply header mismatch: %02x %02x %02x %02x",
                 rep[0], rep[1], rep[2], rep[3]);
        return -1;
    }
    uint32_t sum = 0;
    for (int i = 1; i <= 1027; i++) sum += rep[i];
    if (rep[1028] != (uint8_t)(sum & 0xFFu) || rep[1029] != 0x00) {
        snprintf(err, err_sz, "Read reply checksum mismatch");
        return -1;
    }
    memcpy(payload, rep + 4, 1024);
    return 0;
}

static void build_write_hw_packet(uint32_t service_addr, uint16_t val, uint8_t out[16]) {
    memset(out, 0, 16);
    out[0] = 0x08;
    out[1] = 0x00;
    out[2] = 0xFF;
    out[3] = 0x9C;
    put_u32_le(out + 4, service_addr);
    put_u16_le(out + 8, val);
    uint32_t sum = 0;
    for (int i = 1; i <= 13; i++) sum += out[i];
    out[14] = (uint8_t)(sum & 0xFFu);
    out[15] = 0x00;
}

static int usb_exchange(gx9_usb_t *u,
                        const uint8_t *req, size_t req_len,
                        uint8_t exp_resp_type,
                        uint8_t *resp, size_t resp_len,
                        unsigned int delay_ms,
                        char *err, size_t err_sz) {
    if (gx9_usb_control_out(u, 0, err, err_sz) != 0) return -1;
    if (gx9_usb_bulk_write(u, req, req_len, err, err_sz) != 0) return -1;
    gx9_sleep_ms(delay_ms);
    if (gx9_usb_control_out(u, 1, err, err_sz) != 0) return -1;
    uint8_t type_byte = 0;
    if (gx9_usb_bulk_read(u, &type_byte, 1, err, err_sz) != 0) return -1;
    if (type_byte != exp_resp_type) {
        snprintf(err, err_sz, "Unexpected USB service reply type: 0x%02x (expected 0x%02x)",
                 type_byte, exp_resp_type);
        return -1;
    }
    if (gx9_usb_control_out(u, 1, err, err_sz) != 0) return -1;
    if (gx9_usb_bulk_read(u, resp, resp_len, err, err_sz) != 0) return -1;
    return 0;
}

static int ram_read(gx9_usb_t *u, uint32_t addr, uint8_t *out, size_t len, char *err, size_t err_sz) {
    uint32_t start = SERVICE_BASE + addr;
    uint32_t aligned = start & ~0x3FFu;
    uint32_t end = start + (uint32_t)len;
    size_t written = 0;
    uint8_t req[1030];
    uint8_t rep[1030];
    uint8_t blk[1024];

    for (uint32_t a = aligned; a < end; a += 1024u) {
        if (build_read_1k_packet(a, req) != 0) {
            snprintf(err, err_sz, "Internal alignment error at 0x%08x", a);
            return -1;
        }
        if (usb_exchange(u, req, sizeof(req), 0x01, rep, sizeof(rep), 50, err, err_sz) != 0) return -1;
        if (parse_read_1k_reply(rep, blk, err, err_sz) != 0) return -1;
        uint32_t blk_start = (a < start) ? (start - a) : 0u;
        uint32_t blk_end   = (a + 1024u > end) ? (end - a) : 1024u;
        size_t chunk = (size_t)(blk_end - blk_start);
        memcpy(out + written, blk + blk_start, chunk);
        written += chunk;
    }
    return 0;
}

static int ram_write_bytes(gx9_usb_t *u, uint32_t addr, const uint8_t *data, size_t len,
                           char *err, size_t err_sz) {
    if ((addr & 1u) != 0u || (len & 1u) != 0u) {
        snprintf(err, err_sz, "RAM write addr/len must be 2-byte aligned");
        return -1;
    }
    uint32_t base = SERVICE_BASE + addr;
    uint8_t req[16];
    uint8_t ack[16];
    size_t total_steps = len / 2;

    for (size_t i = 0; i < len; i += 2) {
        uint16_t val = (uint16_t)data[i] | ((uint16_t)data[i + 1] << 8);
        build_write_hw_packet(base + (uint32_t)i, val, req);
        if (usb_exchange(u, req, sizeof(req), 0x08, ack, sizeof(ack), 80, err, err_sz) != 0) return -1;
        if (memcmp(ack, WRITE_ACK, sizeof(WRITE_ACK)) != 0) {
            snprintf(err, err_sz, "Write ACK mismatch at 0x%08x", addr + (uint32_t)i);
            return -1;
        }
        size_t done = (i / 2) + 1;
        unsigned pct = (unsigned)((done * 100u) / total_steps);
        printf("\r    进度 / Progress: %3u%% (%zu/%zu halfwords)", pct, done, total_steps);
        fflush(stdout);
    }
    return 0;
}

/* ---------------- Local Material JSON Read/Write ---------------- */

static int save_local_material(const char *path, const uint8_t aes_key[16],
                               const uint8_t *official_pub_or_null) {
    char aes_hex[33];
    char pub_hex[129];
    bytes_to_hex(aes_key, 16, aes_hex);

    /* Preserve previously saved official_pubkey_hex if camera currently holds project key */
    pub_hex[0] = '\0';
    if (official_pub_or_null) {
        bytes_to_hex(official_pub_or_null, 64, pub_hex);
    } else {
        FILE *oldf = fopen(path, "rb");
        if (oldf) {
            char buf[2048];
            size_t n = fread(buf, 1, sizeof(buf) - 1, oldf);
            buf[n] = '\0';
            fclose(oldf);
            const char *k = strstr(buf, "\"official_pubkey_hex\"");
            if (k) {
                const char *q1 = strchr(k + 21, '"');
                if (q1) {
                    q1++;
                    const char *q2 = strchr(q1, '"');
                    if (q2 && (size_t)(q2 - q1) == 128u) {
                        memcpy(pub_hex, q1, 128);
                        pub_hex[128] = '\0';
                    }
                }
            }
        }
    }

    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f,
            "{\n"
            "  \"notice\": \"LOCAL ONLY (DO NOT COMMIT TO GIT): extracted live from your own LUMIX DC-GX9 V1.5 RAM\",\n"
            "  \"model\": \"DC-GX9 (MC282) V1.5\",\n"
            "  \"aes5_key_hex\": \"%s\",\n"
            "  \"official_pubkey_hex\": \"%s\"\n"
            "}\n",
            aes_hex, pub_hex);
    fclose(f);
    return 0;
}

static int load_official_pub_from_material(const char *path, uint8_t pub_out[64]) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char buf[2048];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    const char *k = strstr(buf, "\"official_pubkey_hex\"");
    if (!k) return -1;
    const char *q1 = strchr(k + 21, '"');
    if (!q1) return -1;
    q1++;
    const char *q2 = strchr(q1, '"');
    if (!q2 || (size_t)(q2 - q1) != 128u) return -1;
    if (hex_to_bytes(q1, pub_out, 64) != 0) return -1;
    char sha[65];
    sha256_bytes_hex(pub_out, 64, sha);
    return (strcmp(sha, SHA256_OFFICIAL_PUBKEY) == 0) ? 0 : -1;
}

/* ---------------- Offline Self-Test & CLI Help ---------------- */

static int run_self_test(void) {
    char sha[65];
    sha256_bytes_hex((const uint8_t *)"abc", 3, sha);
    if (strcmp(sha, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") != 0) {
        fprintf(stderr, "FAIL: FIPS 180-4 SHA-256 self-test mismatch: %s\n", sha);
        return 1;
    }

    uint8_t bl_v2[4];
    encode_thumb_bl(KEY_HOOK_ADDR, PERM_STUB_V2_ADDR, bl_v2);
    const uint8_t exp_v2[4] = { 0xAC, 0xF1, 0xF5, 0xF1 };
    if (memcmp(bl_v2, exp_v2, 4) != 0) {
        fprintf(stderr, "FAIL: encode_thumb_bl(0x041B5C12 -> 0x04762000) mismatch\n");
        return 1;
    }

    uint8_t r1k[1030];
    if (build_read_1k_packet(0x84622800u, r1k) != 0 || r1k[0] != 0x01 || r1k[3] != 0x5C) {
        fprintf(stderr, "FAIL: build_read_1k_packet\n");
        return 1;
    }

    uint8_t w16[16];
    build_write_hw_packet(0x84622BAAu, 0x1234u, w16);
    if (w16[0] != 0x08 || w16[3] != 0x9C || w16[8] != 0x34 || w16[9] != 0x12) {
        fprintf(stderr, "FAIL: build_write_hw_packet\n");
        return 1;
    }

    char proj_hex[129];
    bytes_to_hex(GX9_PROJECT_PUBKEY, 64, proj_hex);
    printf("[SELF-TEST PASS] Platform: %s (Zero-Panasonic-Byte Clean-Room Build)\n", gx9_platform_name());
    printf("  SHA-256(\"abc\")                = %s\n", sha);
    printf("  BL(0x%08x -> 0x%08x)  = %02x%02x%02x%02x\n",
           KEY_HOOK_ADDR, PERM_STUB_V2_ADDR, bl_v2[0], bl_v2[1], bl_v2[2], bl_v2[3]);
    printf("  Project P-256 pubkey (64 B)   = %.16s...%s\n", proj_hex, proj_hex + 112);
    return 0;
}

static void print_help(const char *prog) {
    printf("gx9-perm-tool v2.0 (%s) — Clean-Room BYOF Permanent SD-Boot Helper\n", gx9_platform_name());
    printf("Target: Panasonic LUMIX DC-GX9 / DC-GX7 Mark III Firmware V1.5 (USB 04DA:2370)\n\n");
    printf("Usage:\n");
    printf("  %s                          Extract camera material & unlock RAM pubkey @ 0x04622BAA\n", prog);
    printf("  %s --unlock                 Same as default (non-interactive)\n", prog);
    printf("  %s --check                  Read-only check of camera V1.5 pubkey & SD-loader state\n", prog);
    printf("  %s --export-material        Read-only export of local camera material JSON (zero writes)\n", prog);
    printf("  %s --restore-ram-key        Restore RAM 0x04622BAA to official pubkey from local JSON\n", prog);
    printf("  %s --material <file.json>   Custom path for local camera material JSON\n", prog);
    printf("  %s --self-test              Run offline SHA-256 & USB protocol self-test\n", prog);
    printf("  %s --help                   Show this help message\n", prog);
}

static void pause_if_interactive(int interactive) {
    if (!interactive) return;
    printf("\n按回车键退出 / Press Enter to exit...");
    fflush(stdout);
    int c;
    while ((c = getchar()) != '\n' && c != EOF) {}
}

int main(int argc, char **argv) {
    gx9_console_init();

    enum {
        MODE_UNLOCK, MODE_CHECK, MODE_EXPORT, MODE_RESTORE_RAM, MODE_SELFTEST
    } mode = MODE_UNLOCK;
    int interactive = (argc == 1);
    const char *material_path = DEFAULT_MATERIAL_FILE;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--unlock") == 0) {
            mode = MODE_UNLOCK;
        } else if (strcmp(argv[i], "--check") == 0) {
            mode = MODE_CHECK;
        } else if (strcmp(argv[i], "--export-material") == 0) {
            mode = MODE_EXPORT;
        } else if (strcmp(argv[i], "--restore-ram-key") == 0) {
            mode = MODE_RESTORE_RAM;
        } else if (strcmp(argv[i], "--material") == 0 && i + 1 < argc) {
            material_path = argv[++i];
        } else if (strcmp(argv[i], "--self-test") == 0) {
            mode = MODE_SELFTEST;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_help(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            print_help(argv[0]);
            return 1;
        }
    }

    if (mode == MODE_SELFTEST) {
        return run_self_test();
    }

    printf("================================================================\n");
    printf("  GX9 NOVA V2 永久启动助手 / Clean-Room BYOF Firmware Unlocker\n");
    printf("  Target : LUMIX DC-GX9 / DC-GX7 Mark III V1.5 (USB 04DA:2370)\n");
    printf("  Host   : %s (仅临时改写易失性内存 · 0 原厂字节打包)\n", gx9_platform_name());
    printf("================================================================\n\n");

    char err[512] = {0};
    gx9_usb_t *usb = gx9_usb_open(err, sizeof(err));
    if (!usb) {
        fprintf(stderr, "[错误 / ERROR] 无法连接相机: %s\n\n", err);
        fprintf(stderr, "请确认相机已进入工程模式并用 USB 数据线连接电脑:\n");
        fprintf(stderr, "  1. 相机电源拨至 OFF\n");
        fprintf(stderr, "  2. 同时按住 [回放 ▶] + [AF/AE LOCK] + [方向键右] 不放，拨至 ON 开机\n");
        fprintf(stderr, "  3. 插入 USB 数据线后重新运行本程序\n");
        const char *hint = gx9_driver_hint();
        if (hint && hint[0]) fprintf(stderr, "\n%s\n", hint);
        pause_if_interactive(interactive);
        return 1;
    }

    uint8_t key_blk[1024];
    uint8_t aes_key[16];
    uint8_t hook_insn[4];

    printf("[*] 正在校验机身型号与固件版本 (读取 0x04622800 / 0x047502C4 / 0x041B5C12)...\n");
    if (ram_read(usb, KEY_BLK_ADDR, key_blk, sizeof(key_blk), err, sizeof(err)) != 0 ||
        ram_read(usb, AES5_KEY_ADDR, aes_key, sizeof(aes_key), err, sizeof(err)) != 0 ||
        ram_read(usb, KEY_HOOK_ADDR, hook_insn, sizeof(hook_insn), err, sizeof(err)) != 0) {
        fprintf(stderr, "[错误 / ERROR] 读取相机内存失败: %s\n", err);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }

    char sha_surround[65], sha_pub[65], sha_aes[65], sha_hook[65];
    sha256_surround_960_hex(key_blk, sha_surround);
    sha256_bytes_hex(key_blk + PUBKEY_BLK_OFF, 64, sha_pub);
    sha256_bytes_hex(aes_key, 16, sha_aes);
    sha256_bytes_hex(hook_insn, 4, sha_hook);

    if (strcmp(sha_surround, SHA256_SURROUND_960) != 0 ||
        strcmp(sha_aes, SHA256_AES5_KEY) != 0) {
        fprintf(stderr, "\n[拒绝 / REFUSING] 机身固件内存摘要与 LUMIX DC-GX9 V1.5 不匹配！\n");
        fprintf(stderr, "  请确认相机型号确为 DC-GX9 (或 DC-GX7 Mark III) 且已升级至官方 V1.5 固件。\n");
        fprintf(stderr, "  程序未向相机写入任何字节，已安全退出。\n");
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }

    uint8_t bl_v2[4], bl_v1[4];
    encode_thumb_bl(KEY_HOOK_ADDR, PERM_STUB_V2_ADDR, bl_v2);
    encode_thumb_bl(KEY_HOOK_ADDR, PERM_STUB_V1_ADDR, bl_v1);

    int pub_is_official = (strcmp(sha_pub, SHA256_OFFICIAL_PUBKEY) == 0);
    int pub_is_project  = (memcmp(key_blk + PUBKEY_BLK_OFF, GX9_PROJECT_PUBKEY, 64) == 0);
    int hook_is_stock   = (strcmp(sha_hook, SHA256_ORIG_HOOK_4B) == 0);
    int hook_is_v2      = (memcmp(hook_insn, bl_v2, 4) == 0);
    int hook_is_v1      = (memcmp(hook_insn, bl_v1, 4) == 0);

    printf("  机身校验 (Model ) : LUMIX DC-GX9 / DC-GX7 Mark III V1.5 [VERIFIED]\n");
    printf("  0x%08x (Pubkey) : %s\n", PUBKEY_ADDR,
           pub_is_official ? "OFFICIAL_PANASONIC (官方原厂公钥)" :
           (pub_is_project ? "CUSTOM_PROJECT_KEY (项目自定义公钥·已就绪)" : "UNKNOWN_KEY"));
    printf("  0x%08x (Loader) : %s\n", KEY_HOOK_ADDR,
           hook_is_stock ? "STOCK (原厂未安装永久启动)" :
           (hook_is_v2   ? "SD_LOADER_V2_INSTALLED (已安装永久 SD 启动 V2 @ 0x04762000)" :
           (hook_is_v1   ? "SD_LOADER_V1_LEGACY (旧版 0x04760000，建议刷入 V2)" : "OTHER")));

    if (mode == MODE_CHECK) {
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return (pub_is_official || pub_is_project) ? 0 : 2;
    }

    if (mode == MODE_EXPORT || mode == MODE_UNLOCK) {
        const uint8_t *off_pub_ptr = pub_is_official ? (key_blk + PUBKEY_BLK_OFF) : NULL;
        if (save_local_material(material_path, aes_key, off_pub_ptr) != 0) {
            fprintf(stderr, "\n[错误 / ERROR] 无法在本地保存机身密钥材料文件: %s\n", material_path);
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 2;
        }
        printf("  本地材料 (Local ) : 已导出至 %s (仅留存本机用于构建固件包)\n", material_path);
        if (mode == MODE_EXPORT) {
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 0;
        }
    }

    if (mode == MODE_UNLOCK) {
        if (pub_is_project) {
            printf("\n[✓] 相机 RAM 0x%08x 已经是项目自定义公钥，无需重复写入！\n", PUBKEY_ADDR);
            printf(">>> 下一步：运行 python3 build_gx9_firmware.py 生成固件包，保持相机不断电拔掉 USB，插卡按回放 [▶] 升级。\n");
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 0;
        }
        if (!pub_is_official) {
            fprintf(stderr, "\n[拒绝 / REFUSING] 0x%08x 处公钥既非官方公钥亦非项目公钥，拒绝写入！\n", PUBKEY_ADDR);
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 2;
        }

        printf("\n[1/2] 临时写入 64 字节项目 P-256 公钥至 RAM 0x%08x (断电自动复原)...\n", PUBKEY_ADDR);
        uint8_t verify_blk[1024];
        char verify_surround[65];
        if (ram_write_bytes(usb, PUBKEY_ADDR, GX9_PROJECT_PUBKEY, 64, err, sizeof(err)) != 0 ||
            ram_read(usb, KEY_BLK_ADDR, verify_blk, sizeof(verify_blk), err, sizeof(err)) != 0) {
            fprintf(stderr, "\n[错误 / ERROR] 公钥写入或回读失败: %s\n", err);
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 2;
        }
        sha256_surround_960_hex(verify_blk, verify_surround);
        if (strcmp(verify_surround, SHA256_SURROUND_960) != 0 ||
            memcmp(verify_blk + PUBKEY_BLK_OFF, GX9_PROJECT_PUBKEY, 64) != 0) {
            fprintf(stderr, "\n[错误 / ERROR] 1 KiB 全块回读摘要不一致！请直接关机断电复原。\n");
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 2;
        }

        printf("\n\n[2/2] 成功 / SUCCESS! 1 KiB 全块回读校验 100%% 通过（周围 960 字节零改动）！\n");
        printf(">>> 请保持相机【开机不断电】，拔掉 USB 数据线：\n");
        printf("    1. 用 python3 build_gx9_firmware.py 基于你下载的官方 GX9__V15.bin 生成重签升级包\n");
        printf("    2. 将生成的 out/step2_loader/GX9__V15.bin (或先刷 step1_key) 拷入空的 SD 卡根目录\n");
        printf("    3. 插入相机按回放键 [▶]，选择「是」完成固件升级（请务必使用满电电池）\n");
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 0;
    }

    /* MODE_RESTORE_RAM */
    if (pub_is_official) {
        printf("\n[✓] 相机 RAM 0x%08x 已是松下官方原厂公钥，无需恢复。\n", PUBKEY_ADDR);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 0;
    }
    uint8_t saved_official_pub[64];
    if (load_official_pub_from_material(material_path, saved_official_pub) != 0) {
        fprintf(stderr, "\n[错误 / ERROR] 无法从 %s 读取官方公钥备份（提示：直接关机拔电池即可自动复原 RAM 公钥）。\n",
                material_path);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }
    printf("\n[1/2] 正在从本地备份恢复 64 字节官方公钥至 RAM 0x%08x...\n", PUBKEY_ADDR);
    uint8_t restored_blk[1024];
    char sha_full[65];
    if (ram_write_bytes(usb, PUBKEY_ADDR, saved_official_pub, 64, err, sizeof(err)) != 0 ||
        ram_read(usb, KEY_BLK_ADDR, restored_blk, sizeof(restored_blk), err, sizeof(err)) != 0) {
        fprintf(stderr, "\n[错误 / ERROR] 写入或回读失败: %s\n", err);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }
    sha256_bytes_hex(restored_blk, 1024, sha_full);
    if (strcmp(sha_full, SHA256_OFFICIAL_KEY_BLK) != 0) {
        fprintf(stderr, "\n[错误 / ERROR] 1 KiB 官方块 SHA-256 校验失败: %s\n", sha_full);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }
    printf("\n\n[2/2] 成功 / SUCCESS! RAM 0x%08x 已 100%% 恢复为官方原厂状态。\n", PUBKEY_ADDR);
    gx9_usb_close(usb);
    pause_if_interactive(interactive);
    return 0;
}
