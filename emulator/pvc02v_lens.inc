/*
 * Panasonic LUMIX DC-GX9 (pvc02v) virtual Micro Four Thirds (M43) lens
 * interface peripheral (0x7C080A00, GIC INTIDs 273/274/275/278).
 *
 * Emulates a Panasonic LUMIX G VARIO 12-35/F2.8 lens (N=1 zoom step) with
 * full 2-phase bank-switched RX protocol, wake/reset, optical spec block
 * (0xC0F0), periodic status (0xC0F3/0xC0F1/0x80F1), and iris/focus drive.
 *
 * Included directly inside vcam/pvc02v.c after struct PVC02VState is defined.
 */

#define PVC02V_LENS_BASE         0x7C080A00ULL
#define PVC02V_LENS_SIZE         0x200ULL

#define PVC02V_IRQ_LENS_RX0      (273 - 32) /* 0x111, SPI 241: RX Bank 0 Ready */
#define PVC02V_IRQ_LENS_RX1      (274 - 32) /* 0x112, SPI 242: RX Bank 1 Ready */
#define PVC02V_IRQ_LENS_TX       (275 - 32) /* 0x113, SPI 243: TX Bank Ready */
#define PVC02V_IRQ_LENS_DONE     (278 - 32) /* 0x116, SPI 246: Transaction Done */

#define PVC02V_LENS_IRQ_BIT_RX0  (1u << 0)
#define PVC02V_LENS_IRQ_BIT_RX1  (1u << 1)
#define PVC02V_LENS_IRQ_BIT_TX   (1u << 2)
#define PVC02V_LENS_IRQ_BIT_DONE (1u << 3)

#define PVC02V_LENS_IRQ_DELAY_NS 100000LL   /* 100 us virtual-time IRQ latency */
#define PVC02V_LENS_IRQ_PULSE_NS 50000LL    /* 50 us pulse width before lower */

#define PVC02V_LENS_MAKER_ID     0x0000u    /* Panasonic */
#define PVC02V_LENS_MODEL_ID     0x0015u
#define PVC02V_LENS_SUBMODEL_ID  0x0001u
#define PVC02V_LENS_FW_VERSION   0x1100u
#define PVC02V_LENS_MODEL_NAME   "LUMIX G VARIO 12-35/F2.8"
#define PVC02V_LENS_SERIAL       "000000000001" /* 12 bytes, no NUL */

#define PVC02V_LENS_FOCUS_HOME   0x0200u
#define PVC02V_LENS_FOCUS_NEAR   0x0010u
#define PVC02V_LENS_FOCUS_FAR    0x0800u

/* ---- Little-endian buffer helpers --------------------------------------- */

static inline void pvc02v_lens_put_le16(uint8_t *dst, uint16_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline void pvc02v_lens_put_le32(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/* ---- IRQ pulse delivery ------------------------------------------------- */

static void pvc02v_lens_lower_irqs(PVC02VState *s)
{
    uint32_t raised = s->lens_irq_raised;

    if (!raised) {
        return;
    }
    s->lens_irq_raised = 0;

    if ((raised & PVC02V_LENS_IRQ_BIT_RX0) && s->lens_irq_rx0) {
        qemu_irq_lower(s->lens_irq_rx0);
    }
    if ((raised & PVC02V_LENS_IRQ_BIT_RX1) && s->lens_irq_rx1) {
        qemu_irq_lower(s->lens_irq_rx1);
    }
    if ((raised & PVC02V_LENS_IRQ_BIT_TX) && s->lens_irq_tx) {
        qemu_irq_lower(s->lens_irq_tx);
    }
    if ((raised & PVC02V_LENS_IRQ_BIT_DONE) && s->lens_irq_done) {
        qemu_irq_lower(s->lens_irq_done);
    }
}

static void pvc02v_lens_irq_lower_cb(void *opaque)
{
    PVC02VState *s = opaque;

    pvc02v_lens_lower_irqs(s);
}

static void pvc02v_lens_latch_spi(uint32_t intid)
{
    MemTxAttrs attrs = { .secure = 1 };
    uint8_t pend = (uint8_t)(1u << (intid & 7u));
    address_space_write(&address_space_memory,
                        0x70001200ULL + (intid / 8u),
                        attrs, &pend, 1);
}

static void pvc02v_lens_irq_tick(void *opaque)
{
    PVC02VState *s = opaque;
    uint32_t pend = s->lens_irq_pending;
    uint32_t isen8 = 0;

    s->lens_irq_pending = 0;
    if (!pend) {
        return;
    }

    address_space_read(&address_space_memory, 0x70001100ULL + (278u / 32u) * 4u,
                       MEMTXATTRS_UNSPECIFIED, &isen8, 4);

    if (s->lens_b0f2_retries > 0 && s->lens_cmd != 0xB0F2u) {
        s->lens_b0f2_retries = 0;
        return;
    }

    /* Guarantee a clean 0 -> 1 rising edge on the GIC SPI lines. */
    pvc02v_lens_lower_irqs(s);

    if (s->lens_trace) {
        uint32_t ispend = 0;
        address_space_read(&address_space_memory, 0x70001200ULL + (278u / 32u) * 4u,
                           MEMTXATTRS_UNSPECIFIED, &ispend, 4);
        fprintf(stderr, "[lens] tick raise pend=0x%X gic_isen8=0x%08X gic_ispend8=0x%08X (retry=%d)\n",
                pend, isen8, ispend, s->lens_b0f2_retries);
    }

    /* Latch edge-triggered GIC SPIs via 1-byte GICD_ISPENDR write so WFI/CPSR.I
     * latency never drops RX0/RX1/TX/DONE interrupts. */
    uint32_t latched = 0;
    if ((pend & PVC02V_LENS_IRQ_BIT_RX0) &&
        (s->lens_b0f2_retries == 0 || (isen8 & (1u << (273u - 256u))) != 0)) {
        pvc02v_lens_latch_spi(273u);
        latched |= PVC02V_LENS_IRQ_BIT_RX0;
    }
    if ((pend & PVC02V_LENS_IRQ_BIT_RX1) &&
        (s->lens_b0f2_retries == 0 || (isen8 & (1u << (274u - 256u))) != 0)) {
        pvc02v_lens_latch_spi(274u);
        latched |= PVC02V_LENS_IRQ_BIT_RX1;
    }
    if ((pend & PVC02V_LENS_IRQ_BIT_TX) &&
        (s->lens_b0f2_retries == 0 || (isen8 & (1u << (275u - 256u))) != 0)) {
        pvc02v_lens_latch_spi(275u);
        latched |= PVC02V_LENS_IRQ_BIT_TX;
    }
    if ((pend & PVC02V_LENS_IRQ_BIT_DONE) &&
        (s->lens_b0f2_retries == 0 || (isen8 & (1u << (278u - 256u))) != 0)) {
        pvc02v_lens_latch_spi(278u);
        latched |= PVC02V_LENS_IRQ_BIT_DONE;
    }

    s->lens_irq_raised |= latched;

    /* 0xB0F2 runs right across SMP: released CPU1/2; retry every 5 ms (up to
     * 5 retries) if GICD still has RX0/DONE enabled and firmware hasn't moved on. */
    if (s->lens_cmd == 0xB0F2u && s->lens_b0f2_retries < 6 &&
        (isen8 & 0x00420000u) != 0) {
        s->lens_b0f2_retries++;
        s->lens_irq_pending = pend;
        if (s->lens_irq_timer) {
            timer_mod_ns(s->lens_irq_timer,
                         qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 5000000LL);
        }
    }
}

static void pvc02v_lens_schedule_irq(PVC02VState *s, uint32_t mask)
{
    s->lens_irq_pending |= mask;
    if (s->lens_irq_timer) {
        timer_mod_ns(s->lens_irq_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                     PVC02V_LENS_IRQ_DELAY_NS);
    }
}

/* ---- Command response builders ------------------------------------------ */

static void pvc02v_lens_set_hdr1(PVC02VState *s, uint32_t payload_len)
{
    s->lens_hdr[0] = (uint8_t)(payload_len & 0xFFu);
    s->lens_hdr_len = 1;
    s->lens_rx_total = payload_len;
}

static void pvc02v_lens_set_hdr2_with_footer(PVC02VState *s,
                                             uint32_t payload_len)
{
    uint32_t total = payload_len + 1u;

    if (total > sizeof(s->lens_rx_buf)) {
        total = sizeof(s->lens_rx_buf);
        payload_len = total - 1u;
    }
    s->lens_rx_buf[payload_len] = 0x00;
    pvc02v_lens_put_le16(s->lens_hdr, (uint16_t)total);
    s->lens_hdr_len = 2;
    s->lens_rx_total = total;
}

static void pvc02v_lens_set_hdr4_with_footer(PVC02VState *s,
                                             uint32_t payload_len)
{
    uint32_t total = payload_len + 1u;

    if (total > sizeof(s->lens_rx_buf)) {
        total = sizeof(s->lens_rx_buf);
        payload_len = total - 1u;
    }
    s->lens_rx_buf[payload_len] = 0x00;
    pvc02v_lens_put_le32(s->lens_hdr, total);
    s->lens_hdr_len = 4;
    s->lens_rx_total = total;
}

static void pvc02v_lens_build_c0f0(PVC02VState *s)
{
    uint8_t *b = s->lens_rx_buf;

    /*
     * 0xC0F0 Complete Optical Spec Block (0x1A2 = 418 bytes payload + 1B footer):
     *   +0x00..+0x3F (64B)  : header (identity, N=1 at +0x2A, M=1 at +0x2C)
     *   +0x40..+0x73 (52B)  : 26 x uint16_t[1] optical tables (N=1)
     *   +0x74..+0x1A1 (302B): zeroed tail (0x5C + 0xD0 + 0x02 = 0x12E bytes)
     */
    memset(b, 0, 0x1A2);
    pvc02v_lens_put_le16(b + 0x00, 0x0080u);                /* Capability flags */
    pvc02v_lens_put_le16(b + 0x02, PVC02V_LENS_MAKER_ID);   /* -> +0xF04 */
    pvc02v_lens_put_le16(b + 0x04, PVC02V_LENS_MODEL_ID);   /* -> +0xF06 */
    pvc02v_lens_put_le16(b + 0x06, PVC02V_LENS_SUBMODEL_ID);/* -> +0xF08 */
    strncpy((char *)(b + 0x08), PVC02V_LENS_MODEL_NAME, 32);/* -> +0xF0A..0xF29 */
    b[0x28] = 1u;                                           /* N = 1 -> +0xF2A */
    b[0x29] = 0u;                                           /* -> +0xF2B */
    b[0x2A] = 1u;                                           /* M = 1 -> +0xF2C */
    pvc02v_lens_put_le16(b + 0x2B, 12u);                    /* Wide 12mm -> +0xF30 */
    pvc02v_lens_put_le16(b + 0x2D, 35u);                    /* Tele 35mm -> +0xF32 */
    memcpy(b + 0x2F, PVC02V_LENS_SERIAL, 12);               /* Serial -> +0xF34..0xF3F */
    pvc02v_lens_put_le16(b + 0x3B, PVC02V_LENS_FW_VERSION); /* FW ver -> +0xF40..0xF41 */

    /* 26 x uint16_t[1] optical tables at wire +0x40..+0x73 (0x0417FFC8, 0x041BDC94) */
    pvc02v_lens_put_le16(b + 0x40, 25u);                    /* tbl 0 (+0x08): Focal 25mm */
    pvc02v_lens_put_le16(b + 0x42, 0x0300u);                /* tbl 1 (+0x0C -> +0xAC4): Open F2.8 APEX */
    pvc02v_lens_put_le16(b + 0x44, 0x0900u);                /* tbl 2 (+0x10 -> +0x3D8): Closed F22 APEX */
    pvc02v_lens_put_le16(b + 0x46, 0x0300u);                /* tbl 3 (+0x14 -> +0xAC6): Open Iris F2.8 APEX */
    pvc02v_lens_put_le16(b + 0x48, 0x0900u);                /* tbl 4 (+0x18 -> +0x3DA): Closed Iris F22 APEX */
    pvc02v_lens_put_le16(b + 0x4A, PVC02V_LENS_FOCUS_HOME); /* tbl 5 (+0x1C): Focus home (0x0403911E) */
    pvc02v_lens_put_le16(b + 0x4C, 0x0300u);                /* tbl 6 (+0x20): Ref F2.8 APEX */
    pvc02v_lens_put_le16(b + 0x4E, PVC02V_LENS_FOCUS_NEAR); /* tbl 7 (+0x24): Focus near */
    pvc02v_lens_put_le16(b + 0x50, PVC02V_LENS_FOCUS_FAR);  /* tbl 8 (+0x28): Focus far */

    pvc02v_lens_set_hdr2_with_footer(s, 0x1A2u);
}

static void pvc02v_lens_prepare_response(PVC02VState *s)
{
    uint16_t cmd = s->lens_cmd;
    uint16_t norm_cmd = ((cmd & 0xFF00u) == 0xC100u)
                            ? (uint16_t)(cmd & ~0x0100u)
                            : cmd;
    uint16_t param = s->lens_param;
    uint16_t cls = norm_cmd & 0xF000u;
    uint8_t *b = s->lens_rx_buf;

    s->lens_rx_pos = 0;
    s->lens_rx_total = 0;
    s->lens_hdr_len = 0;
    s->lens_phase0_sent = false;
    s->lens_no_rx = false;
    memset(s->lens_hdr, 0, sizeof(s->lens_hdr));

    /* No-RX command classes */
    if (cls == 0xA000u || cls == 0x6000u) {
        s->lens_no_rx = true;
        if (norm_cmd == 0xA0B0u) {
            s->lens_a0b0_active = true;
        } else if (norm_cmd == 0xA0B1u) {
            s->lens_a0b0_active = false;
        }
        if (s->lens_trace) {
            fprintf(stderr, "[lens] cmd=0x%04X param=0x%04X -> no-RX (a0b0=%d)\n",
                    cmd, param, (int)s->lens_a0b0_active);
        }
        return;
    }

    /* Specific commands */
    switch (norm_cmd) {
    case 0xB0F2u: /* Reset */
        s->lens_iris_pos = 0x0300u;
        s->lens_focus_pos = PVC02V_LENS_FOCUS_HOME;
        s->lens_a0b0_active = false;
        pvc02v_lens_set_hdr1(s, 0);
        break;

    case 0xC0F6u: /* Protocol version & bus speed */
        pvc02v_lens_put_le16(b + 0, 0x1100u); /* Protocol 0x1100 -> classic C0F0/C0F3 path */
        pvc02v_lens_put_le16(b + 2, 0x01F4u); /* 500 kHz */
        pvc02v_lens_set_hdr2_with_footer(s, 4);
        break;

    case 0xC0F9u: /* Lens Identity (20B + 1B footer) */
        pvc02v_lens_put_le16(b + 0, PVC02V_LENS_MAKER_ID);
        pvc02v_lens_put_le16(b + 2, PVC02V_LENS_MODEL_ID);
        pvc02v_lens_put_le16(b + 4, PVC02V_LENS_SUBMODEL_ID);
        memcpy(b + 6, PVC02V_LENS_SERIAL, 12);
        pvc02v_lens_put_le16(b + 18, PVC02V_LENS_FW_VERSION);
        pvc02v_lens_set_hdr2_with_footer(s, 20);
        break;

    case 0xC0F4u: /* Bus / timing capabilities */
        b[0] = 0x40;
        b[1] = 0x00;
        b[2] = 0x32;
        b[3] = 0x00;
        pvc02v_lens_set_hdr2_with_footer(s, 4);
        break;

    case 0xC0F0u: /* Complete Optical Spec Block */
        pvc02v_lens_build_c0f0(s);
        break;

    case 0xC0F8u: /* Lens Model Name (32B NUL-padded + 1B footer) */
        memset(b, 0, 32);
        strncpy((char *)b, PVC02V_LENS_MODEL_NAME, 31);
        pvc02v_lens_set_hdr2_with_footer(s, 32);
        break;

    case 0x8010u:
    case 0x8012u:
    case 0xC0EAu:
        memset(b, 0, 4);
        pvc02v_lens_set_hdr2_with_footer(s, 4);
        break;

    case 0xC0F3u:
    case 0xC0F1u:
    case 0x80F1u: /* Periodic Status (16B + 1B footer, 0x04039384..0x0403945E) */
        memset(b, 0, 16);
        pvc02v_lens_put_le16(b + 0, s->lens_a0b0_active ? 0x0081u : 0x0001u);
        b[2] = 0x00u;                                    /* Zoom index 0 -> r4+0x02 */
        pvc02v_lens_put_le16(b + 3, s->lens_iris_pos);   /* r4+0x04..0x05 */
        pvc02v_lens_put_le16(b + 5, 0xFFFFu);            /* r4+0x06..0x07: body-controlled aperture */
        pvc02v_lens_put_le16(b + 7, s->lens_focus_pos);  /* r4+0x08..0x09: focus pos */
        pvc02v_lens_put_le16(b + 10, 0x7FFFu);           /* r4+0x0C: no physical aperture ring (body-controlled, 0x04145812 / 0x0423141A) */
        b[12] = 0x02u;                                   /* r4+0x0E: Lens AF switch = AF */
        pvc02v_lens_set_hdr2_with_footer(s, 16);
        break;

    case 0xB0A0u: /* Focus Home (0x040390E0) */
        s->lens_focus_pos = PVC02V_LENS_FOCUS_HOME;
        pvc02v_lens_set_hdr1(s, 0);
        break;

    case 0xB0A1u:
    case 0xB0A2u:
    case 0xB0A3u:
    case 0xB0A4u:
    case 0xB0AAu: { /* Focus Drive (0x04039102 -> 0x040390EE writes [+0x4F6]) */
        uint16_t pos = param;
        if (pos < PVC02V_LENS_FOCUS_NEAR) {
            pos = PVC02V_LENS_FOCUS_NEAR;
        } else if (pos > PVC02V_LENS_FOCUS_FAR) {
            pos = PVC02V_LENS_FOCUS_FAR;
        }
        s->lens_focus_pos = pos;
        pvc02v_lens_put_le16(b + 0, s->lens_focus_pos);
        pvc02v_lens_set_hdr1(s, 2);
        break;
    }

    case 0xB0D0u: /* Iris Home (0x040391F6) */
        s->lens_iris_pos = 0x0300u;
        pvc02v_lens_set_hdr1(s, 0);
        break;

    case 0xB0D1u:
    case 0xB2D1u:
    case 0xB0D2u:
    case 0xB2D2u:
    case 0xB0DCu:
    case 0xB0DDu: /* Iris Drive (0x04039294 -> [0x0621A2B8+0x08]) */
        s->lens_iris_pos = param;
        pvc02v_lens_put_le16(b + 0, s->lens_iris_pos);
        pvc02v_lens_set_hdr1(s, 2);
        break;

    case 0xB0D7u:
    case 0xB2D7u: /* Iris Stop (0x040392F8 -> [0x0621A2B8+0x08]) */
        pvc02v_lens_put_le16(b + 0, s->lens_iris_pos);
        pvc02v_lens_set_hdr1(s, 2);
        break;

    default:
        /* Unknown command fallbacks so firmware never hangs waiting for IRQ */
        if (cls == 0x7000u || cls == 0xB000u) {
            pvc02v_lens_set_hdr1(s, 0);
        } else if ((cmd & 0xFF00u) == 0xD100u) {
            memset(b, 0, 32);
            pvc02v_lens_set_hdr4_with_footer(s, 32);
        } else if (cls == 0x8000u || cls == 0xC000u ||
                   cls == 0xD000u || cls == 0xE000u || cls == 0xF000u) {
            memset(b, 0, 32);
            pvc02v_lens_set_hdr2_with_footer(s, 32);
        } else {
            s->lens_no_rx = true;
        }
        if (s->lens_trace) {
            fprintf(stderr,
                    "[lens] UNKNOWN cmd=0x%04X param=0x%04X -> hdr_len=%u rx_total=%u no_rx=%d\n",
                    cmd, param, s->lens_hdr_len, s->lens_rx_total,
                    (int)s->lens_no_rx);
        }
        return;
    }

    if (s->lens_trace) {
        fprintf(stderr,
                "[lens] cmd=0x%04X param=0x%04X -> hdr_len=%u rx_total=%u iris=0x%04X focus=0x%04X\n",
                cmd, param, s->lens_hdr_len, s->lens_rx_total,
                s->lens_iris_pos, s->lens_focus_pos);
    }
}

/* ---- MMIO handlers (0x7C080A00, 0x200 bytes) ---------------------------- */

static uint16_t pvc02v_lens_read16(PVC02VState *s, hwaddr reg)
{
    if (reg == 0xBEu) {
        if (s->lens_trace) {
            fprintf(stderr, "[lens] read +0xBE (raised=0x%X)\n", s->lens_irq_raised);
        }
        if (s->lens_irq_lower_timer) {
            timer_del(s->lens_irq_lower_timer);
        }
        pvc02v_lens_lower_irqs(s);
        return 0;
    }
    if (reg == 0x04u || reg == 0x06u || reg == 0x08u) {
        return 0;
    }
    if (reg == 0xA0u) {
        return s->lens_cmd;
    }
    if (reg == 0xA2u) {
        return s->lens_param;
    }
    if (reg == 0xA8u) {
        return s->lens_mode;
    }
    if ((reg >> 1) < ARRAY_SIZE(s->lens_regs)) {
        return s->lens_regs[reg >> 1];
    }
    return 0;
}

static void pvc02v_lens_serve_rx_bank(PVC02VState *s, int bank,
                                      const char *tag, uint16_t val)
{
    uint8_t *dst = (bank == 0) ? s->lens_bank0 : s->lens_bank1;
    uint32_t irq_bit = (bank == 0) ? PVC02V_LENS_IRQ_BIT_RX0
                                   : PVC02V_LENS_IRQ_BIT_RX1;

    if (s->lens_no_rx) {
        if (s->lens_trace) {
            fprintf(stderr, "[lens] %s=0x%04X cmd=0x%04X no-RX -> DONE IRQ\n",
                    tag, val, s->lens_cmd);
        }
        pvc02v_lens_schedule_irq(s, PVC02V_LENS_IRQ_BIT_DONE);
    } else if (!s->lens_phase0_sent) {
        memset(dst, 0, 64);
        if (s->lens_hdr_len > 0 && s->lens_hdr_len <= sizeof(s->lens_hdr)) {
            memcpy(dst, s->lens_hdr, s->lens_hdr_len);
        }
        s->lens_phase0_sent = true;
        if (s->lens_trace) {
            fprintf(stderr,
                    "[lens] %s=0x%04X Phase0 bank=%d hdr_len=%u hdr=%02X %02X -> RX%d IRQ\n",
                    tag, val, bank, s->lens_hdr_len,
                    s->lens_hdr[0], s->lens_hdr[1], bank);
        }
        pvc02v_lens_schedule_irq(s, irq_bit);
    } else if (s->lens_rx_pos < s->lens_rx_total) {
        uint32_t rem = s->lens_rx_total - s->lens_rx_pos;
        uint32_t chunk = (rem > 64u) ? 64u : rem;
        memset(dst, 0, 64);
        memcpy(dst, s->lens_rx_buf + s->lens_rx_pos, chunk);
        s->lens_rx_pos += chunk;
        if (s->lens_trace) {
            fprintf(stderr,
                    "[lens] %s=0x%04X Phase1 bank=%d chunk=%u (%u/%u) -> RX%d IRQ\n",
                    tag, val, bank, chunk, s->lens_rx_pos,
                    s->lens_rx_total, bank);
        }
        pvc02v_lens_schedule_irq(s, irq_bit);
    } else {
        memset(dst, 0, 64);
        if (s->lens_trace) {
            fprintf(stderr,
                    "[lens] %s=0x%04X bank=%d exhausted -> DONE IRQ\n",
                    tag, val, bank);
        }
        pvc02v_lens_schedule_irq(s, PVC02V_LENS_IRQ_BIT_DONE);
    }
}

static void pvc02v_lens_cancel_b0f2_retry(PVC02VState *s)
{
    if (s->lens_b0f2_retries > 0) {
        s->lens_b0f2_retries = 0;
        s->lens_irq_pending = 0;
        if (s->lens_irq_timer) {
            timer_del(s->lens_irq_timer);
        }
    }
}

static void pvc02v_lens_write16(PVC02VState *s, hwaddr reg, uint16_t val)
{
    if ((reg >> 1) < ARRAY_SIZE(s->lens_regs)) {
        s->lens_regs[reg >> 1] = val;
    }

    switch (reg) {
    case 0xA0u: /* Command Opcode */
        pvc02v_lens_cancel_b0f2_retry(s);
        pvc02v_lens_lower_irqs(s);
        s->lens_cmd = val;
        break;

    case 0xA2u: /* Command Param */
        s->lens_param = val;
        break;

    case 0xA8u: /* Transfer Mode */
        pvc02v_lens_cancel_b0f2_retry(s);
        pvc02v_lens_lower_irqs(s);
        s->lens_mode = val;
        s->lens_regs[0xAAu >> 1] = 0;
        if (val == 0x0001u) {
            if (s->lens_trace) {
                fprintf(stderr, "[lens] Wake (cmd=0x%04X mode=0x%04X) -> DONE IRQ\n",
                        s->lens_cmd, val);
            }
            pvc02v_lens_schedule_irq(s, PVC02V_LENS_IRQ_BIT_DONE);
        } else {
            uint16_t cls = s->lens_cmd & 0xF000u;
            if (cls == 0x6000u || cls == 0x7000u || cls == 0x8000u ||
                cls == 0xA000u || cls == 0xB000u || cls == 0xC000u ||
                cls == 0xD000u || cls == 0xE000u || cls == 0xF000u) {
                pvc02v_lens_prepare_response(s);
                if (s->lens_no_rx) {
                    pvc02v_lens_schedule_irq(s, PVC02V_LENS_IRQ_BIT_DONE);
                } else {
                    memset(s->lens_bank0, 0, sizeof(s->lens_bank0));
                    if (s->lens_hdr_len > 0 &&
                        s->lens_hdr_len <= sizeof(s->lens_hdr)) {
                        memcpy(s->lens_bank0, s->lens_hdr, s->lens_hdr_len);
                    }
                    s->lens_phase0_sent = true;
                    pvc02v_lens_schedule_irq(s, PVC02V_LENS_IRQ_BIT_RX0);
                }
            }
        }
        break;

    case 0xAAu: /* Bank Trigger / Handshake */
        pvc02v_lens_lower_irqs(s);
        if (val & 0x0080u) {
            int bank = (int)((val >> 15) & 1u);
            pvc02v_lens_cancel_b0f2_retry(s);
            pvc02v_lens_serve_rx_bank(s, bank, "+0xAA", val);
        }
        break;

    case 0xACu: /* End-of-Transfer ACK */
        pvc02v_lens_lower_irqs(s);
        if (val == 0x0006u) {
            uint16_t aa = s->lens_regs[0xAAu >> 1];
            pvc02v_lens_cancel_b0f2_retry(s);
            if (s->lens_phase0_sent && s->lens_rx_pos < s->lens_rx_total &&
                !(aa & 0x0080u)) {
                int bank = (int)((aa >> 15) & 1u);
                pvc02v_lens_serve_rx_bank(s, bank, "+0xAC(burst)", aa);
            } else {
                s->lens_phase0_sent = false;
                s->lens_rx_pos = 0;
                s->lens_rx_total = 0;
                if (s->lens_trace) {
                    fprintf(stderr,
                            "[lens] +0xAC=0x0006 cmd=0x%04X -> DONE IRQ\n",
                            s->lens_cmd);
                }
                pvc02v_lens_schedule_irq(s, PVC02V_LENS_IRQ_BIT_DONE);
            }
        }
        break;

    case 0xE0u:
        if (s->lens_trace) {
            fprintf(stderr, "[lens] write +0xE0=0x%04X\n", val);
        }
        break;

    default:
        break;
    }
}

static uint64_t pvc02v_lens_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint64_t ret = 0;

    if (offset >= 0x20u && offset < 0x60u) {
        unsigned base = (unsigned)(offset - 0x20u);
        if (s->lens_irq_raised & PVC02V_LENS_IRQ_BIT_RX0) {
            if (s->lens_irq_lower_timer) {
                timer_del(s->lens_irq_lower_timer);
            }
            pvc02v_lens_lower_irqs(s);
        }
        for (unsigned i = 0; i < size && (base + i) < 64u; i++) {
            ret |= ((uint64_t)s->lens_bank0[base + i]) << (i * 8u);
        }
        return ret;
    }
    if (offset >= 0x60u && offset < 0xA0u) {
        unsigned base = (unsigned)(offset - 0x60u);
        if (s->lens_irq_raised & PVC02V_LENS_IRQ_BIT_RX1) {
            if (s->lens_irq_lower_timer) {
                timer_del(s->lens_irq_lower_timer);
            }
            pvc02v_lens_lower_irqs(s);
        }
        for (unsigned i = 0; i < size && (base + i) < 64u; i++) {
            ret |= ((uint64_t)s->lens_bank1[base + i]) << (i * 8u);
        }
        return ret;
    }

    if (size == 1) {
        uint16_t v = pvc02v_lens_read16(s, offset & ~1ULL);
        return (offset & 1u) ? ((v >> 8) & 0xFFu) : (v & 0xFFu);
    }
    if (size == 4) {
        uint16_t lo = pvc02v_lens_read16(s, offset & ~1ULL);
        uint16_t hi = pvc02v_lens_read16(s, (offset & ~1ULL) + 2u);
        return (uint64_t)lo | ((uint64_t)hi << 16);
    }
    return pvc02v_lens_read16(s, offset & ~1ULL);
}

static void pvc02v_lens_write(void *opaque, hwaddr offset, uint64_t value,
                              unsigned size)
{
    PVC02VState *s = opaque;

    if (offset >= 0x20u && offset < 0x60u) {
        unsigned base = (unsigned)(offset - 0x20u);
        for (unsigned i = 0; i < size && (base + i) < 64u; i++) {
            s->lens_bank0[base + i] = (uint8_t)((value >> (i * 8u)) & 0xFFu);
        }
        return;
    }
    if (offset >= 0x60u && offset < 0xA0u) {
        unsigned base = (unsigned)(offset - 0x60u);
        for (unsigned i = 0; i < size && (base + i) < 64u; i++) {
            s->lens_bank1[base + i] = (uint8_t)((value >> (i * 8u)) & 0xFFu);
        }
        return;
    }

    if (size == 1) {
        hwaddr reg = offset & ~1ULL;
        uint16_t cur = pvc02v_lens_read16(s, reg);
        if (offset & 1u) {
            cur = (uint16_t)((cur & 0x00FFu) | (((uint16_t)value & 0xFFu) << 8));
        } else {
            cur = (uint16_t)((cur & 0xFF00u) | ((uint16_t)value & 0xFFu));
        }
        pvc02v_lens_write16(s, reg, cur);
        return;
    }
    if (size == 4) {
        hwaddr reg = offset & ~1ULL;
        pvc02v_lens_write16(s, reg, (uint16_t)(value & 0xFFFFu));
        pvc02v_lens_write16(s, reg + 2u, (uint16_t)((value >> 16) & 0xFFFFu));
        return;
    }
    pvc02v_lens_write16(s, offset & ~1ULL, (uint16_t)(value & 0xFFFFu));
}

static const MemoryRegionOps pvc02v_lens_ops = {
    .read = pvc02v_lens_read,
    .write = pvc02v_lens_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* ---- Initialization ----------------------------------------------------- */

static void pvc02v_lens_init(PVC02VState *s, MemoryRegion *sysmem)
{
    const char *env_lens = getenv("PVC02V_LENS");
    const char *env_trace = getenv("PVC02V_LENS_TRACE");

    s->lens_enabled = (env_lens == NULL || strcmp(env_lens, "0") != 0);
    s->lens_trace = (env_trace != NULL && strcmp(env_trace, "0") != 0);

    if (!s->lens_enabled) {
        if (s->lens_trace) {
            fprintf(stderr, "[lens] disabled via PVC02V_LENS=0\n");
        }
        return;
    }

    s->lens_iris_pos = 0x0300u;
    s->lens_focus_pos = PVC02V_LENS_FOCUS_HOME;
    s->lens_b0f2_retries = 0;
    s->lens_a0b0_active = false;

    s->lens_irq_rx0  = qdev_get_gpio_in(s->gic, PVC02V_IRQ_LENS_RX0);
    s->lens_irq_rx1  = qdev_get_gpio_in(s->gic, PVC02V_IRQ_LENS_RX1);
    s->lens_irq_tx   = qdev_get_gpio_in(s->gic, PVC02V_IRQ_LENS_TX);
    s->lens_irq_done = qdev_get_gpio_in(s->gic, PVC02V_IRQ_LENS_DONE);

    s->lens_irq_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                     pvc02v_lens_irq_tick, s);
    s->lens_irq_lower_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                           pvc02v_lens_irq_lower_cb, s);

    memory_region_init_io(&s->lens_mr, NULL, &pvc02v_lens_ops, s,
                          "pvc02v.lens", PVC02V_LENS_SIZE);
    memory_region_add_subregion_overlap(sysmem, PVC02V_LENS_BASE,
                                        &s->lens_mr, 2);

    if (s->lens_trace) {
        fprintf(stderr, "[lens] virtual M43 lens enabled (%s) at 0x%llX\n",
                PVC02V_LENS_MODEL_NAME, (unsigned long long)PVC02V_LENS_BASE);
    }
}
