/* GX9 V1.5, UI task only. The shutter task advances 0614445C when it
 * queues the next M5 request (041905EA), before the preceding request
 * necessarily retires. 04190946 drains the outstanding count. */
static uint32_t gx9_nd_remaining(uint32_t n)
{
    if (!n || *(volatile uint32_t *)0x05ec75d0u != 0x700u ||
        *(volatile uint32_t *)0x06144438u != 0x700u) return 0;
    uint32_t queued = *(volatile uint16_t *)0x0614445cu;
    uint32_t pending = *(volatile uint32_t *)0x05ec985cu;
    if (!pending || pending > queued || queued > n + 1u) return 0;
    /* Show the full flower while the settling exposure is in flight. */
    uint32_t done = queued - pending;
    return done ? n + 1u - done : n;
}

enum { ND_RADIUS = 37, ND_LABEL_W = 120, ND_LABEL_H = 28 };
static uint32_t g_nd_label[ND_LABEL_W * ND_LABEL_H];
static uint8_t g_nd_petals[2 * ND_RADIUS][2 * ND_RADIUS];

/* Rasterize once. Each nonzero sample stores its clockwise petal number
 * and distance from the rim. Leave the central focus point transparent. */
static void gx9_nd_flower_init(void)
{
    static const int16_t axis[8][2] = {
        {0,-256}, {181,-181}, {256,0}, {181,181},
        {0,256}, {-181,181}, {-256,0}, {-181,-181}
    };
    for (int i = 0; i < 8; ++i) {
        int a = axis[i][0], b = axis[i][1];
        for (int y = -ND_RADIUS; y < ND_RADIUS; ++y) {
            for (int x = -ND_RADIUS; x < ND_RADIUS; ++x) {
                int r = ((2*x+1)*a + (2*y+1)*b) >> 6;
                int t = ((2*x+1)*b - (2*y+1)*a) >> 6;
                if (r < 80 || r > 288) continue;
                int d = (r-184)*(r-184) + (t*t*640)/(r+32);
                if (d < 10816)
                    g_nd_petals[y+ND_RADIUS][x+ND_RADIUS] = i*32 + 1 + (10815-d)/350;
            }
        }
    }
}

static void gx9_nd_label_init(void)
{
    memset(g_nd_label, 0, sizeof(g_nd_label));
    g_target(g_nd_label, 0, 0, ND_LABEL_W, ND_LABEL_H, ND_LABEL_W);
    g_clip(0, 0, ND_LABEL_W, ND_LABEL_H);
    g_rrect(0, 0, ND_LABEL_W, ND_LABEL_H, 14, RGBA(13, 23, 34, 157));
    g_textb_cfit(&F_SM, ND_LABEL_W/2, 20, "请保持稳定", RGB(236,248,255), 0, ND_LABEL_W-12);
    g_noclip();
}

static uint32_t gx9_nd_petal_color(uint8_t sample, int level)
{
    int fade = level - (7 - (sample >> 5))*4;
    if (fade <= 0) return 0;
    if (fade > 4) fade = 4;
    int rim = sample & 31;
    static const uint32_t edge[] = {
        0, 0x0b223833u, 0x0b223866u, 0x0b223896u, 0x0b2238aeu,
        0x30596eb8u, 0x5a9db9c2u, 0x7fcfeaccu
    };
    uint32_t color = rim < 8 ? edge[rim] : 0x8ce3ffccu;
    uint32_t rgb = color & 0xffffff00u;
    int alpha = color & 255;
    return rgb | (uint32_t)(alpha*fade/4);
}

/* Only replace blank pixels or the exact previous stamp on this page.
 * The stock AF frame and any later camera drawing take precedence. */
static void gx9_nd_stamp(uint32_t pa, int old, int level)
{
    volatile uint32_t *center = (volatile uint32_t *)(uintptr_t)pa +
                                (GX9_OSD_H/2)*GX9_OSD_STRIDE + GX9_OSD_W/2;
    for (int y = 0; y < 2*ND_RADIUS; ++y) {
        volatile uint32_t *row = center + (y-ND_RADIUS)*(int)GX9_OSD_STRIDE - ND_RADIUS;
        for (int x = 0; x < 2*ND_RADIUS; ++x) {
            uint8_t s = g_nd_petals[y][x];
            if (!s) continue;
            uint32_t before = gx9_nd_petal_color(s, old);
            uint32_t after = gx9_nd_petal_color(s, level);
            if (!before && !after) continue;
            uint32_t p = row[x];
            if (p != after && (!p || p == before)) row[x] = after;
        }
    }
    for (int y = 0; y < ND_LABEL_H; ++y) {
        volatile uint32_t *row = center + (y+44)*GX9_OSD_STRIDE - ND_LABEL_W/2;
        for (int x = 0; x < ND_LABEL_W; ++x) {
            uint32_t c = argb_to_rgba(g_nd_label[y*ND_LABEL_W+x]);
            if (c && row[x] == (level ? 0 : c)) row[x] = level ? c : 0;
        }
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

/* Do not wait for a new AVIO commit during a long exposure. Touch only
 * the two known 864x480 stock OSD pages, never a NOVA or image buffer. */
volatile struct { uint32_t groups, remaining, seen, draws; } gx9_nd_progress_trace;
void gx9_nd_progress_tick(void)
{
    static const uint32_t pages[2] = {0x19a2c800u, 0x19db0800u};
    static uint8_t painted[2], level, initialized;
    static uint32_t last_front, last_commit;
    uint32_t n = gx9_nd_group_frames();
    uint32_t left = gx9_nd_remaining(n);
    if (!left && !level) return;
    volatile nova_io_mbox_t *io = (volatile nova_io_mbox_t *)NOVA_IO_MBOX_PA;
    if (!left || menu_is_open() || gx9_float_is_open() || p_recording() || !p_plain_shooting()) {
        if (!level) return;
        for (int i = 0; i < 2; ++i) {
            if (painted[i]) gx9_nd_stamp(pages[i], painted[i], 0);
            painted[i] = 0;
        }
        level = 0;
        gx9_nd_progress_trace.remaining = 0;
        io->nova_hud_seq = ++g_hud_seq;
        return;
    }
    uint32_t front = GX9_OSD_FRONT_PTR;
    if (front != pages[0] && front != pages[1]) return;
    if (!level) {
        if (!initialized) { gx9_nd_flower_init(); initialized = 1; }
        gx9_nd_label_init();
        ++gx9_nd_progress_trace.groups;
        gx9_nd_progress_trace.seen = 0;
        level = 32;
    }
    /* Four opacity steps per petal. Time can only soften a transition,
     * never advance the count or retire the final petal. */
    unsigned goal = ((8*left + n/2)/n)*4;
    unsigned step = (8+n-1)/n;
    if (level > goal) level = level > goal+step ? level-step : goal;
    int i = front == pages[1];
    uint32_t commit = *(volatile uint32_t *)(NOVA_IO_MBOX_PA + 40u);
    if (painted[i] == level && last_front == front && last_commit == commit) return;
    gx9_nd_stamp(front, painted[i], level);
    painted[i] = level;
    last_front = front;
    last_commit = commit;
    gx9_nd_progress_trace.remaining = left;
    gx9_nd_progress_trace.seen |= 1u << (left-1);
    ++gx9_nd_progress_trace.draws;
    io->nova_hud_seq = ++g_hud_seq;
}
