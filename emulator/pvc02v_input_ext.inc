/*
 * Panasonic LUMIX DC-GX9 (pvc02v) extended input peripherals:
 *   - External IRQ banks 0 & 1 (0x7F0DD400, 0x7F0DE400)
 *   - Front & Rear rotary dials (40ms virtual pacing)
 *   - Capacitive touchscreen over I2C Bus 2 slave 0x02 + QEMU mouse/wheel input
 *   - Soft power-off switch trigger
 *
 * Included directly inside vcam/pvc02v.c after struct PVC02VState,
 * g_pvc02v_kbd_state, and pvc02v_i2c_update_irq() are defined.
 */

/* ---- External IRQ banks (0x7F0DD400 / 0x7F0DE400) ----------------------- */

static void pvc02v_extirq_update(PVC02VState *s, int bank)
{
    uint32_t pend = s->extirq_raw[bank] & s->extirq_en[bank];

    if (bank == 0) {
        if (s->extirq0_irq0) {
            qemu_set_irq(s->extirq0_irq0, (pend & 0x01u) ? 1 : 0);
        }
    } else if (bank == 1) {
        if (s->extirq1_irq0) {
            qemu_set_irq(s->extirq1_irq0, (pend & 0x01u) ? 1 : 0);
        }
        if (s->extirq1_irq3) {
            qemu_set_irq(s->extirq1_irq3, (pend & 0x08u) ? 1 : 0);
        }
        if (s->extirq1_irq5) {
            qemu_set_irq(s->extirq1_irq5, (pend & 0x20u) ? 1 : 0);
        }
    }
}

static uint64_t pvc02v_extirq_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VExtIrqCtx *ctx = opaque;
    PVC02VState *s = ctx->s;
    int bank = ctx->bank;
    hwaddr reg = offset & ~3ULL;
    unsigned shift = (unsigned)((offset & 3u) * 8u);
    uint32_t v = 0;

    (void)size;
    if (reg <= 0x0Cu) {
        v = s->extirq_cfg[bank][reg >> 2];
    } else if (reg == 0x10u) {
        v = s->extirq_en[bank];
    } else if (reg == 0x14u) {
        v = s->extirq_raw[bank];
    }
    return v >> shift;
}

static void pvc02v_tp_try_fire_irq(PVC02VState *s);

static void pvc02v_extirq_write(void *opaque, hwaddr offset, uint64_t value,
                                unsigned size)
{
    PVC02VExtIrqCtx *ctx = opaque;
    PVC02VState *s = ctx->s;
    int bank = ctx->bank;
    hwaddr reg = offset & ~3ULL;
    unsigned shift = (unsigned)((offset & 3u) * 8u);
    uint32_t mask = (size >= 4) ? 0xFFFFFFFFu : ((1u << (size * 8u)) - 1u);
    uint32_t v = ((uint32_t)value & mask) << shift;
    uint32_t wmask = mask << shift;

    if (reg <= 0x0Cu) {
        uint32_t idx = (uint32_t)(reg >> 2);
        s->extirq_cfg[bank][idx] = (s->extirq_cfg[bank][idx] & ~wmask) | v;
    } else if (reg == 0x10u) {
        s->extirq_en[bank] = (s->extirq_en[bank] & ~wmask) | v;
        pvc02v_extirq_update(s, bank);
        if (bank == 1 && (s->extirq_en[1] & 0x01u) &&
            s->tp_q_count > 0 && s->tp_coalesce_timer) {
            timer_mod_ns(s->tp_coalesce_timer,
                         qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 2LL * SCALE_MS);
        }
    } else if (reg == 0x1Cu) {
        s->extirq_raw[bank] &= ~v;
        pvc02v_extirq_update(s, bank);
    }
}

static const MemoryRegionOps pvc02v_extirq_ops = {
    .read = pvc02v_extirq_read,
    .write = pvc02v_extirq_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* ---- Front & Rear rotary dials (40ms virtual pacing) -------------------- */

static void pvc02v_dial_step_tick(void *opaque)
{
    PVC02VState *s = opaque;
    uint8_t *mod = memory_region_get_ram_ptr(&s->modctl);

    if (mod) {
        if (s->front_dial_queue != 0 &&
            (s->extirq_en[0] & 0x01u) && !(s->extirq_raw[0] & 0x01u)) {
            int32_t step = (s->front_dial_queue > 0) ? 1 : -1;
            s->front_dial_queue -= step;
            mod[0x85080] &= (uint8_t)~(1u << 5);
            if (step > 0) {
                mod[0x81200] |= (uint8_t)(1u << 7);
            } else {
                mod[0x81200] &= (uint8_t)~(1u << 7);
            }
            s->extirq_raw[0] |= 0x01u;
            pvc02v_extirq_update(s, 0);
        }

        if (s->rear_dial_queue != 0 &&
            (s->extirq_en[1] & 0x20u) && !(s->extirq_raw[1] & 0x20u)) {
            int32_t step = (s->rear_dial_queue > 0) ? 1 : -1;
            s->rear_dial_queue -= step;
            mod[0x92040] &= (uint8_t)~(1u << 4);
            if (step > 0) {
                mod[0x85200] |= (uint8_t)(1u << 7);
            } else {
                mod[0x85200] &= (uint8_t)~(1u << 7);
            }
            s->extirq_raw[1] |= 0x20u;
            pvc02v_extirq_update(s, 1);
        }
    }

    if ((s->front_dial_queue != 0 || s->rear_dial_queue != 0) &&
        s->dial_step_timer) {
        timer_mod_ns(s->dial_step_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 40LL * SCALE_MS);
    }
}

static void pvc02v_dial_enqueue(PVC02VState *s, int front_delta, int rear_delta)
{
    if (front_delta != 0) {
        int32_t q = s->front_dial_queue + front_delta;
        if (q > 32) {
            q = 32;
        } else if (q < -32) {
            q = -32;
        }
        s->front_dial_queue = q;
    }

    if (rear_delta != 0) {
        int32_t q = s->rear_dial_queue + rear_delta;
        if (q > 32) {
            q = 32;
        } else if (q < -32) {
            q = -32;
        }
        s->rear_dial_queue = q;
    }

    if ((s->front_dial_queue != 0 || s->rear_dial_queue != 0) &&
        s->dial_step_timer && !timer_pending(s->dial_step_timer)) {
        timer_mod_ns(s->dial_step_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
    }
}

/* ---- Capacitive touchscreen (I2C Bus 2 slave 0x02) ---------------------- */

static void pvc02v_tp_enqueue(PVC02VState *s, uint16_t raw_x, uint16_t raw_y,
                                bool pressed, bool is_edge)
{
    /* Coalesce consecutive non-edge drag moves into the tail entry (never
     * touching the inflight head entry or an edge PRESS/RELEASE entry). */
    if (!is_edge && s->tp_q_count > (s->tp_inflight ? 1u : 0u)) {
        uint8_t last = (uint8_t)((s->tp_q_tail + PVC02V_TP_QSIZE - 1u) %
                                 PVC02V_TP_QSIZE);
        if (!s->tp_q[last].is_edge && s->tp_q[last].pressed == pressed) {
            s->tp_q[last].raw_x = raw_x;
            s->tp_q[last].raw_y = raw_y;
            return;
        }
    }

    if (s->tp_q_count >= PVC02V_TP_QSIZE) {
        /* Keep queue bounded; overwrite tail slot rather than dropping edges. */
        uint8_t last = (uint8_t)((s->tp_q_tail + PVC02V_TP_QSIZE - 1u) %
                                 PVC02V_TP_QSIZE);
        s->tp_q[last].raw_x = raw_x;
        s->tp_q[last].raw_y = raw_y;
        s->tp_q[last].pressed = pressed;
        s->tp_q[last].is_edge = is_edge;
        return;
    }

    s->tp_q[s->tp_q_tail].raw_x = raw_x;
    s->tp_q[s->tp_q_tail].raw_y = raw_y;
    s->tp_q[s->tp_q_tail].pressed = pressed;
    s->tp_q[s->tp_q_tail].is_edge = is_edge;
    s->tp_q_tail = (uint8_t)((s->tp_q_tail + 1u) % PVC02V_TP_QSIZE);
    s->tp_q_count++;
}

static void pvc02v_tp_pack_packet(PVC02VState *s)
{
    s->tp_buf[0] = s->tp_pressed ? 0x01u : 0x03u;
    s->tp_buf[1] = (uint8_t)((s->tp_raw_x >> 4) & 0xFFu);
    s->tp_buf[2] = (uint8_t)((s->tp_raw_y >> 4) & 0xFFu);
    s->tp_buf[3] = (uint8_t)(((s->tp_raw_x & 0x0Fu) << 4) |
                             (s->tp_raw_y & 0x0Fu));
    s->tp_buf[4] = 0;
    s->tp_buf[5] = 0;
    s->tp_buf[6] = 0xFFu;
    memset(&s->tp_buf[7], 0, 5);
    s->tp_buf[12] = 0xFFu;
}

static void pvc02v_tp_try_fire_irq(PVC02VState *s)
{
    int64_t now;
    int64_t min_gap;

    if (s->tp_q_count == 0) {
        s->tp_pending_event = false;
        return;
    }

    now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    /* Watchdogs: recover cleanly if an I2C transfer or touch IRQ stalled. */
    if (s->tp_active && (now - s->tp_active_since_ns) >= 200LL * SCALE_MS) {
        s->tp_active = false;
        s->tp_rx_mode = false;
    }
    if (s->tp_inflight && (now - s->tp_irq_since_ns) >= 200LL * SCALE_MS) {
        s->tp_inflight = false;
        s->tp_q_head = (uint8_t)((s->tp_q_head + 1u) % PVC02V_TP_QSIZE);
        s->tp_q_count--;
        s->extirq_raw[1] &= ~0x01u;
        pvc02v_extirq_update(s, 1);
        if (s->tp_q_count == 0) {
            s->tp_pending_event = false;
            return;
        }
    }

    if ((s->extirq_en[1] & 0x01u) == 0) {
        s->tp_pending_event = true;
        return;
    }

    if (s->tp_active || s->tp_inflight || (s->extirq_raw[1] & 0x01u)) {
        s->tp_pending_event = true;
        if (s->tp_coalesce_timer) {
            timer_mod_ns(s->tp_coalesce_timer, now + 5LL * SCALE_MS);
        }
        return;
    }

    /* Minimum virtual spacing so fast clicks deliver PRESS then RELEASE. */
    min_gap = s->tp_q[s->tp_q_head].pressed ? (15LL * SCALE_MS) : (25LL * SCALE_MS);
    if (s->tp_last_irq_ns > 0 && (now - s->tp_last_irq_ns) < min_gap) {
        s->tp_pending_event = true;
        if (s->tp_coalesce_timer) {
            timer_mod_ns(s->tp_coalesce_timer, s->tp_last_irq_ns + min_gap);
        }
        return;
    }

    s->tp_raw_x = s->tp_q[s->tp_q_head].raw_x;
    s->tp_raw_y = s->tp_q[s->tp_q_head].raw_y;
    s->tp_pressed = s->tp_q[s->tp_q_head].pressed;
    s->tp_inflight = true;
    s->tp_pending_event = false;
    s->tp_last_irq_ns = now;
    s->tp_irq_since_ns = now;
    s->extirq_raw[1] |= 0x01u;
    pvc02v_extirq_update(s, 1);
    if (s->tp_coalesce_timer) {
        timer_mod_ns(s->tp_coalesce_timer, now + 205LL * SCALE_MS);
    }

    if (s->touch_trace) {
        fprintf(stderr, "[touch] irq raw=(%u,%u) pressed=%d q=%u\n",
                (unsigned)s->tp_raw_x, (unsigned)s->tp_raw_y,
                s->tp_pressed ? 1 : 0, (unsigned)s->tp_q_count);
    }
}

static void pvc02v_tp_coalesce_tick(void *opaque)
{
    PVC02VState *s = opaque;

    if (s->tp_q_count > 0 || s->tp_pending_event) {
        pvc02v_tp_try_fire_irq(s);
    }
}

static bool pvc02v_tp_i2c_write(PVC02VI2cCtx *bus, hwaddr offset, uint64_t value)
{
    PVC02VState *s = bus->s;

    if (bus->index != 2) {
        return false;
    }

    if (offset == 4 && ((value & 0xF0u) == 0xF0u)) {
        if ((bus->regs[3] & 0xFEu) == 0x02u) {
            bus->regs[1] = (uint32_t)value & ~0x08u;
            s->tp_active = true;
            s->tp_active_since_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            s->tp_rx_mode = false;
            s->tp_rx_addr_done = false;
            s->tp_rx_pos = 0;
            bus->regs[0] |= 0x10u;
            pvc02v_i2c_update_irq(bus);
            return true;
        }
        s->tp_active = false;
        s->tp_rx_mode = false;
        return false;
    }

    if (!s->tp_active) {
        return false;
    }

    if (offset == 0x08 || offset == 0x0C || offset == 0x10) {
        bus->regs[offset >> 2] = (uint32_t)value;
        return true;
    }

    if (offset == 0x04) {
        bus->regs[1] = (uint32_t)value & ~0x08u;
        if ((value & 0xF0u) == 0xB0u) {
            pvc02v_tp_pack_packet(s);
            s->tp_rx_mode = true;
            s->tp_rx_addr_done = false;
            s->tp_rx_pos = 0;
        }
        return true;
    }

    if (offset == 0x00) {
        uint32_t pending = bus->regs[0] & (uint32_t)value & 0x10u;
        bus->regs[0] = ((uint32_t)value & ~0x10u) | pending;
        pvc02v_i2c_update_irq(bus);

        if (!(value & 0x20u)) {
            bool read_done = (s->tp_rx_mode && s->tp_rx_pos > 0);
            s->tp_active = false;
            s->tp_rx_mode = false;
            bus->regs[0] &= ~0x10u;
            pvc02v_i2c_update_irq(bus);
            if (s->tp_inflight && read_done) {
                s->tp_inflight = false;
                if (s->tp_q_count > 0) {
                    s->tp_q_head = (uint8_t)((s->tp_q_head + 1u) %
                                             PVC02V_TP_QSIZE);
                    s->tp_q_count--;
                }
            }
            if ((s->tp_q_count > 0 || s->tp_pending_event) &&
                s->tp_coalesce_timer) {
                timer_mod_ns(s->tp_coalesce_timer,
                             qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                             5LL * SCALE_MS);
            }
            return true;
        }

        if ((value & 0x100u) && (value & 0x20u)) {
            if (s->tp_rx_mode) {
                if (!s->tp_rx_addr_done) {
                    s->tp_rx_addr_done = true;
                } else {
                    bus->regs[3] = (s->tp_rx_pos < 13) ?
                                   s->tp_buf[s->tp_rx_pos++] : 0xFFu;
                }
            }
            bus->regs[1] &= ~0x08u;
            bus->regs[0] |= 0x10u;
            pvc02v_i2c_update_irq(bus);
            return true;
        }

        return true;
    }

    return false;
}

/* ---- QEMU mouse & scroll wheel input handler ---------------------------- */

static void pvc02v_mouse_event(DeviceState *dev, QemuConsole *src,
                               InputEvent *evt)
{
    PVC02VState *s = g_pvc02v_kbd_state;

    (void)dev;
    (void)src;
    if (!s) {
        return;
    }

    if (evt->type == INPUT_EVENT_KIND_ABS) {
        InputMoveEvent *move = evt->u.abs.data;
        int64_t val = move->value;
        if (val < 0) {
            val = 0;
        } else if (val > 0x7FFF) {
            val = 0x7FFF;
        }
        if (move->axis == INPUT_AXIS_X) {
            if (!s->mouse_pos_valid || s->mouse_abs_x != (int32_t)val) {
                s->mouse_abs_x = (int32_t)val;
                s->mouse_pos_changed = true;
            }
            s->mouse_pos_valid = true;
        } else if (move->axis == INPUT_AXIS_Y) {
            if (!s->mouse_pos_valid || s->mouse_abs_y != (int32_t)val) {
                s->mouse_abs_y = (int32_t)val;
                s->mouse_pos_changed = true;
            }
            s->mouse_pos_valid = true;
        }
    } else if (evt->type == INPUT_EVENT_KIND_BTN) {
        InputBtnEvent *btn = evt->u.btn.data;
        switch (btn->button) {
        case INPUT_BUTTON_LEFT:
            if (btn->down) {
                s->mouse_pressed_in_batch = true;
            }
            if (s->mouse_left_down != btn->down) {
                s->mouse_left_down = btn->down;
                s->mouse_btn_changed = true;
            }
            break;
        case INPUT_BUTTON_WHEEL_UP:
            if (btn->down) {
                pvc02v_dial_enqueue(s, 0, +1);
            }
            break;
        case INPUT_BUTTON_WHEEL_DOWN:
            if (btn->down) {
                pvc02v_dial_enqueue(s, 0, -1);
            }
            break;
        case INPUT_BUTTON_WHEEL_RIGHT:
            if (btn->down) {
                pvc02v_dial_enqueue(s, +1, 0);
            }
            break;
        case INPUT_BUTTON_WHEEL_LEFT:
            if (btn->down) {
                pvc02v_dial_enqueue(s, -1, 0);
            }
            break;
        default:
            break;
        }
    }
}

static void pvc02v_mouse_sync(DeviceState *dev)
{
    PVC02VState *s = g_pvc02v_kbd_state;
    bool btn_changed;
    bool pos_changed;
    bool pressed_in_batch;
    int32_t lcd_x;
    int32_t lcd_y;
    uint16_t raw_x;
    uint16_t raw_y;

    (void)dev;
    if (!s) {
        return;
    }

    btn_changed = s->mouse_btn_changed;
    pos_changed = s->mouse_pos_changed;
    pressed_in_batch = s->mouse_pressed_in_batch;
    s->mouse_btn_changed = false;
    s->mouse_pos_changed = false;
    s->mouse_pressed_in_batch = false;

    if (!s->mouse_pos_valid) {
        return;
    }
    if (!btn_changed && !pressed_in_batch && !(s->mouse_left_down && pos_changed)) {
        return;
    }

    if (s->lcd_crop) {
        lcd_x = (int32_t)(((int64_t)s->mouse_abs_x * 863 + 0x3FFF) / 0x7FFF);
        lcd_y = (int32_t)(((int64_t)s->mouse_abs_y * 479 + 0x3FFF) / 0x7FFF);
    } else {
        lcd_x = (int32_t)(((int64_t)s->mouse_abs_x * 1279 + 0x3FFF) / 0x7FFF);
        lcd_y = (int32_t)(((int64_t)s->mouse_abs_y * 719 + 0x3FFF) / 0x7FFF);
    }
    if (lcd_x < 0) {
        lcd_x = 0;
    } else if (lcd_x > 863) {
        lcd_x = 863;
    }
    if (lcd_y < 0) {
        lcd_y = 0;
    } else if (lcd_y > 479) {
        lcd_y = 479;
    }

    /* Forward live mouse/touch events to NOVA IO mailbox @ 0x11518000 when present.
     * When NOVA menu owns touch (nova_owns_touch != 0), consume the click so
     * stock GX9 UI behind NOVA does not receive it. */
    if (s->ram_ptr && 0x01518020u <= PVC02V_RAM_SIZE) {
        uint8_t *io = s->ram_ptr + 0x01518000u; /* alias1: 0x11518000 -> 0x01518000 */
        uint32_t magic = 0x4843544Eu; /* "NTCH" */
        uint32_t seq = 0, owns = 0;
        uint16_t ux = (uint16_t)lcd_x, uy = (uint16_t)lcd_y;
        uint8_t down = s->mouse_left_down ? 1u : 0u;
        memcpy(&seq, io + 4, 4);
        memcpy(&owns, io + 16, 4);
        seq++;
        memcpy(io + 0, &magic, 4);
        memcpy(io + 8, &ux, 2);
        memcpy(io + 10, &uy, 2);
        io[12] = down;
        memcpy(io + 4, &seq, 4);
        if (owns != 0u) {
            return;
        }
    }

    raw_x = (uint16_t)(863 - lcd_x);
    raw_y = (uint16_t)(479 - lcd_y);
    if (pressed_in_batch && !s->mouse_left_down) {
        /* Both DOWN and UP arrived before sync (e.g. Cocoa window-reentry click). */
        pvc02v_tp_enqueue(s, raw_x, raw_y, true, true);
        pvc02v_tp_enqueue(s, raw_x, raw_y, false, true);
    } else {
        pvc02v_tp_enqueue(s, raw_x, raw_y, s->mouse_left_down, btn_changed);
    }
    pvc02v_tp_try_fire_irq(s);
}

static const QemuInputHandler pvc02v_mouse_handler = {
    .name  = "pvc02v-touch",
    .mask  = INPUT_EVENT_MASK_BTN | INPUT_EVENT_MASK_ABS,
    .event = pvc02v_mouse_event,
    .sync  = pvc02v_mouse_sync,
};

/* ---- Soft power-off switch ---------------------------------------------- */

static void pvc02v_trigger_soft_poweroff(PVC02VState *s)
{
    uint8_t *mod = memory_region_get_ram_ptr(&s->modctl);

    if (mod && (mod[0x93080] & 0x20u) == 0) {
        s->soft_poweroff_pmic_424_seen = false;
        s->soft_poweroff_scheduled = false;
        s->soft_poweroff_41c_ticks = 0;
        mod[0x93080] |= 0x20u;
    }
    fprintf(stderr,
            "[power] ON/OFF switch -> OFF (flushing settings to NAND...)\n");
}

/* ---- Initialization ----------------------------------------------------- */

static void pvc02v_input_ext_init(PVC02VState *s, MemoryRegion *sysmem)
{
    s->touch_trace = (getenv("PVC02V_TOUCH_TRACE") != NULL &&
                      strcmp(getenv("PVC02V_TOUCH_TRACE"), "0") != 0);

    s->extirq0_irq0 = qdev_get_gpio_in(s->gic, 160 - 32);
    s->extirq1_irq0 = qdev_get_gpio_in(s->gic, 168 - 32);
    s->extirq1_irq3 = qdev_get_gpio_in(s->gic, 171 - 32);
    s->extirq1_irq5 = qdev_get_gpio_in(s->gic, 173 - 32);

    s->extirq_ctx[0].s = s;
    s->extirq_ctx[0].bank = 0;
    memory_region_init_io(&s->extirq_mr[0], NULL, &pvc02v_extirq_ops,
                          &s->extirq_ctx[0], "pvc02v.extirq0", 0x20);
    memory_region_add_subregion_overlap(sysmem, 0x7F0DD400ULL,
                                        &s->extirq_mr[0], 2);

    s->extirq_ctx[1].s = s;
    s->extirq_ctx[1].bank = 1;
    memory_region_init_io(&s->extirq_mr[1], NULL, &pvc02v_extirq_ops,
                          &s->extirq_ctx[1], "pvc02v.extirq1", 0x20);
    memory_region_add_subregion_overlap(sysmem, 0x7F0DE400ULL,
                                        &s->extirq_mr[1], 2);

    s->dial_step_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                      pvc02v_dial_step_tick, s);
    s->tp_coalesce_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                        pvc02v_tp_coalesce_tick, s);

    if (getenv("PVC02V_NO_TOUCH") == NULL ||
        strcmp(getenv("PVC02V_NO_TOUCH"), "0") == 0) {
        s->mouse_state = qemu_input_handler_register(NULL,
                                                     &pvc02v_mouse_handler);
        qemu_input_handler_activate(s->mouse_state);
    }
}
