/* V1.5 diagnostic build only. Single writer in nova_tick. Do not call the
 * stock queue consumer or change timer, lens or stabilizer registers. */
enum { IS_SLOTS = 2048, IS_AFTER = 100 };

typedef struct {
    uint32_t seq, clock, flags;
    int32_t lens_x, lens_y;
    uint32_t shutter;
    int16_t body[19];
    uint16_t limits[4], focal_x2, issued, lens_id;
    uint8_t keys, mask, mode, stable, cursor, cursor_end;
    uint8_t pending, nd, enabled, dial;
    uint16_t view;
    uint32_t flags_end, clock_end;
} gx9_is_row;

typedef struct {
    uint32_t serial, ticks;
    struct { uint32_t first, last, count; } saved[2];
    uint32_t reserved[248];
    gx9_is_row bank[2][IS_SLOTS];
} gx9_is_log;

_Static_assert(sizeof(gx9_is_row) == 96, "IS record layout");
_Static_assert(offsetof(gx9_is_log, bank) == 1024, "IS page alignment");
/* Reserve within the loader's zero-filled BSS. Access only through the
 * uncached DDR alias so USB can retrieve a completed bank after a shot. */
gx9_is_log gx9_is_trace __attribute__((aligned(1024)));

__attribute__((noinline)) void gx9_is_sample(void)
{
    static uint32_t seq, first, last, serial;
    volatile gx9_is_log *log = (volatile gx9_is_log *)
        ((uintptr_t)&gx9_is_trace | 0x10000000u);
    /* Same free-running down-counter as 041F2F66 -> 041D2D88(1). */
    if (*(volatile const uint32_t *)0x05eca9f4u != 0x7f020020u) return;
    volatile const uint32_t *clock = (volatile const uint32_t *)0x7f020024u;
    uint32_t start = *clock;
    uint32_t bank = serial & 1u;
    volatile gx9_is_row *r = &log->bank[bank][seq % IS_SLOTS];
    r->seq = ++seq;
    r->clock = start;
    uint32_t flags = *(volatile const uint32_t *)0x05fa2dc8u;
    r->flags = flags;
    r->keys = *(volatile const uint8_t *)0x062191a8u & 3u;
    r->mask = *(volatile const uint32_t *)0x05fa2dd0u;
    r->mode = *(volatile const uint32_t *)0x05fa2dd4u;
    r->stable = *(volatile const uint8_t *)0x05fa2dceu;
    for (unsigned i = 0; i < 4; ++i)
        r->limits[i] = ((volatile const uint16_t *)0x05fa2e22u)[i];

    /* The cursor points to the NEXT slot. Keep both cursor reads so the
     * decoder can exclude samples taken across a producer update. */
    unsigned cursor = *(volatile const uint8_t *)0x05fa2e5du;
    r->cursor = cursor;
    unsigned slot = cursor ? cursor - 1u : 29u;
    for (unsigned i = 0; i < 19; ++i)
        r->body[i] = cursor < 30u ?
            ((volatile const int16_t *)0x05fa2e60u)[19u * slot + i] : 0;
    r->cursor_end = *(volatile const uint8_t *)0x05fa2e5du;
    r->lens_x = *(volatile const int32_t *)0x06350228u;
    r->lens_y = *(volatile const int32_t *)0x0635022cu;
    r->lens_id = *(volatile const uint16_t *)0x063501b8u;
    r->focal_x2 = *(volatile const uint16_t *)0x063501b4u;
    r->enabled = *(volatile const uint8_t *)0x06352e24u;
    r->dial = GX9_MODE;
    r->view = *(volatile const uint16_t *)0x05ec0b4cu;
    r->shutter = *(volatile const uint32_t *)0x03eb5a04u;
    r->nd = g_nd_frames;
    r->issued = *(volatile const uint16_t *)0x0614445cu;
    r->pending = *(volatile const uint32_t *)0x05ec985cu;
    uint32_t end = *(volatile const uint32_t *)0x05fa2dc8u;
    r->flags_end = end;
    r->clock_end = *clock;
    log->ticks++;

    /* Extend across ND inter-frame gaps. Publish only after a quiet tail.
     * The next exposure uses the other bank, leaving this one readable. */
    if (((flags | end) & 0x200u) || gx9_nd_remaining(g_nd_frames)) {
        if (!first) first = seq;
        last = seq;
    }
    if (!first || seq - last < IS_AFTER) return;
    log->saved[bank].first = first;
    log->saved[bank].last = last;
    log->saved[bank].count = seq;
    __asm__ volatile ("dmb sy" ::: "memory");
    log->serial = ++serial;
    seq = first = last = 0;
}
