/*
 * gx9_nova_loader — Standalone zero-dependency pure-RAM NOVA injector
 * for Panasonic LUMIX DC-GX9 (DC-GX7 Mark III), Firmware V1.5 (USB 04DA:2370).
 *
 * Implements the exact same byte-for-byte Service Mode USB protocol as
 * Android GX9_NOVA_Loader.apk and tools/gx9_ram_inject.py:
 *   - 0-Hz cold touchscreen entry (0x03F6D3E8) tear-free injection
 *   - Full byte-for-byte readback verification on every write
 *   - 100% volatile RAM only — NEVER touches NAND Flash or calibration data
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gx9_usb.h"
#include "gx9_payloads.h"

#define SERVICE_BASE    0x80000000u
#define COLD_HOOK_ADDR  0x03F6D3E8u
#define KEY_HOOK_ADDR   0x041B5C12u
#define STUB_ADDR       0x04760000u
#define PERM_STUB_ADDR  0x04762000u
#define COLD_BOOT_ADDR  0x04760E00u
#define STUB_STAT_ADDR  0x047601F0u
#define MBOX_IO_ADDR    0x11518000u

static const uint8_t COLD_ORIG_INSN[4] = { 0x12, 0xF3, 0x5F, 0xFD };
static const uint8_t KEY_ORIG_INSN[4]  = { 0xFF, 0xF7, 0x48, 0xFE };
/* 8-byte Thumb-2 veneer @ 0x04760000 -> 0x04762001 so cold_boot.bin never collides with 0x04760200 veneers */
static const uint8_t STUB_JUMP_V2[8]   = { 0xDF, 0xF8, 0x00, 0xF0, 0x01, 0x20, 0x76, 0x04 };
static const uint8_t WRITE_ACK[16]     = {
    0x08, 0x00, 0xFF, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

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

static uint32_t get_u32_le(const uint8_t *p) {
    return ((uint32_t)p[0])
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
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
        snprintf(err, err_sz, "Read reply checksum mismatch (got %02x/%02x, exp %02x/00)",
                 rep[1028], rep[1029], (unsigned)(sum & 0xFFu));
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
        if (usb_exchange(u, req, sizeof(req), 0x01, rep, sizeof(rep), 50, err, err_sz) != 0) {
            return -1;
        }
        if (parse_read_1k_reply(rep, blk, err, err_sz) != 0) {
            return -1;
        }
        uint32_t blk_start = (a < start) ? (start - a) : 0u;
        uint32_t blk_end   = (a + 1024u > end) ? (end - a) : 1024u;
        size_t chunk = (size_t)(blk_end - blk_start);
        memcpy(out + written, blk + blk_start, chunk);
        written += chunk;
    }
    return 0;
}

static int ram_write_bytes(gx9_usb_t *u, uint32_t addr, const uint8_t *data, size_t len,
                           size_t step_offset, size_t total_steps, char *err, size_t err_sz) {
    if ((addr & 1u) != 0u || (len & 1u) != 0u) {
        snprintf(err, err_sz, "RAM write addr/len must be 2-byte aligned");
        return -1;
    }
    uint32_t base = SERVICE_BASE + addr;
    uint8_t req[16];
    uint8_t ack[16];

    for (size_t i = 0; i < len; i += 2) {
        uint16_t val = (uint16_t)data[i] | ((uint16_t)data[i + 1] << 8);
        build_write_hw_packet(base + (uint32_t)i, val, req);
        if (usb_exchange(u, req, sizeof(req), 0x08, ack, sizeof(ack), 80, err, err_sz) != 0) {
            return -1;
        }
        if (memcmp(ack, WRITE_ACK, sizeof(WRITE_ACK)) != 0) {
            snprintf(err, err_sz, "Write ACK mismatch at 0x%08x", addr + (uint32_t)i);
            return -1;
        }
        size_t done = step_offset + (i / 2) + 1;
        if (total_steps > 0 && (done == total_steps || (done % 16) == 0 || done == 1)) {
            unsigned pct = (unsigned)((done * 100u) / total_steps);
            printf("\r    进度 / Progress: %3u%% (%zu/%zu words)", pct, done, total_steps);
            fflush(stdout);
        }
    }
    return 0;
}

static void print_hex(const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) printf("%02x", b[i]);
}

static int is_all_ff(const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (b[i] != 0xFF) return 0;
    }
    return 1;
}

static int run_self_test(void) {
    uint8_t bl[4];
    encode_thumb_bl(COLD_HOOK_ADDR, COLD_BOOT_ADDR, bl);
    /* Verify against Python encode_thumb_bl(0x03F6D3E8, 0x04760E00) */
    const uint8_t exp_bl[4] = { 0xF3, 0xF3, 0x0A, 0xF5 };
    if (memcmp(bl, exp_bl, 4) != 0) {
        fprintf(stderr, "FAIL: encode_thumb_bl mismatch: got ");
        for (int i = 0; i < 4; i++) fprintf(stderr, "%02x", bl[i]);
        fprintf(stderr, " expected f3f30af5\n");
        return 1;
    }

    uint8_t r1k[1030];
    if (build_read_1k_packet(0x84760000u, r1k) != 0) {
        fprintf(stderr, "FAIL: build_read_1k_packet\n");
        return 1;
    }
    if (r1k[0] != 0x01 || r1k[3] != 0x5C || r1k[1029] != 0x00) {
        fprintf(stderr, "FAIL: read1k header/tail\n");
        return 1;
    }
    /* Construct valid read reply and verify parse_read_1k_reply */
    uint8_t rep[1030];
    memset(rep, 0, sizeof(rep));
    rep[0] = 0x01; rep[1] = 0x00; rep[2] = 0xFF; rep[3] = 0x05;
    rep[4] = 0xDE; rep[5] = 0xAD; rep[6] = 0xBE; rep[7] = 0xEF;
    uint32_t sum = 0;
    for (int i = 1; i <= 1027; i++) sum += rep[i];
    rep[1028] = (uint8_t)(sum & 0xFFu);
    uint8_t out_blk[1024];
    char err[128];
    if (parse_read_1k_reply(rep, out_blk, err, sizeof(err)) != 0 ||
        out_blk[0] != 0xDE || out_blk[3] != 0xEF) {
        fprintf(stderr, "FAIL: parse_read_1k_reply: %s\n", err);
        return 1;
    }

    uint8_t w16[16];
    build_write_hw_packet(0x84760000u, 0x1234u, w16);
    uint32_t wsum = 0;
    for (int i = 1; i <= 13; i++) wsum += w16[i];
    if (w16[0] != 0x08 || w16[3] != 0x9C || w16[8] != 0x34 || w16[9] != 0x12 ||
        w16[14] != (uint8_t)(wsum & 0xFFu) || w16[15] != 0x00) {
        fprintf(stderr, "FAIL: build_write_hw_packet\n");
        return 1;
    }

    if (GX9_LOADER_STUB_LEN < 128 || (GX9_LOADER_STUB_LEN & 1u) != 0u ||
        GX9_COLD_BOOT_LEN < 64 || (GX9_COLD_BOOT_LEN & 1u) != 0u ||
        GX9_STOCK_KEY_BLK_LEN != 1024u || GX9_CUSTOM_PUBKEY_LEN != 64u ||
        GX9_PUBKEY_BLK_ADDR + GX9_PUBKEY_BLK_OFF != GX9_PUBKEY_ADDR) {
        fprintf(stderr, "FAIL: invalid embedded payload sizes (%zu, %zu, %zu, %zu)\n",
                (size_t)GX9_LOADER_STUB_LEN, (size_t)GX9_COLD_BOOT_LEN,
                (size_t)GX9_STOCK_KEY_BLK_LEN, (size_t)GX9_CUSTOM_PUBKEY_LEN);
        return 1;
    }

    printf("[SELF-TEST PASS] Platform: %s\n", gx9_platform_name());
    printf("  BL(0x%08x -> 0x%08x) = ", COLD_HOOK_ADDR, COLD_BOOT_ADDR);
    print_hex(bl, 4);
    printf("\n  Embedded loader_stub.bin : %zu bytes\n", (size_t)GX9_LOADER_STUB_LEN);
    printf("  Embedded cold_boot.bin   : %zu bytes\n", (size_t)GX9_COLD_BOOT_LEN);
    printf("  Embedded stock key blk   : %zu bytes @ 0x%08x (pubkey @ 0x%08x)\n",
           (size_t)GX9_STOCK_KEY_BLK_LEN, GX9_PUBKEY_BLK_ADDR, GX9_PUBKEY_ADDR);
    printf("  Embedded custom pubkey   : ");
    print_hex(GX9_CUSTOM_PUBKEY, 8);
    printf("...");
    print_hex(GX9_CUSTOM_PUBKEY + 56, 8);
    printf(" (%zu bytes)\n", (size_t)GX9_CUSTOM_PUBKEY_LEN);
    return 0;
}

static void print_help(const char *prog) {
    printf("gx9-nova-loader v1.2 (%s, V2 @ 0x04762000)\n", gx9_platform_name());
    printf("Pure-RAM tear-free NOVA injector & firmware pubkey tool for LUMIX DC-GX9 V1.5 (USB 04DA:2370)\n\n");
    printf("Usage:\n");
    printf("  %s                   Auto-inject NOVA into RAM (default when double-clicked)\n", prog);
    printf("  %s --inject          Pure-RAM tear-free inject (no interactive pause)\n", prog);
    printf("  %s --check           Read-only check of GX9 V1.5 RAM hooks & payloads\n", prog);
    printf("  %s --status          Read live NOVA mailboxes & hook counters\n", prog);
    printf("  %s --check-pubkey    Read-only check of ECDSA P-256 pubkey @ 0x04622BAA\n", prog);
    printf("  %s --unlock-pubkey   Patch RAM 0x04622BAA to custom P-256 pubkey (for step1_key flash)\n", prog);
    printf("  %s --restore-pubkey  Restore RAM 0x04622BAA back to official Panasonic P-256 pubkey\n", prog);
    printf("  %s --self-test       Verify protocol packets & embedded payloads offline\n", prog);
    printf("  %s --help            Show this help message\n", prog);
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
        MODE_INJECT, MODE_CHECK, MODE_STATUS, MODE_SELFTEST,
        MODE_CHECK_PUBKEY, MODE_UNLOCK_PUBKEY, MODE_RESTORE_PUBKEY
    } mode = MODE_INJECT;
    int interactive = (argc == 1);

    if (argc > 1) {
        if (strcmp(argv[1], "--inject") == 0) {
            mode = MODE_INJECT;
        } else if (strcmp(argv[1], "--check") == 0) {
            mode = MODE_CHECK;
        } else if (strcmp(argv[1], "--status") == 0) {
            mode = MODE_STATUS;
        } else if (strcmp(argv[1], "--check-pubkey") == 0) {
            mode = MODE_CHECK_PUBKEY;
        } else if (strcmp(argv[1], "--unlock-pubkey") == 0) {
            mode = MODE_UNLOCK_PUBKEY;
        } else if (strcmp(argv[1], "--restore-pubkey") == 0) {
            mode = MODE_RESTORE_PUBKEY;
        } else if (strcmp(argv[1], "--self-test") == 0) {
            mode = MODE_SELFTEST;
        } else if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
            print_help(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[1]);
            print_help(argv[0]);
            return 1;
        }
    }

    if (mode == MODE_SELFTEST) {
        return run_self_test();
    }

    printf("============================================================\n");
    printf("  gx9-nova v1.2 纯内存引导器 / Pure-RAM NOVA Loader v1.2 (V2)\n");
    printf("  Target : LUMIX DC-GX9 (DC-GX7 Mark III) V1.5 (04DA:2370)\n");
    printf("  Host   : %s (100%% RAM-only · V2 @ 0x04762000 隔离引导)\n", gx9_platform_name());
    printf("============================================================\n\n");

    char err[512] = {0};
    gx9_usb_t *usb = gx9_usb_open(err, sizeof(err));
    if (!usb) {
        fprintf(stderr, "[错误 / ERROR] 无法连接相机: %s\n\n", err);
        fprintf(stderr, "请确认相机已进入工程模式并用 USB 数据线连接电脑:\n");
        fprintf(stderr, "  1. 相机电源拨至 OFF\n");
        fprintf(stderr, "  2. 同时按住 [回放 ▶] + [AF/AE LOCK] + [方向键右] 不放，拨至 ON 开机\n");
        fprintf(stderr, "  3. 插入 USB 数据线后重新运行本程序\n");
        const char *hint = gx9_driver_hint();
        if (hint && hint[0]) {
            fprintf(stderr, "\n%s\n", hint);
        }
        pause_if_interactive(interactive);
        return 1;
    }

    int rc = 0;

    if (mode == MODE_STATUS) {
        uint8_t io_raw[80];
        uint8_t exc_raw[16];
        uint8_t v2_raw[1024];
        if (ram_read(usb, MBOX_IO_ADDR, io_raw, sizeof(io_raw), err, sizeof(err)) != 0 ||
            ram_read(usb, STUB_STAT_ADDR, exc_raw, sizeof(exc_raw), err, sizeof(err)) != 0 ||
            ram_read(usb, PERM_STUB_ADDR, v2_raw, sizeof(v2_raw), err, sizeof(err)) != 0) {
            fprintf(stderr, "[ERROR] RAM read failed: %s\n", err);
            rc = 2;
        } else {
            uint32_t io[20], exc[4];
            for (int i = 0; i < 20; i++) io[i] = get_u32_le(io_raw + i * 4);
            for (int i = 0; i < 4; i++)  exc[i] = get_u32_le(exc_raw + i * 4);
            printf("NTCH magic=0x%08x nova_osd_pa=0x%08x nova_hud_pa=0x%08x\n", io[0], io[5], io[6]);
            printf("AVIO hook: calls=%u last_fb=0x%08x plane=%u\n", io[10], io[11], io[12]);
            printf("ISP  hook: calls=%u last_img=0x%08x types=0x%x\n", io[13], io[14], io[15]);
            printf("TP   hook: total=%u intercepted=%u last=0x%08x\n", io[16], io[17], io[18]);
            printf("GX9EXC   : 0x%08x\n", exc[3]);
            for (size_t off = 0; off + 32 <= sizeof(v2_raw); off += 4) {
                if (get_u32_le(v2_raw + off) == 0x54534C47u) {
                    int32_t  gst  = (int32_t)get_u32_le(v2_raw + off + 4);
                    uint32_t gtck = get_u32_le(v2_raw + off + 8);
                    int32_t  gerr = (int32_t)get_u32_le(v2_raw + off + 16);
                    uint32_t gsz  = get_u32_le(v2_raw + off + 20);
                    printf("GLST (V2): state=%d ticks=%u last_err=%d file_size=%u\n", gst, gtck, gerr, gsz);
                    break;
                }
            }
        }
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return rc;
    }

    if (mode == MODE_CHECK_PUBKEY || mode == MODE_UNLOCK_PUBKEY || mode == MODE_RESTORE_PUBKEY) {
        uint8_t blk[1024];
        uint8_t key_cur_insn[4];
        uint8_t expected_custom_blk[1024];
        uint8_t perm_bl_v2[4];
        uint8_t perm_bl_v1[4];
        memcpy(expected_custom_blk, GX9_STOCK_KEY_BLK, 1024);
        memcpy(expected_custom_blk + GX9_PUBKEY_BLK_OFF, GX9_CUSTOM_PUBKEY, 64);
        encode_thumb_bl(KEY_HOOK_ADDR, PERM_STUB_ADDR, perm_bl_v2);
        encode_thumb_bl(KEY_HOOK_ADDR, STUB_ADDR, perm_bl_v1);

        printf("[*] 正在读取 GX9 V1.5 固件验签公钥块 (0x%08x, 1 KiB)...\n", GX9_PUBKEY_BLK_ADDR);
        if (ram_read(usb, GX9_PUBKEY_BLK_ADDR, blk, 1024, err, sizeof(err)) != 0 ||
            ram_read(usb, KEY_HOOK_ADDR, key_cur_insn, 4, err, sizeof(err)) != 0) {
            fprintf(stderr, "[错误 / ERROR] 读取内存失败: %s\n", err);
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 2;
        }

        int is_official  = (memcmp(blk, GX9_STOCK_KEY_BLK, 1024) == 0);
        int is_custom    = (memcmp(blk, expected_custom_blk, 1024) == 0);
        int hook_stock   = (memcmp(key_cur_insn, KEY_ORIG_INSN, 4) == 0);
        int hook_perm_v2 = (memcmp(key_cur_insn, perm_bl_v2, 4) == 0);
        int hook_perm_v1 = (memcmp(key_cur_insn, perm_bl_v1, 4) == 0);

        printf("  0x%08x (pubkey) : %s\n", GX9_PUBKEY_ADDR,
               is_official ? "OFFICIAL_PANASONIC (官方原厂公钥)" :
               (is_custom  ? "CUSTOM_PROJECT_KEY (自定义项目公钥·已就绪)" : "MISMATCH (未知数据)"));
        printf("  0x%08x (hook  ) : %s\n", KEY_HOOK_ADDR,
               hook_stock   ? "STOCK (原厂未安装永久启动)" :
               (hook_perm_v2 ? "SD_LOADER_V2_INSTALLED (已安装永久 SD 启动 V2 @ 0x04762000)" :
               (hook_perm_v1 ? "SD_LOADER_V1_LEGACY (旧版 0x04760000，建议升级 V2)" : "OTHER")));

        if (mode == MODE_CHECK_PUBKEY) {
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return (is_official || is_custom) ? 0 : 2;
        }

        if (mode == MODE_UNLOCK_PUBKEY) {
            if (is_custom) {
                printf("\n[✓] 自定义项目公钥已经就绪，无需重复写入！\n");
                printf(">>> 保持相机开机不断电 -> 拔掉 USB 线 -> 插入含 step1_key/GX9__V15.bin 的 SD 卡 -> 按回放键 [▶] 点「是」刷入。\n");
                gx9_usb_close(usb);
                pause_if_interactive(interactive);
                return 0;
            }
            if (!is_official) {
                fprintf(stderr, "\n[拒绝 / REFUSING] 0x%08x 处 1 KiB 块与原厂 GX9 V1.5 不完全匹配，拒绝写入！\n",
                        GX9_PUBKEY_BLK_ADDR);
                gx9_usb_close(usb);
                pause_if_interactive(interactive);
                return 2;
            }
            printf("\n[1/2] 写入 64 字节自定义 P-256 公钥至 RAM 0x%08x (仅内存，断电复原)...\n", GX9_PUBKEY_ADDR);
            if (ram_write_bytes(usb, GX9_PUBKEY_ADDR, GX9_CUSTOM_PUBKEY, 64, 0, 32, err, sizeof(err)) != 0 ||
                ram_read(usb, GX9_PUBKEY_BLK_ADDR, blk, 1024, err, sizeof(err)) != 0 ||
                memcmp(blk, expected_custom_blk, 1024) != 0) {
                fprintf(stderr, "\n[错误 / ERROR] 公钥写入或 1 KiB 全块回读校验失败: %s\n", err);
                gx9_usb_close(usb);
                pause_if_interactive(interactive);
                return 2;
            }
            printf("\n\n[2/2] 成功 / SUCCESS! 1 KiB 全块回读校验 100%% 一致（周围 960 字节零改动）！\n");
            printf(">>> 请保持相机开机不断电，拔掉 USB 数据线：\n");
            printf("    1. 将 step1_key/GX9__V15.bin 放入 SD 卡根目录插入相机\n");
            printf("    2. 按回放键 [▶]，选择「是」开始版本升级，等待自动完成\n");
            printf("    3. 完成后再放入 step2_loader/GX9__V15.bin 按回放键 [▶] 刷入永久 SD 启动\n");
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 0;
        }

        /* MODE_RESTORE_PUBKEY */
        if (is_official) {
            printf("\n[✓] RAM 0x%08x 已是松下官方原厂公钥，无需恢复。\n", GX9_PUBKEY_ADDR);
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 0;
        }
        if (!is_custom) {
            fprintf(stderr, "\n[拒绝 / REFUSING] 0x%08x 处 1 KiB 块与自定义公钥状态不匹配，拒绝写入！\n",
                    GX9_PUBKEY_BLK_ADDR);
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 2;
        }
        printf("\n[1/2] 恢复 64 字节松下官方公钥至 RAM 0x%08x...\n", GX9_PUBKEY_ADDR);
        if (ram_write_bytes(usb, GX9_PUBKEY_ADDR, GX9_STOCK_KEY_BLK + GX9_PUBKEY_BLK_OFF, 64,
                            0, 32, err, sizeof(err)) != 0 ||
            ram_read(usb, GX9_PUBKEY_BLK_ADDR, blk, 1024, err, sizeof(err)) != 0 ||
            memcmp(blk, GX9_STOCK_KEY_BLK, 1024) != 0) {
            fprintf(stderr, "\n[错误 / ERROR] 恢复官方公钥或回读校验失败: %s\n", err);
            gx9_usb_close(usb);
            pause_if_interactive(interactive);
            return 2;
        }
        printf("\n\n[2/2] 成功 / SUCCESS! RAM 0x%08x 已 100%% 恢复为松下官方公钥。\n", GX9_PUBKEY_ADDR);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 0;
    }

    uint8_t cold_bl[4], perm_bl_v2_chk[4];
    encode_thumb_bl(COLD_HOOK_ADDR, COLD_BOOT_ADDR, cold_bl);
    encode_thumb_bl(KEY_HOOK_ADDR, PERM_STUB_ADDR, perm_bl_v2_chk);

    uint8_t key_cur[4], cold_cur[4], jmp_cur[8];
    uint8_t stub_cur[GX9_LOADER_STUB_LEN];
    uint8_t cbt_cur[GX9_COLD_BOOT_LEN];

    printf("[*] 正在读取 GX9 V1.5 内存状态 / Checking GX9 V1.5 RAM...\n");
    if (ram_read(usb, KEY_HOOK_ADDR, key_cur, 4, err, sizeof(err)) != 0 ||
        ram_read(usb, COLD_HOOK_ADDR, cold_cur, 4, err, sizeof(err)) != 0 ||
        ram_read(usb, STUB_ADDR, jmp_cur, 8, err, sizeof(err)) != 0 ||
        ram_read(usb, PERM_STUB_ADDR, stub_cur, GX9_LOADER_STUB_LEN, err, sizeof(err)) != 0 ||
        ram_read(usb, COLD_BOOT_ADDR, cbt_cur, GX9_COLD_BOOT_LEN, err, sizeof(err)) != 0) {
        fprintf(stderr, "[错误 / ERROR] 读取内存失败: %s\n", err);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }

    printf("  0x%08x (key ) : ", KEY_HOOK_ADDR);
    if (memcmp(key_cur, KEY_ORIG_INSN, 4) == 0) printf("ORIG\n");
    else { print_hex(key_cur, 4); printf("\n"); }

    printf("  0x%08x (cold) : ", COLD_HOOK_ADDR);
    if (memcmp(cold_cur, COLD_ORIG_INSN, 4) == 0) printf("ORIG\n");
    else if (memcmp(cold_cur, cold_bl, 4) == 0) printf("ARMED\n");
    else { print_hex(cold_cur, 4); printf("\n"); }

    printf("  0x%08x (  8B) : %s\n", STUB_ADDR,
           is_all_ff(jmp_cur, 8) ? "EMPTY(0xFF)" :
           (memcmp(jmp_cur, STUB_JUMP_V2, 8) == 0 ? "V2_TRAMPOLINE" : "OTHER"));

    printf("  0x%08x (%4zuB) : %s\n", PERM_STUB_ADDR, (size_t)GX9_LOADER_STUB_LEN,
           is_all_ff(stub_cur, GX9_LOADER_STUB_LEN) ? "EMPTY(0xFF)" :
           (memcmp(stub_cur, GX9_LOADER_STUB, GX9_LOADER_STUB_LEN) == 0 ? "LOADED (V2)" : "OTHER"));

    printf("  0x%08x (%3zuB) : %s\n\n", COLD_BOOT_ADDR, (size_t)GX9_COLD_BOOT_LEN,
           is_all_ff(cbt_cur, GX9_COLD_BOOT_LEN) ? "EMPTY(0xFF)" :
           (memcmp(cbt_cur, GX9_COLD_BOOT, GX9_COLD_BOOT_LEN) == 0 ? "LOADED" : "OTHER"));

    if (mode == MODE_CHECK) {
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 0;
    }

    /* MODE_INJECT */
    if (memcmp(cold_cur, cold_bl, 4) == 0 &&
        memcmp(jmp_cur, STUB_JUMP_V2, 8) == 0 &&
        memcmp(stub_cur, GX9_LOADER_STUB, GX9_LOADER_STUB_LEN) == 0 &&
        memcmp(cbt_cur, GX9_COLD_BOOT, GX9_COLD_BOOT_LEN) == 0) {
        printf("[✓] NOVA 引导程序已经就绪！无需重复写入。\n");
        printf(">>> 请拔掉 USB 线，在相机屏幕上轻点一下即可启动 NOVA！\n");
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 0;
    }

    if (memcmp(key_cur, perm_bl_v2_chk, 4) == 0) {
        printf("[✓] 相机已刷入永久 SD 启动固件 (V2 @ 0x04762000)，无需再通过电脑注入内存！\n");
        printf(">>> 直接拔掉 USB 线，将 NOVA 文件放入 SD 卡开机即可自动加载。\n");
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 0;
    }

    if (memcmp(key_cur, KEY_ORIG_INSN, 4) != 0 || memcmp(cold_cur, COLD_ORIG_INSN, 4) != 0) {
        fprintf(stderr, "[拒绝 / REFUSING] 目标内存指令与原厂 GX9 V1.5 不匹配！\n");
        fprintf(stderr, "  如果之前已经加载过 NOVA，请先关机并抠出电池 2~3 秒清空内存后再试。\n");
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }

    size_t total_steps = (GX9_LOADER_STUB_LEN / 2) + 4 + (GX9_COLD_BOOT_LEN / 2) + 2;
    size_t step_off = 0;

    printf("[1/4] 写入 loader_stub_perm.bin (%zu B -> 0x%08x + 8B 跳板 -> 0x%08x)...\n",
           (size_t)GX9_LOADER_STUB_LEN, PERM_STUB_ADDR, STUB_ADDR);
    if (ram_write_bytes(usb, PERM_STUB_ADDR, GX9_LOADER_STUB, GX9_LOADER_STUB_LEN,
                        step_off, total_steps, err, sizeof(err)) != 0 ||
        ram_write_bytes(usb, STUB_ADDR, STUB_JUMP_V2, 8,
                        step_off + (GX9_LOADER_STUB_LEN / 2), total_steps, err, sizeof(err)) != 0 ||
        ram_read(usb, PERM_STUB_ADDR, stub_cur, GX9_LOADER_STUB_LEN, err, sizeof(err)) != 0 ||
        ram_read(usb, STUB_ADDR, jmp_cur, 8, err, sizeof(err)) != 0 ||
        memcmp(stub_cur, GX9_LOADER_STUB, GX9_LOADER_STUB_LEN) != 0 ||
        memcmp(jmp_cur, STUB_JUMP_V2, 8) != 0) {
        fprintf(stderr, "\n[错误 / ERROR] loader_stub 写入或回读校验失败: %s\n", err);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }
    step_off += (GX9_LOADER_STUB_LEN / 2) + 4;

    printf("\n[2/4] 写入 cold_boot.bin (%zu B -> 0x%08x)...\n",
           (size_t)GX9_COLD_BOOT_LEN, COLD_BOOT_ADDR);
    if (ram_write_bytes(usb, COLD_BOOT_ADDR, GX9_COLD_BOOT, GX9_COLD_BOOT_LEN,
                        step_off, total_steps, err, sizeof(err)) != 0 ||
        ram_read(usb, COLD_BOOT_ADDR, cbt_cur, GX9_COLD_BOOT_LEN, err, sizeof(err)) != 0 ||
        memcmp(cbt_cur, GX9_COLD_BOOT, GX9_COLD_BOOT_LEN) != 0) {
        fprintf(stderr, "\n[错误 / ERROR] cold_boot 写入或回读校验失败: %s\n", err);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }
    step_off += GX9_COLD_BOOT_LEN / 2;

    printf("\n[3/4] 挂接 0-Hz 冷触发入口 0x%08x (", COLD_HOOK_ADDR);
    print_hex(cold_bl, 4);
    printf(")...\n");
    if (ram_write_bytes(usb, COLD_HOOK_ADDR, cold_bl, 4,
                        step_off, total_steps, err, sizeof(err)) != 0 ||
        ram_read(usb, COLD_HOOK_ADDR, cold_cur, 4, err, sizeof(err)) != 0 ||
        memcmp(cold_cur, cold_bl, 4) != 0) {
        fprintf(stderr, "\n[错误 / ERROR] 冷触发入口写入或回读校验失败: %s\n", err);
        gx9_usb_close(usb);
        pause_if_interactive(interactive);
        return 2;
    }

    printf("\n\n[4/4] 成功 / SUCCESS! 纯内存 V2 无撕裂注入完成（绝未触碰机身闪存）\n");
    printf(">>> 现在可以拔掉 USB 线，在标准取景画面轻点一下触摸屏并保持静止约 2 秒即可启动 NOVA！\n");
    printf(">>> (若使用 V1.0.2A 融合菜单版，等待约 2 秒后按 MENU 键即可在左侧第 6 个图标进入 NOVA)\n");
    printf(">>> 只要不拔出电池，日常开关机 NOVA 都会自动保留。\n");

    gx9_usb_close(usb);
    pause_if_interactive(interactive);
    return 0;
}
