/* GX9 V1.5. The shutter task and the M5 selector must agree on this group
 * even if the dial or the menu changes while the frames are in flight. */
static volatile uint32_t g_nd_group_frames;
enum { ND_HANDHELD, ND_TRIPOD, ND_BACKGROUND };
int gx9_nd_align_mode;

/* One group at a time, from the first tracker result through synchronous M5.
 * seen counts physical inputs. Bit i matches exposures i+2 and i+3
 * (one-based). No displacement from the settling frame enters the path. */
volatile struct {
    uint32_t handheld, seen, valid, applied, clipped;
    int16_t delta[8][2];
    /* Intersect x_candidate with valid after M5 to see accepted X-only pairs.
     * The stock six-frame table loses the last three pairs of an ND8 group. */
    uint32_t x_candidate;
    uint8_t usable[7];
    int16_t xy[7][12][2];
    /* valid/delta retain the handheld result, including Y. A nonzero
     * bg_mask replaces the X path, with zero motion for unsupported pairs. */
    uint32_t background, bg_mask;
#ifndef GX9_IS_TEST
    uint32_t recover_enabled, recovered;
#endif
} gx9_nd_align_trace;
__attribute__((used)) volatile int16_t gx9_nd_shifts[10][2];

static int gx9_nd_abs(int x) { return x < 0 ? -x : x; }
#ifndef GX9_IS_TEST
#include "gx9_nd_still.inc"
#endif

void gx9_nd_group_start(uint32_t type)
{
    g_nd_group_frames = type == 0x700u ? gx9_nd_requested_frames() : 0;
    int mode = gx9_nd_align_mode;
    gx9_nd_align_trace.handheld = g_nd_group_frames && (mode == ND_HANDHELD || mode == ND_BACKGROUND);
    gx9_nd_align_trace.background = g_nd_group_frames == 8 && mode == ND_BACKGROUND;
    gx9_nd_align_trace.bg_mask = 0;
    gx9_nd_align_trace.seen = gx9_nd_align_trace.valid = 0;
    gx9_nd_align_trace.applied = gx9_nd_align_trace.clipped = 0;
    gx9_nd_align_trace.x_candidate = 0;
    for (unsigned i = 0; i < 7; ++i) gx9_nd_align_trace.usable[i] = 0;
#ifndef GX9_IS_TEST
    gx9_nd_align_trace.recover_enabled = gx9_nd_align_trace.handheld && GX9_MODE == 0x10u;
    gx9_nd_align_trace.recovered = 0;
    gx9_nd_still_trace = (nd_still_log){
        .state = gx9_nd_align_trace.recover_enabled && mode == ND_BACKGROUND ? ND_WATCH : ND_IDLE
    };
#endif
}

static uint32_t gx9_nd_group_frames(void)
{
    return g_nd_group_frames;
}

/* Only capture-side limits include the first, settling exposure. */
static uint32_t gx9_nd_capture_frames(void)
{
    uint32_t n = gx9_nd_group_frames();
    return n ? n + 1u : 0;
}

/* 041905C6 checks the completed count, then the next frame's one-based
 * index. Keep the stock early-stop, IPC and cleanup paths for both checks. */
static uint32_t gx9_nd_frame_limit(uint32_t type)
{
    uint32_t stock = ((uint32_t (*)(uint32_t))0x041921bfu)(type);
    uint32_t n = gx9_nd_capture_frames();
    return stock == 6u && n ? n : stock;
}

/* Same 12 regions, quality tests and invalid code as 041BB3A0/041C6682.
 * A 2D translation needs joint support for both component medians. */
static void gx9_nd_track_pair(const int16_t *raw, unsigned frame)
{
    int16_t x[12], y[12], sx[12], sy[12];
    int k = 0;
#ifndef GX9_IS_TEST
    unsigned regions = 0;
#endif
    for (int i = 0; i < 12; ++i, raw += 16) {
        int cost = raw[9];
        if (raw[4] == 4095 || raw[5] == 4095 || raw[8] < 320 ||
            23 * cost > 8 * raw[8] ||
            (raw[11] - cost < 9 && raw[12] - cost < 9) ||
            (raw[13] - cost < 18 && raw[14] - cost < 18)) continue;
#ifndef GX9_IS_TEST
        regions |= 1u << i;
#endif
        x[k] = raw[4];
        y[k] = raw[5];
        gx9_nd_align_trace.xy[frame-1][k][0] = x[k];
        gx9_nd_align_trace.xy[frame-1][k][1] = y[k];
        int j = k;
        while (j && sx[j-1] > x[k]) { sx[j] = sx[j-1]; --j; }
        sx[j] = x[k];
        j = k;
        while (j && sy[j-1] > y[k]) { sy[j] = sy[j-1]; --j; }
        sy[j] = y[k];
        ++k;
    }
    gx9_nd_align_trace.usable[frame-1] = (uint8_t)k;
#ifndef GX9_IS_TEST
    gx9_nd_still_trace.regions[frame-1] = (uint16_t)regions;
#endif
    if (k < 4) return;
    int dx = (sx[(k-1)/2] + sx[k/2]) / 2;
    int dy = (sy[(k-1)/2] + sy[k/2]) / 2;
    if (dx <= -768 || dx >= 768 || dy <= -768 || dy >= 768) return;
    int agree = 0;
    for (int i = 0; i < k; ++i)
        if ((unsigned)(x[i]-dx+96) <= 192 && (unsigned)(y[i]-dy+96) <= 192) ++agree;
    int x_only = agree < 4 || agree * 2 <= k;
    if (x_only) {
        /* Separate X from the stationary band. At most one usable region
         * may disagree, and four X supporters must also see near-zero Y. */
        if (k < 9 || (dx >= -192 && dx <= 192) || dy < -96 || dy > 96) return;
        int horizontal = 0, flat = 0;
        for (int i = 0; i < k; ++i) {
            if ((unsigned)(x[i]-dx+96) > 192) continue;
            ++horizontal;
            if ((unsigned)(y[i]+96) <= 192) ++flat;
        }
        if (horizontal < 9 || horizontal < k-1 || flat < 4) return;
        dy = 0;
    }
    /* Median deviation <= 48 on the selected axes. Large Y retains the
     * original 9-zone, 80% joint vote. Saturating above 96 preserves the test. */
    if (x_only || dy <= -384 || dy >= 384) {
        if (!x_only && (agree < 9 || 5 * agree < 4 * k)) return;
        for (int i = 0; i < k; ++i) {
            int a = x[i] - dx, b = x_only ? 0 : y[i] - dy;
            if (a < 0) a = -a;
            if (b < 0) b = -b;
            int d = a > b ? a : b;
            if (d > 96) d = 97;
            int j = i;
            while (j && sx[j-1] > d) { sx[j] = sx[j-1]; --j; }
            sx[j] = (int16_t)d;
        }
        if (sx[(k-1)/2] + sx[k/2] > 96) return;
    }
    gx9_nd_align_trace.delta[frame][0] = (int16_t)dx;
    gx9_nd_align_trace.delta[frame][1] = (int16_t)dy;
    if (x_only) gx9_nd_align_trace.x_candidate |= 1u << (frame-1);
    else gx9_nd_align_trace.valid |= 1u << (frame-1);
}

/* Drain every tracker result, but keep only the five adjacent pairs the
 * six-frame selector expects. 041BB3DC saturates the counter after writing. */
static uint32_t gx9_nd_motion_result(void *raw, uint32_t count)
{
    uint32_t rc = ((uint32_t (*)(void *, uint32_t))0x041f01cdu)(raw, count);
    unsigned slot = *(volatile uint16_t *)0x05ecdf88u;
    unsigned n = gx9_nd_capture_frames();
    /* A trailing drain can run after the last frame. Ignore this extra result. */
    unsigned frame = gx9_nd_align_trace.seen;
    if (gx9_nd_align_trace.handheld && frame < n) {
        if (slot != (frame < 6 ? frame : 6) || count != 12 ||
            !*(volatile uint32_t *)0x05ecdf8cu) {
            gx9_nd_align_trace.handheld = 0;
        } else {
#ifndef GX9_IS_TEST
            gx9_nd_still_sample(frame);
#endif
            if (frame > 1 && rc) gx9_nd_track_pair(raw, frame - 1);
            gx9_nd_align_trace.seen = frame + 1;
        }
    }
    if (n > 6u && slot >= 6u)
        return 0;
    return rc;
}

/* 041BB284 initializes this scratch block on every M5 selection. Bound the
 * number of inputs to the current group, keeping all six displacement slots. */
static uint32_t gx9_nd_candidates(uint8_t *input, void *result)
{
    uint32_t n = gx9_nd_capture_frames();
    if (n && n < 6u && (uintptr_t)input == 0x06351078u &&
        (uintptr_t)result == 0x06351004u && input[14] == 6 && input[15] == 0)
        input[14] = (uint8_t)n;
    return ((uint32_t (*)(uint8_t *, void *))0x041c6bf9u)(input, result);
}

/* The stock loop reads one displacement per list item, even on a short
 * group. Its local crop array has ten entries, but params+0x22 is scale,
 * not a seventh pair. Only redirect the current ND task's shift source.
 * At 041E8A26 r3 still holds the height delta. Recreate LR = delta/2
 * from 041E8A1A since the BL used to enter this shim overwrites LR. */
static uint8_t *volatile g_nd8_params;
__attribute__((naked)) static void gx9_nd_shift_source(void)
{
    __asm__("push {lr}\n\t"
            "asr.w lr, r3, #1\n\t"
            "ldr r3, =g_nd8_params\n\t"
            "ldr r3, [r3]\n\t"
            "cmp r3, r9\n\t"
            "ite eq\n\t"
            "ldreq r3, =gx9_nd_shifts\n\t"
            "addne.w r3, r9, #10\n\t"
            "pop {pc}\n\t.ltorg");
}

/* Median of 1..12 signed tracker values, rounding even counts toward zero. */
static int gx9_nd_median(int16_t *v, int n)
{
    for (int i = 1; i < n; ++i) {
        int j = i, x = v[i];
        while (j && v[j-1] > x) { v[j] = v[j-1]; --j; }
        v[j] = (int16_t)x;
    }
    return (v[(n-1)/2] + v[n/2]) / 2;
}

#ifndef GX9_IS_TEST
/* After capture, try each measured XY as a center for an unresolved pair.
 * Never replace a valid translation or infer motion from neighboring pairs. */
static void gx9_nd_recover_pair(unsigned i)
{
    int k = gx9_nd_align_trace.usable[i];
    if (k < 7 || k > 12) return;
    const volatile int16_t (*v)[2] = gx9_nd_align_trace.xy[i];
    unsigned best = 0, tied = 0;
    int votes = 0;
    for (int a = 0; a < k; ++a) {
        int x = v[a][0], y = v[a][1], count = 0;
        unsigned mask = 0;
        for (int b = 0; b < k; ++b) {
            if (gx9_nd_abs(v[b][0]-x) > 96 || gx9_nd_abs(v[b][1]-y) > 96) continue;
            mask |= 1u << b;
            ++count;
        }
        if (count > votes) { best = mask; votes = count; tied = 0; }
        else if (count == votes && mask != best) tied = 1;
    }
    if (tied || 2*votes <= k) return;
    int16_t x[12], y[12];
    int n = 0;
    for (int a = 0; a < k; ++a) {
        if (best & (1u << a)) {
            x[n] = v[a][0];
            y[n++] = v[a][1];
        } else {
            /* Three coherent outliers can be a second moving layer. */
            int other = 0;
            for (int b = 0; b < k; ++b)
                if (!(best & (1u << b)) && gx9_nd_abs(v[b][0]-v[a][0]) <= 96 &&
                    gx9_nd_abs(v[b][1]-v[a][1]) <= 96) ++other;
            if (other >= 3) return;
        }
    }
    int dx = gx9_nd_median(x,n), dy = gx9_nd_median(y,n);
    /* A weak match is only useful for moderate motion (2 to <12 pixels). */
    if (gx9_nd_abs(dx) >= 192 || gx9_nd_abs(dy) >= 384 ||
        (gx9_nd_abs(dx) < 32 && gx9_nd_abs(dy) < 64)) return;
    for (int a = 0; a < k; ++a) {
        int agree = gx9_nd_abs(v[a][0]-dx) <= 96 && gx9_nd_abs(v[a][1]-dy) <= 96;
        if (agree != !!(best & (1u << a))) return;
    }
    gx9_nd_align_trace.delta[i+1][0] = (int16_t)dx;
    gx9_nd_align_trace.delta[i+1][1] = (int16_t)dy;
    gx9_nd_align_trace.valid |= 1u << i;
    gx9_nd_align_trace.recovered |= 1u << i;
}
#endif

/* Find a second horizontal motion separated from the majority. The two
 * layers should share vertical camera movement. Use the stored regions
 * after capture, so the shutter task has no extra sorting to do. */
static int gx9_nd_bg_pair(unsigned i, int16_t *other, int16_t *main)
{
    int n = gx9_nd_align_trace.usable[i];
    if (n < 8 || n > 12) return 0;
    const volatile int16_t (*v)[2] = gx9_nd_align_trace.xy[i];
    int16_t a[12], b[12];
    for (int j = 0; j < n; ++j) { a[j] = v[j][0]; b[j] = v[j][1]; }
    int x = gx9_nd_median(a, n), y = gx9_nd_median(b, n);
    if (gx9_nd_abs(x) >= 768 || gx9_nd_abs(y) > 192) return 0;
    int m = 0, k = 0;
    for (int j = 0; j < n; ++j) {
        int u = v[j][0], d = gx9_nd_abs(u - x);
        if (d <= 96) a[m++] = (int16_t)u;
        if (d >= 192 && gx9_nd_abs(v[j][1] - y) <= 128 && gx9_nd_abs(u) < 768)
            b[k++] = (int16_t)u;
    }
    if (2*m <= n || k < 2) return 0;
    int mid = gx9_nd_median(b, k), tight = 0;
    for (int j = 0; j < k; ++j)
        if (gx9_nd_abs(b[j] - mid) <= 64) b[tight++] = b[j];
    if (tight < 2 || 2*tight <= k) return 0;
    *other = (int16_t)gx9_nd_median(b, tight);
    *main = (int16_t)gx9_nd_median(a, m);
    return gx9_nd_abs(*main) < 768 && gx9_nd_abs(*other - *main) >= 192;
}

/* ND8 only. Trust the smaller region group when its cumulative absolute
 * movement is less than half the majority's on at least five consistent
 * pairs. A zero mask keeps the whole original handheld trajectory. */
static unsigned gx9_nd_background(int16_t *other)
{
    int16_t main[7], diff[7];
    unsigned mask = 0;
    int n = 0;
    for (unsigned i = 0; i < 7; ++i) {
        if (!gx9_nd_bg_pair(i, &other[i], &main[i])) continue;
        mask |= 1u << i;
        diff[n++] = main[i] - other[i];
    }
    if (n < 5) return 0;
    int delta = gx9_nd_median(diff, n), small = 0, large = 0;
    for (unsigned i = 0; i < 7; ++i) {
        if (!(mask & (1u << i))) continue;
        if (gx9_nd_abs(main[i] - other[i] - delta) > 96) {
            mask &= ~(1u << i);
            --n;
        } else {
            small += gx9_nd_abs(other[i]);
            large += gx9_nd_abs(main[i]);
        }
    }
    return n >= 5 && 2*small < large ? mask : 0;
}

/* 041BB274 sets both scales to 2, but full-size calibration (shots 1166-71)
 * gives 16 raw units per source pixel on X and 32 on Y. Keep the original
 * conversion for other sizes. An untrusted pair adds no motion.
 * Mirror 041E89EE's even expansion and Q10 gain. Fit the path inside the
 * existing crop, leaving slot zero unused for the settling frame. */
static void gx9_nd_align(const uint32_t *list, const uint8_t *params, unsigned n)
{
    unsigned zoom = *(const uint16_t *)(params + 0x22);
    const uint16_t *src = (const uint16_t *)(list + 0x60/4);
    const uint16_t *dst = (const uint16_t *)(params + 0x6c);
    if (!gx9_nd_align_trace.handheld || gx9_nd_align_trace.seen != n + 1u ||
        zoom <= 4096 || zoom > 8192) return;
    for (unsigned a = 0; a < 2; ++a)
        if (!src[a] || !dst[a] || dst[a] > src[a] || src[a] > 8192 || (dst[a] & 1)) return;
    /* The tracker runs before the output size is available. */
    int full = dst[0] == 5184 && dst[1] == 3888;
    if (full) gx9_nd_align_trace.valid |= gx9_nd_align_trace.x_candidate;
    int16_t bg_x[7];
    unsigned bg = 0;
    if (full && n == 8 && gx9_nd_align_trace.background)
        bg = gx9_nd_background(bg_x);
    gx9_nd_align_trace.bg_mask = bg;
    unsigned veto = 0;
#ifndef GX9_IS_TEST
    if (full && !bg && gx9_nd_align_trace.recover_enabled) {
        veto = gx9_nd_still_veto(n);
        if (gx9_nd_still_trace.state != ND_QUIET)
            for (unsigned i = 0; i < n-1; ++i)
                if (!(gx9_nd_align_trace.valid & (1u << i))) gx9_nd_recover_pair(i);
    }
    gx9_nd_still_trace.veto = veto;
#endif
    if (!gx9_nd_align_trace.valid && !bg) return;
    for (unsigned a = 0; a < 2; ++a) {
        if (veto & (1u << a)) continue;
        unsigned use_bg = a == 0 && bg;
        unsigned mask = use_bg ? bg : gx9_nd_align_trace.valid;
        int factor = (a == 0 && full) ? 2 : 1;
        int expanded = (dst[a] * zoom >> 12) & ~1u;
        int margin = (expanded - dst[a]) / 2;
        int gain = (expanded << 10) / src[a];
        if (!margin || !gain) continue;
        int path[8], sum = 0, lo = 0, hi = 0;
        for (unsigned i = 0; i < n; ++i) {
            if (i && (mask & (1u << (i-1))))
                sum += (use_bg ? bg_x[i-1] : gx9_nd_align_trace.delta[i][a]) * factor;
            path[i] = (sum * gain + 16384) >> 15;
            if (path[i] < lo) lo = path[i];
            if (path[i] > hi) hi = path[i];
        }
        int center = (lo + hi) / 2;
        for (unsigned i = 0; i < n; ++i) {
            int d = path[i] - center;
            if (d < -margin || d > margin) {
                gx9_nd_align_trace.clipped |= 1u << i;
                d = d < 0 ? -margin : margin;
            }
            /* Ceil division reverses the ISP's signed floor(pixel * gain/4096). */
            gx9_nd_shifts[i+1][a] = (int16_t)((d * 4096 + (d > 0 ? gain-1 : 0)) / gain);
            if (d) gx9_nd_align_trace.applied |= 1u << i;
        }
    }
}

/* 041DC192 passes the actual list and a task-local copy of the selector.
 * Keep the requested count independent of registration. A short list can point
 * past the last valid image even before the stock end-index clamp. */
static volatile uint8_t g_nd_incomplete;
/* Last M5 group, readable after the stock task has released its inputs. */
volatile struct {
    uint32_t count, first, last, used, handles[9];
} gx9_nd_merge_trace;
static uint32_t gx9_nd_merge(uint32_t *list, uint8_t *params, uint32_t *out)
{
    typedef uint32_t (*merge_fn)(uint32_t *, uint8_t *, uint32_t *);
    uint32_t n = gx9_nd_group_frames();
    if ((uintptr_t)list != 0x06322530u || params[0x78] != 1u ||
        (n != 2u && n != 4u && n != 6u && n != 8u))
        return ((merge_fn)0x041e8995u)(list, params, out);

    for (unsigned i = 0; i < 10; ++i)
        gx9_nd_shifts[i][0] = gx9_nd_shifts[i][1] = 0;
    uint32_t count = list[0];
    gx9_nd_merge_trace.count = count;
    for (unsigned i = 0; i < 9; ++i)
        gx9_nd_merge_trace.handles[i] = i < count ? list[(0x44 + 0xec*i)/4] : 0;
    if (count) {
        if (count == n + 1u) gx9_nd_align(list, params, n);
        /* The stock loop releases skipped inputs and indexes crops absolutely.
         * A short group can only fall back to a single available image. */
        params[0] = count > 1u ? 1u : 0u;
        params[1] = count == n + 1u ? (uint8_t)n : params[0];
        /* Only halfword aligned. Wider stores can fault on the Cortex-A7. */
        volatile uint16_t *shifts = (volatile uint16_t *)(params + 0x0a);
        for (unsigned i = 0; i < 12; ++i)
            shifts[i] = (uint16_t)gx9_nd_shifts[i/2][i%2];
    }
    uint32_t groups = gx9_nd_trace.groups;
    gx9_nd_merge_trace.first = params[0];
    gx9_nd_merge_trace.last = params[1];
    if (count > 6u) g_nd8_params = params;
    uint32_t rc = ((merge_fn)0x041e8995u)(list, params, out);
    if (count > 6u) g_nd8_params = 0;
    gx9_nd_merge_trace.used = rc ? 0 : out[0x2c / 4];
    if (rc || count != n + 1u || out[0x2c / 4] != n ||
        gx9_nd_trace.groups != groups + 1u || gx9_nd_trace.changed != (1u << (n-1)) - 1u)
        g_nd_incomplete = 1;
    return rc;
}

static int gx9_nd_frames_install(void)
{
    return *(volatile uint16_t *)0x041e8a1au == 0xea4fu &&
           *(volatile uint16_t *)0x041e8a1cu == 0x0e63u &&
           gx9_hook_bl(0x041E8A26u, (void *)gx9_nd_shift_source, 0xf109u, 0x030au) &&
           gx9_hook_bl(0x041BB37Cu, (void *)gx9_nd_motion_result, 0xf034u, 0xff26u) &&
           gx9_hook_bl(0x041DC192u, (void *)gx9_nd_merge, 0xf00cu, 0xfbffu) &&
           gx9_hook_bl(0x041BB2B4u, (void *)gx9_nd_candidates, 0xf00bu, 0xfca0u) &&
           gx9_hook_bl(0x041905F6u, (void *)gx9_nd_frame_limit, 0xf001u, 0xfde2u) &&
           gx9_hook_bl(0x041905D4u, (void *)gx9_nd_frame_limit, 0xf001u, 0xfdf3u);
}
