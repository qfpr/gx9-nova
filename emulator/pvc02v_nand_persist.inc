/*
 * Panasonic LUMIX DC-GX9 (pvc02v) NAND read/program/erase & persistence hooks.
 * Included directly inside vcam/pvc02v.c after struct PVC02VState.
 */

static void pvc02v_trigger_soft_poweroff(PVC02VState *s);
static void pvc02v_nvram_save(PVC02VState *s);

/* Flush the writable NAND image mapping back to the host file. */
static void pvc02v_flash_sync(PVC02VState *s)
{
    if (s->flash_is_mmap && !s->flash_ro && s->flash_img) {
#ifdef _WIN32
        FlushViewOfFile(s->flash_img, (SIZE_T)s->flash_len);
#else
        msync(s->flash_img, s->flash_len, MS_SYNC);
#endif
    }
}

static uint32_t pvc02v_nand_qoff(uint32_t q)
{
    static const uint32_t off[4] = { 0, 520, 1040, 1560 };
    return q < 4 ? off[q] : PVC02V_NAND_PAGE_SIZE;
}

static void pvc02v_nand_fifo_clear(PVC02VState *s)
{
    s->nand_fifo_head = 0;
    s->nand_fifo_tail = 0;
    s->nand_fifo_count = 0;
    s->nand_blk_active = false;
    s->nand_meta_active = false;
    s->nand_meta_pos = 0;
    s->nand_blk_pos = 0;
    s->nand_stream_active = false;
    s->nand_stream_pos = 0;
}

static void pvc02v_nand_fifo_push(PVC02VState *s, uint32_t off)
{
    if (s->nand_fifo_count >= 64) {
        return;
    }
    s->nand_fifo[s->nand_fifo_tail] = off;
    s->nand_fifo_tail = (s->nand_fifo_tail + 1) % 64;
    s->nand_fifo_count++;
}

static inline bool pvc02v_nand_chip0_selected(const PVC02VState *s)
{
    /* +0x0E bits 15..8 are active-LOW chip selects (0x03FB16E6):
     * bit 8 (nand_regs[0x0f] & 1) == 0 selects chip 0 (default at reset=0). */
    return (s->nand_regs[0x0f] & 0x01u) == 0;
}

static void pvc02v_nand_erase_block(PVC02VState *s)
{
    uint32_t base_page;
    uint32_t p;

    if (!pvc02v_nand_chip0_selected(s) ||
        (s->nand_regs[0x0e] & 0x02u) == 0 || s->flash_img == NULL) {
        return;
    }

    base_page = s->nand_addr & ~63u;
    if (s->nand_trace) {
        fprintf(stderr, "[nand] ERASE pblk=%u (page=%u) pc=0x%x\n",
                base_page / 64u, base_page,
                current_cpu ? (uint32_t)ARM_CPU(current_cpu)->env.regs[15] : 0);
    }
    for (p = 0; p < 64u; p++) {
        if (base_page + p < s->flash_pages) {
            uint64_t off = (uint64_t)(base_page + p) * PVC02V_NAND_PAGE_SIZE;
            if (s->flash_img[off + 512] == 0x00) {
                continue;
            }
            memset(s->flash_img + off, 0xFF, PVC02V_NAND_PAGE_SIZE);
        }
    }
    s->last_nand_prog_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
}

static void pvc02v_nand_commit_program(PVC02VState *s)
{
    if (s->nand_wr_len == 0) {
        return;
    }

    if (pvc02v_nand_chip0_selected(s) && s->flash_img &&
        (s->nand_regs[0x0e] & 0x02u) &&
        s->nand_addr < s->flash_pages) {
        uint64_t pg_off = (uint64_t)s->nand_addr * PVC02V_NAND_PAGE_SIZE;

        if (s->nand_regs[0x58] == 1 && s->nand_wr_len > 2080u) {
            static const uint32_t src_off[4] = { 0, 534, 1060, 1586 };
            static const uint32_t dst_off[4] = { 0, 520, 1040, 1560 };
            uint32_t q, i;

            for (q = 0; q < 4u; q++) {
                for (i = 0; i < 520u; i++) {
                    if (src_off[q] + i < s->nand_wr_len) {
                        s->flash_img[pg_off + dst_off[q] + i] &=
                            s->nand_wr_buf[src_off[q] + i];
                    }
                }
            }
        } else {
            uint16_t col = s->nand_regs[0x12] |
                           ((uint16_t)s->nand_regs[0x13] << 8);
            uint32_t q = (col >= 1536) ? 3u : (col >= 1024) ? 2u :
                         (col >= 512)  ? 1u : 0u;
            uint32_t dst = q * 520u;
            uint32_t n = MIN(s->nand_wr_len, 2080u - dst);
            uint32_t i;

            for (i = 0; i < n; i++) {
                s->flash_img[pg_off + dst + i] &= s->nand_wr_buf[i];
            }
        }
        s->last_nand_prog_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    }

    s->nand_wr_len = 0;
}

static uint64_t pvc02v_nand_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t v = 0;
    unsigned i;

    switch (offset) {
    case 0x04: return 0x0000;
    case 0x06: return s->nand_regs[0x06] | 1;
    case 0x08: case 0x09:
    case 0x20: case 0x21:
        for (i = 0; i < size; i++) {
            v |= (uint32_t)s->nand_regs[offset + i] << (8 * i);
        }
        return v;
    case 0x22: return (s->nand_regs[0x58] == 1) ? 0x0003 : 0x000f;
    case 0x30:
    case 0x40:
    case 0x42: return 0x0000;
    case 0x6c: return 0x0001;
    case 0x1c: {
        if (s->nand_stream_active) {
            for (i = 0; i < size; i++) {
                uint8_t b = 0xff;
                if (s->nand_stream_pos < PVC02V_NAND_PAGE_SIZE) {
                    b = s->nand_stream_buf[s->nand_stream_pos++];
                }
                v |= (uint32_t)b << (8 * i);
            }
            if (s->nand_stream_pos >= PVC02V_NAND_PAGE_SIZE) {
                s->nand_stream_active = false;
            }
            return v;
        }
        for (i = 0; i < size; i++) {
            uint8_t b = 0xff;
            if (!s->nand_blk_active) {
                if (s->nand_fifo_count == 0) {
                    v |= (uint32_t)b << (8 * i);
                    continue;
                }
                s->nand_blk_off = s->nand_fifo[s->nand_fifo_head];
                s->nand_fifo_head = (s->nand_fifo_head + 1) % 64;
                s->nand_fifo_count--;
                s->nand_blk_pos = 0;
                s->nand_meta_active = false;
                s->nand_meta_pos = 0;
                s->nand_blk_active = true;
            }
            if (s->nand_meta_active) {
                uint32_t p = s->nand_blk_off + 512 + s->nand_meta_pos;
                if (s->flash_img && p < s->flash_len) {
                    b = s->flash_img[p];
                }
                if (s->nand_meta_pos == 7 &&
                    s->nand_blk_off % PVC02V_NAND_PAGE_SIZE != 0) {
                    b = 0xff;
                }
                s->nand_meta_pos++;
                if (s->nand_meta_pos >= 8) {
                    s->nand_blk_active = false;
                    s->nand_meta_active = false;
                    s->nand_meta_pos = 0;
                    s->nand_blk_pos = 0;
                }
            } else {
                if (s->flash_img &&
                    s->nand_blk_off + s->nand_blk_pos < s->flash_len) {
                    b = s->flash_img[s->nand_blk_off + s->nand_blk_pos];
                }
                s->nand_blk_pos++;
                if (s->nand_blk_pos >= 512) {
                    s->nand_meta_active = true;
                    s->nand_meta_pos = 0;
                }
            }
            v |= (uint32_t)b << (8 * i);
        }
        if (v == 0x7C050EF0) {
            CPUState *cs = current_cpu;
            fprintf(stderr, "[NANDTRAP] val=0x7C050EF0 blk_off=0x%x page=%u "
                    "pc=0x%x lr=0x%x r0=0x%x r1=0x%x r2=0x%x r3=0x%x\n",
                    s->nand_blk_off, s->nand_blk_off / PVC02V_NAND_PAGE_SIZE,
                    cs ? (uint32_t)cpu_env(cs)->regs[15] : 0,
                    cs ? (uint32_t)cpu_env(cs)->regs[14] : 0,
                    cs ? (uint32_t)cpu_env(cs)->regs[0] : 0,
                    cs ? (uint32_t)cpu_env(cs)->regs[1] : 0,
                    cs ? (uint32_t)cpu_env(cs)->regs[2] : 0,
                    cs ? (uint32_t)cpu_env(cs)->regs[3] : 0);
        }
        return v;
    }
    default:
        return 0;
    }
}

static void pvc02v_nand_write(void *opaque, hwaddr offset, uint64_t value,
                              unsigned size)
{
    PVC02VState *s = opaque;

    if (offset == 0x14 || offset == 0x15) {
        if (size == 1) {
            unsigned shift = (offset - 0x14) * 8;
            s->nand_addr = (s->nand_addr & ~(0xffu << shift)) |
                           ((value & 0xffu) << shift);
        } else {
            s->nand_addr = (s->nand_addr & 0xffff0000u) | (value & 0xffffu);
        }
    } else if (offset == 0x16) {
        s->nand_addr = (s->nand_addr & 0xffffu) | ((value & 0xffu) << 16);
    } else if (offset == 0x1c) {
        unsigned i;
        for (i = 0; i < size && s->nand_wr_len < PVC02V_NAND_PAGE_SIZE; i++) {
            s->nand_wr_buf[s->nand_wr_len++] = (value >> (8 * i)) & 0xffu;
        }
    } else if (offset == 0x04 || offset == 0x05) {
        uint32_t cmd = value & 0xffffu;
        if (cmd == 0x8006) {
            if (pvc02v_nand_chip0_selected(s)) {
                s->nand_regs[0x08] = s->nand_id & 0xffu;
                s->nand_regs[0x09] = (s->nand_id >> 8) & 0xffu;
            } else {
                s->nand_regs[0x08] = 0xffu;
                s->nand_regs[0x09] = 0xffu;
            }
        } else if (cmd == 0x8002) {
            if (s->nand_wr_len > 0) {
                pvc02v_nand_commit_program(s);
            }
            s->nand_regs[0x08] = 0xC0;
            s->nand_regs[0x09] = 0x00;
        } else if (cmd == 0x7800) {
            pvc02v_nand_commit_program(s);
        } else if ((cmd & 0x01CEu) == 0x0182u) {
            pvc02v_nand_erase_block(s);
        } else if ((cmd & 0x078Eu) == 0x078Eu) {
            uint16_t col = s->nand_regs[0x12] |
                           ((uint16_t)s->nand_regs[0x13] << 8);
            uint32_t q = (col >= 1536) ? 3u : (col >= 1024) ? 2u :
                         (col >= 512)  ? 1u : 0u;
            s->nand_stream_active = false;
            s->nand_stream_pos = 0;
            s->nand_page = s->nand_addr;
            s->nand_block = q;
            pvc02v_nand_fifo_push(s, pvc02v_nand_chip0_selected(s)
                                     ? (s->nand_page * PVC02V_NAND_PAGE_SIZE +
                                        pvc02v_nand_qoff(q))
                                     : (uint32_t)s->flash_len);
        } else if ((cmd & 0x078Eu) == 0x038Eu) {
            static const uint32_t src_off[4] = { 0, 520, 1040, 1560 };
            static const uint32_t dst_off[4] = { 0, 534, 1060, 1586 };
            memset(s->nand_stream_buf, 0xFF, PVC02V_NAND_PAGE_SIZE);
            if (pvc02v_nand_chip0_selected(s) && s->flash_img &&
                s->nand_addr < s->flash_pages) {
                uint64_t pg_off = (uint64_t)s->nand_addr * PVC02V_NAND_PAGE_SIZE;
                uint32_t q;
                for (q = 0; q < 4u; q++) {
                    memcpy(s->nand_stream_buf + dst_off[q],
                           s->flash_img + pg_off + src_off[q], 520);
                }
            }
            s->nand_stream_pos = 0;
            s->nand_stream_active = true;
        } else if (cmd == 0x0700) {
            if (s->nand_block < 3) {
                s->nand_block++;
            }
            pvc02v_nand_fifo_push(s, pvc02v_nand_chip0_selected(s)
                                     ? (s->nand_page * PVC02V_NAND_PAGE_SIZE +
                                        pvc02v_nand_qoff(s->nand_block))
                                     : (uint32_t)s->flash_len);
        }
    } else if (offset == 0x20 || offset == 0x21) {
        unsigned i;
        for (i = 0; i < size; i++) {
            s->nand_regs[offset + i] = (value >> (8 * i)) & 0xffu;
        }
    } else {
        unsigned i;
        if (offset <= 0x40 && offset + size > 0x40) {
            uint8_t b40 = (value >> ((0x40 - offset) * 8)) & 0xffu;
            if (b40 & 0x10u) {
                pvc02v_nand_fifo_clear(s);
            }
        }
        if (offset <= 0x30 && offset + size > 0x30) {
            uint8_t b30 = (value >> ((0x30 - offset) * 8)) & 0xffu;
            if (b30 & 0x10u) {
                s->nand_wr_len = 0;
            }
        }
        for (i = 0; i < size; i++) {
            hwaddr a = offset + i;
            if (a != 0x04 && a != 0x05 && a < sizeof(s->nand_regs)) {
                s->nand_regs[a] = (value >> (8 * i)) & 0xffu;
            }
        }
    }
    if (s->nand_trace) {
        CPUState *cs = current_cpu;
        fprintf(stderr, "pvc02v.nand: pc=%#x W%#x size=%u val=%#x page=%u\n",
                cs ? (uint32_t)ARM_CPU(cs)->env.regs[15] : 0,
                (int)offset, size, (uint32_t)value, s->nand_addr);
    }
}

static void pvc02v_soft_poweroff_timer_cb(void *opaque)
{
    PVC02VState *s = opaque;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    if (s->soft_poweroff_done) {
        return;
    }
    if (now - s->last_nand_prog_ns < 30 * SCALE_MS &&
        now < s->soft_poweroff_deadline_ns) {
        timer_mod_ns(s->soft_poweroff_timer, now + 20 * SCALE_MS);
        return;
    }
    s->soft_poweroff_done = true;
    pvc02v_nvram_save(s);
    pvc02v_flash_sync(s);
    fprintf(stderr,
            "[power] GX9 soft power-off complete (settings saved to NAND)\n");
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
}

static void pvc02v_pmic_check_poweroff(PVC02VState *s, uint16_t reg, uint8_t val)
{
    uint8_t *modctl_ptr = (uint8_t *)memory_region_get_ram_ptr(&s->modctl);

    if (modctl_ptr == NULL || (modctl_ptr[0x93080] & 0x20u) == 0) {
        return;
    }
    if (reg >= 0x424 && reg <= 0x42A) {
        s->soft_poweroff_pmic_424_seen = true;
    }
    if (!s->soft_poweroff_done && !s->soft_poweroff_scheduled &&
        ((reg == 0x488 && (val & 0x20u) == 0) ||
         (reg == 0x440 && val == 0x01u && s->soft_poweroff_pmic_424_seen))) {
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        s->soft_poweroff_scheduled = true;
        s->soft_poweroff_deadline_ns = now + 500 * SCALE_MS;
        timer_mod_ns(s->soft_poweroff_timer, now + 40 * SCALE_MS);
    }
}

static void pvc02v_flash_exit_notify(Notifier *n, void *data)
{
    PVC02VState *s = container_of(n, PVC02VState, flash_exit_notifier);

    (void)data;

    if (!s->flash_ro && s->flash_is_mmap && s->flash_img &&
        s->ram_ptr && !s->soft_poweroff_done) {
        uint8_t bank_tag = s->ram_ptr[0x05EC67BC];
        if (bank_tag == 0xAA || bank_tag == 0xBB) {
            uint16_t active_L = (bank_tag == 0xAA) ? 109 : 110;
            uint16_t target_L = (bank_tag == 0xAA) ? 110 : 109;
            uint32_t total_blks = s->flash_pages / 64u;
            uint16_t active_pblk = 0;
            uint16_t target_pblk = 0;

            memcpy(&active_pblk, s->ram_ptr + 0x0614FF1Cu + active_L * 2u, 2);
            memcpy(&target_pblk, s->ram_ptr + 0x0614FF1Cu + target_L * 2u, 2);

            if (active_pblk >= 98u && active_pblk < total_blks) {
                bool dirty = false;
                uint32_t p, q, b;

                for (p = 0; p < 64u && !dirty; p++) {
                    uint64_t pg_off =
                        ((uint64_t)active_pblk * 64u + p) * PVC02V_NAND_PAGE_SIZE;
                    for (q = 0; q < 4u && !dirty; q++) {
                        uint32_t qoff = pvc02v_nand_qoff(q);
                        uint32_t ram_base = p * 2048u + q * 512u;
                        for (b = 0; b < 512u; b++) {
                            uint32_t ram_off = ram_base + b;
                            if (ram_off == 0x15C16u || ram_off == 0x15C17u) {
                                continue;
                            }
                            if (s->ram_ptr[0x03EA0000u + ram_off] !=
                                s->flash_img[pg_off + qoff + b]) {
                                dirty = true;
                                break;
                            }
                        }
                    }
                }

                if (dirty) {
                    uint32_t blk_bytes = 64u * PVC02V_NAND_PAGE_SIZE;
                    uint32_t pblk;
                    uint32_t free_pblk = total_blks;

                    if (target_pblk >= 98u && target_pblk < total_blks) {
                        memset(s->flash_img + (uint64_t)target_pblk * blk_bytes,
                               0xFF, blk_bytes);
                    }

                    for (pblk = 98u; pblk < total_blks; pblk++) {
                        const uint8_t *blk_ptr;
                        uint32_t i;
                        bool erased = true;

                        if (pblk == active_pblk) {
                            continue;
                        }
                        blk_ptr = s->flash_img + (uint64_t)pblk * blk_bytes;
                        for (i = 0; i < blk_bytes; i++) {
                            if (blk_ptr[i] != 0xFF) {
                                erased = false;
                                break;
                            }
                        }
                        if (erased) {
                            free_pblk = pblk;
                            break;
                        }
                    }

                    if (free_pblk < total_blks) {
                        uint8_t spare[8] = {
                            0xDD, 0xFF,
                            (uint8_t)(target_L >> 8),
                            (uint8_t)(target_L & 0xFFu),
                            0xFF, 0xFF, 0xFF, 0xFF
                        };

                        for (p = 0; p < 64u; p++) {
                            uint8_t *pg = s->flash_img +
                                ((uint64_t)free_pblk * 64u + p) *
                                PVC02V_NAND_PAGE_SIZE;
                            for (q = 0; q < 4u; q++) {
                                uint32_t qoff = pvc02v_nand_qoff(q);
                                memcpy(pg + qoff,
                                       s->ram_ptr + 0x03EA0000u +
                                       p * 2048u + q * 512u, 512);
                                memcpy(pg + qoff + 512, spare, 8);
                            }
                            memset(pg + 2080, 0xFF,
                                   PVC02V_NAND_PAGE_SIZE - 2080);
                        }
                        fprintf(stderr,
                                "[nand] flushed dirty eep_ow RAM shadow -> "
                                "L=%u (pblk=%u) on exit\n",
                                target_L, free_pblk);
                    }
                }
            }
        }
    }

    pvc02v_flash_sync(s);
}

static void pvc02v_powerdown_notify(Notifier *n, void *data)
{
    PVC02VState *s = container_of(n, PVC02VState, powerdown_notifier);

    (void)data;
    pvc02v_trigger_soft_poweroff(s);
}

static void pvc02v_nand_init_storage(PVC02VState *s, const char *fpath)
{
    const char *idenv;
    const char *ro_env;
    uint8_t dev_id;
    uint32_t geom_blocks;
    uint64_t target_len;

    memset(s->nand_regs, 0, sizeof(s->nand_regs));
    s->nand_id = 0xF198;
    idenv = getenv("PVC02V_NAND_ID");
    if (idenv && idenv[0]) {
        s->nand_id = (uint16_t)(strtoul(idenv, NULL, 0) & 0xffffu);
    }

    dev_id = (uint8_t)((s->nand_id >> 8) & 0xFFu);
    switch (dev_id) {
    case 0xA1:
    case 0xD1:
    case 0xF1:
        geom_blocks = 1024u;
        break;
    case 0xAA:
    case 0xDA:
        geom_blocks = 2048u;
        break;
    case 0xAC:
    case 0xDC:
        geom_blocks = 4096u;
        break;
    default:
        geom_blocks = 8192u;
        break;
    }

    target_len = (uint64_t)geom_blocks * 64ULL * PVC02V_NAND_PAGE_SIZE;
    ro_env = getenv("PVC02V_FLASH_RO");
    s->flash_ro = (ro_env != NULL && strcmp(ro_env, "0") != 0);
    s->flash_img = NULL;
    s->flash_len = 0;
    s->flash_pages = 0;
    s->flash_is_mmap = false;

#ifdef _WIN32
    /* Windows: CreateFileMapping/MapViewOfFile (UTF-8 path aware). */
    if (!s->flash_ro) {
        wchar_t *wpath = g_utf8_to_utf16(fpath, -1, NULL, NULL, NULL);
        HANDLE fh = INVALID_HANDLE_VALUE;

        if (wpath) {
            fh = CreateFileW(wpath, GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ, NULL, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, NULL);
            g_free(wpath);
        }
        if (fh != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER sz;
            uint64_t cur_len = 0;
            HANDLE mh;

            if (GetFileSizeEx(fh, &sz) && sz.QuadPart > 0) {
                cur_len = (uint64_t)sz.QuadPart;
            }
            /* Mapping larger than the file grows it (new bytes are zero). */
            mh = CreateFileMappingW(fh, NULL, PAGE_READWRITE,
                                    (DWORD)(target_len >> 32),
                                    (DWORD)(target_len & 0xFFFFFFFFu), NULL);
            if (mh) {
                void *map = MapViewOfFile(mh, FILE_MAP_ALL_ACCESS, 0, 0,
                                          (SIZE_T)target_len);
                if (map) {
                    if (cur_len < target_len) {
                        memset((uint8_t *)map + cur_len, 0xFF,
                               (size_t)(target_len - cur_len));
                    }
                    s->flash_img = (uint8_t *)map;
                }
                CloseHandle(mh);
            }
            CloseHandle(fh);
        }
        if (s->flash_img == NULL) {
            s->flash_ro = true;
        }
    }

    if (s->flash_img == NULL) {
        uint8_t *buf = g_try_malloc((gsize)target_len);
        if (buf) {
            FILE *fp = g_fopen(fpath, "rb");
            memset(buf, 0xFF, (size_t)target_len);
            if (fp) {
                size_t off = 0;
                while (off < target_len) {
                    size_t r = fread(buf + off, 1, (size_t)(target_len - off), fp);
                    if (r == 0) {
                        break;
                    }
                    off += r;
                }
                fclose(fp);
            }
            s->flash_img = buf;
        }
    }
#else
    if (!s->flash_ro) {
        int fd = open(fpath, O_RDWR);
        if (fd >= 0) {
            struct stat st;
            if (fstat(fd, &st) == 0) {
                uint64_t cur_len = (st.st_size > 0) ? (uint64_t)st.st_size : 0;
                bool pad_ok = true;

                if (cur_len < target_len) {
                    uint8_t pad[65536];
                    memset(pad, 0xFF, sizeof(pad));
                    if (lseek(fd, (off_t)cur_len, SEEK_SET) < 0) {
                        pad_ok = false;
                    }
                    while (pad_ok && cur_len < target_len) {
                        size_t chunk = (size_t)MIN((uint64_t)sizeof(pad),
                                                   target_len - cur_len);
                        size_t off = 0;
                        while (off < chunk) {
                            ssize_t w = write(fd, pad + off, chunk - off);
                            if (w < 0) {
                                if (errno == EINTR) {
                                    continue;
                                }
                                pad_ok = false;
                                break;
                            }
                            off += (size_t)w;
                        }
                        cur_len += chunk;
                    }
                }

                if (pad_ok) {
                    void *map = mmap(NULL, (size_t)target_len,
                                     PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
                    if (map != MAP_FAILED) {
                        s->flash_img = (uint8_t *)map;
                    }
                }
            }
            close(fd);
        }
        if (s->flash_img == NULL) {
            s->flash_ro = true;
        }
    }

    if (s->flash_img == NULL) {
        void *map = mmap(NULL, (size_t)target_len, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANON, -1, 0);
        if (map != MAP_FAILED) {
            int fd;
            memset(map, 0xFF, (size_t)target_len);
            fd = open(fpath, O_RDONLY);
            if (fd >= 0) {
                uint64_t off = 0;
                while (off < target_len) {
                    ssize_t r = pread(fd, (uint8_t *)map + off,
                                      (size_t)(target_len - off), (off_t)off);
                    if (r < 0) {
                        if (errno == EINTR) {
                            continue;
                        }
                        break;
                    }
                    if (r == 0) {
                        break;
                    }
                    off += (uint64_t)r;
                }
                close(fd);
            }
            s->flash_img = (uint8_t *)map;
        }
    }
#endif

    if (s->flash_img != NULL) {
        s->flash_len = target_len;
        s->flash_pages = (uint32_t)(target_len / PVC02V_NAND_PAGE_SIZE);
        s->flash_is_mmap = true;
    }

    s->soft_poweroff_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                          pvc02v_soft_poweroff_timer_cb, s);
    s->flash_exit_notifier.notify = pvc02v_flash_exit_notify;
    qemu_add_exit_notifier(&s->flash_exit_notifier);
    s->powerdown_notifier.notify = pvc02v_powerdown_notify;
    qemu_register_powerdown_notifier(&s->powerdown_notifier);

    fprintf(stderr, "pvc02v.nand: image=%s len=%" PRIu64 " pages=%u id=%04x mode=%s\n",
            fpath, s->flash_len, s->flash_pages, s->nand_id,
            s->flash_ro ? "ro-ram" : "rw-mmap");
}
