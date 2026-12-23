/* GX9 V1.5. Use completed gyro slots between tracker callbacks. Never
 * advance the stock cursor, write lens/IS state or wait for a fresh sample.
 * Only the DG 12-35 has reference measurements for these provisional limits. */
enum { ND_IDLE, ND_WATCH, ND_SOURCE, ND_GAP, ND_MOTION, ND_QUIET };
typedef struct {
    uint32_t state, slots, veto, peak, total, cursor, clock, focal;
    int32_t sum[3], low[3], high[3];
    uint32_t prep_slots, prep_peak, prep_total;
    uint16_t regions[7];  /* original 12-zone mask before XY compaction */
} nd_still_log;
volatile nd_still_log gx9_nd_still_trace;

static void gx9_nd_still_span(unsigned axis, int v, int first, unsigned limit)
{
    volatile nd_still_log *s = &gx9_nd_still_trace;
    if (first || v < s->low[axis]) s->low[axis] = v;
    if (first || v > s->high[axis]) s->high[axis] = v;
    if ((uint32_t)s->high[axis] - (uint32_t)s->low[axis] > limit) s->state = ND_MOTION;
}

static void gx9_nd_still_sample(unsigned frame)
{
    volatile nd_still_log *s = &gx9_nd_still_trace;
    if (s->state != ND_WATCH) return;
    unsigned focal = *(volatile const uint16_t *)0x063501b4u;
    if (GX9_MODE != 0x10u || *(volatile const uint8_t *)0x06352e24u != 1 ||
        *(volatile const uint16_t *)0x063501b8u != 0x1033 ||
        focal < 24 || focal > 70 || (frame && focal != s->focal) ||
        *(volatile const uint32_t *)0x05eca9f4u != 0x7f020020u) {
        s->state = ND_SOURCE;
        return;
    }
    volatile const uint8_t *next = (volatile const uint8_t *)0x05fa2e5du;
    unsigned cur = *next, now = *(volatile const uint32_t *)0x7f020024u;
    if (cur >= 30) { s->state = ND_GAP; return; }
    if (frame) {
        /* 1.6875 MHz down-counter, about 32 ms per slot. Reject stalls,
         * ambiguous full wraps and cursor changes during the bounded copy. */
        unsigned count = (cur + 30 - s->cursor) % 30;
        unsigned dt = s->clock - now;
        if (!count || count > 24 || dt < 54000 || dt > 1350000 ||
            gx9_nd_abs((int)dt - (int)count*54000) > 108000) {
            s->state = ND_GAP;
            return;
        }
        for (unsigned j = 0; j < count; ++j) {
            unsigned slot = (s->cursor+j) % 30;
            volatile const int16_t *r = (volatile const int16_t *)0x05fa2e60u + slot*19;
            if (!(r[12] | r[13] | r[14])) { s->state = ND_SOURCE; return; }
            /* Keep absolute motion before averaging. Opposing samples in
             * one slot can cancel even when the camera is shaking. */
            for (unsigned a = 0; a < 3; ++a) {
                int bias = r[12+a], sum = 0;
                unsigned total = 0;
                for (unsigned i = 0; i < 4; ++i) {
                    int v = r[4*a+i] - bias;
                    unsigned mag = gx9_nd_abs(v);
                    if (mag > s->peak) s->peak = mag;
                    sum += v;
                    total += mag;
                }
                s->sum[a] += sum;
                s->total += total;
            }
            gx9_nd_still_span(2, r[18], !s->slots, 2);
            ++s->slots;
        }
        if (*next != cur) { s->state = ND_GAP; return; }
        /* Keep the first interval in the motion guards, but log it separately. */
        if (frame == 1) {
            s->prep_slots = s->slots;
            s->prep_peak = s->peak;
            s->prep_total = s->total;
        }
        /* Exclude the settling frame from the lens excursion. */
        for (unsigned a = 0; a < 2; ++a) {
            int v = ((volatile const int32_t *)0x06350228u)[a];
            gx9_nd_still_span(a, v, frame == 1, 128);
        }
    }
    s->cursor = cur;
    s->clock = now;
    s->focal = focal;
}

/* A low gyro reading alone cannot rule out translation. Require a persistent
 * large shift AND independent near-stationary votes on the affected axis.
 * Preserve the other axis and the R13 two-layer decision. */
static unsigned gx9_nd_still_veto(unsigned n)
{
    volatile nd_still_log *s = &gx9_nd_still_trace;
    if (s->state != ND_WATCH) return 0;
    unsigned k = s->slots;
    if (k < 5 || !s->total) { s->state = ND_GAP; return 0; }
    s->state = ND_MOTION;
    if (s->peak > 6 || s->total > 14*k) return 0;
    for (unsigned a = 0; a < 3; ++a)
        if ((unsigned)gx9_nd_abs(s->sum[a]) > 2*k+8) return 0;
    int quiet = s->total <= 12*k;
    if (quiet) s->state = ND_QUIET;
    if (gx9_nd_align_trace.valid != (1u<<(n-1))-1u) return 0;
    unsigned axis = 1;
    for (unsigned i = 1; i < n; ++i)
        if (gx9_nd_abs(gx9_nd_align_trace.delta[i][0]) >= 192) axis = 0;
    int first = gx9_nd_align_trace.delta[1][axis];
    unsigned hits = 0, common = 0xfff, directions = 0;
    int uniform = 1;
    for (unsigned i = 0; i < n-1; ++i) {
        int d = gx9_nd_align_trace.delta[i+1][axis];
        unsigned m = gx9_nd_align_trace.usable[i], anchors = 0;
        if (m < 8 || m > 12 ||
            gx9_nd_abs(gx9_nd_align_trace.delta[i+1][1-axis]) > 96) return 0;
        if (gx9_nd_abs(d) < 192 || gx9_nd_abs(d-first) > 96) uniform = 0;
        if (d >= 192) directions |= 1;
        if (d <= -192) directions |= 2;
        unsigned regions = s->regions[i], fixed = 0;
        for (unsigned j = 0; j < m; ++j) {
            const volatile int16_t *v = gx9_nd_align_trace.xy[i][j];
            unsigned bit = regions & (0u - regions);
            regions ^= bit;
            if (gx9_nd_abs(v[1-axis]) > 192) continue;
            if (gx9_nd_abs(v[axis]) <= 64) ++anchors;
            if (gx9_nd_abs(v[axis]) <= 32) fixed |= bit;
        }
        common &= fixed;
        hits += n == 2 ? anchors : !!anchors;
    }
    if (quiet && uniform && hits >= 2) return 1u << axis;  /* R14 */
    /* Require two identical region IDs throughout. Relax only one guard:
     * a small excess in total motion OR a clear change of direction. */
    if (n < 4 || !(common & (common-1u))) return 0;
    if (!uniform && !(quiet && directions == 3)) return 0;
    s->state = ND_QUIET;
    return 1u << axis;
}
