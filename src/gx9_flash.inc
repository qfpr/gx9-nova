/* gx9_flash.inc — GX9 NOVA V1.0.2D Flash Enhancement Suite
 *
 * 1. 内闪单次预闪 (Single Pre-Flash for Built-in Pop-Up Xenon):
 *    - Hooks both extra-preflash count queries inside Panasonic's built-in non-wireless
 *      TTL controller 0x0424F14E (0x0424F3FC pipelined sub-frame-1 gate & 0x0424F64C
 *      Stage-2 loop gate -> 0x0424F134).
 *    - Returning 0 strictly when built-in pop-up xenon flash is active (+0x3E0 == 0) and
 *      wireless RC is OFF (0x042734C0() == 0) uses Panasonic's native single-preflash
 *      execution path, eliminating the redundant 2nd pre-flash (3 flashes -> 2 flashes)
 *      while leaving external hotshoe 2-pulse TTL (0x0424D9CE) and wireless RC untouched.
 *
 * 2. 闪光曝光锁 (FEL Lock for Both Built-in & External Hotshoe TTL Flashes):
 *    - Modes: 0 = 关 (OFF), 1 = 手动按键锁 (Manual key, default), 2 = 首张自动锁 (Auto 1st shot).
 *    - Short-pressing AF/AE LOCK while flash TTL firing is active & permitted toggles
 *      persistent FEL lock (or pre-arms "FEL --" before the 1st TTL shot of a session).
 *      Long-pressing AF/AE LOCK continues to open the 4-tab Quick Floating Card without
 *      toggling FEL. When flash is closed / disabled, AF/AE LOCK behaves 100% natively.
 *    - Hooks Master S2 Flash Dispatcher 0x04250CD8 TTL callsites:
 *        * Built-in TTL (0x04250D2A -> 0x0424F14E): captures solved Guide Number (0x05F7DCD2)
 *          on TTL completion, and when FEL_LOCKED redirects S2 to 0-preflash 0x0424EF94
 *          with exact sub-stop locked GN via 0x0424F070.
 *        * External Hotshoe 2-Stage & 1-Stage TTL (0x04250D42 -> 0x0424D9CE, 0x04250D62 ->
 *          0x0424BA8E): captures solved 1/8-EV TTL code (0x06127432) or legacy GN (0x05F7DCD2),
 *          and when FEL_LOCKED redirects S2 to 0-preflash 0x0424C136 while encoding authentic
 *          M43 TTL main-flash 0x55 0x09 packets (0x0427369E(1, ev) + 0x042736E6(1, code)).
 *    - Tracks live user Flash Adjust (+/-EV @ 0x06352E29), survives xenon capacitor recharge
 *      windows without false unlock, and renders a crisp Live-View HUD capsule ("FEL --" /
 *      "FEL 1/xx") directly underneath Panasonic's top-bar flash icon.
 *
 * 100% Pure 32-Bit Integer Soft-Float (0 VFP/NEON instructions, 0 libgcc calls, 0 Core-3 touches).
 */
#ifndef GX9_FLASH_INC
#define GX9_FLASH_INC

enum {
    FEL_X = 176,
    FEL_Y = 47,
    FEL_W = 116,
    FEL_H = 26
};

enum {
    GX9_FEL_OFF    = 0,
    GX9_FEL_ARMED  = 1,
    GX9_FEL_LOCKED = 2
};

/* Out-of-the-box enabled defaults in V1.0.2D (persisted in A:\GX9NM.CFG) */
int gx9_single_preflash = 1; /* 0 = 关, 1 = 开 (default) */
int gx9_fel_mode        = 1; /* 0 = 关, 1 = 手动按键锁 (default), 2 = 首张自动锁 */

volatile uint8_t g_fel_clear_commits = 0u;
static uint8_t   g_prev_fel_vis      = 0u;
static uint32_t  g_prev_fel_hash     = 0u;

typedef struct {
    uint32_t magic;                /* 0x48534C46u "FLSH" */
    uint8_t  single_preflash;
    uint8_t  fel_mode;
    uint8_t  fel_state;            /* 0=OFF, 1=ARMED, 2=LOCKED */
    uint8_t  cur_unit;             /* 0=none, 1=ext hotshoe, 2=built-in pop-up */
    uint8_t  have_ttl;
    uint8_t  fire_permitted;
    uint8_t  hooks_ok;
    uint8_t  non_ttl_mode;
    int16_t  last_ttl_ev;          /* 1/256 EV relative to 1/1 full power (0 .. -1792) */
    int16_t  last_ttl_comp;        /* 1/256 EV user Flash Adjust at TTL capture */
    int16_t  lock_ev;              /* 1/256 EV locked base power */
    int16_t  lock_comp;            /* 1/256 EV user Flash Adjust at lock time */
    int16_t  eff_locked_ev;        /* 1/256 EV effective output including live +/-EV delta */
    int16_t  last_igbt_ev;         /* 1/256 EV most recent locked S2 output */
    uint32_t s1_calls;
    uint32_t s2_calls;
    uint32_t s1_shortcircuits;
    uint32_t ttl_solves;
    uint32_t fel_preflash_skipped;
    uint32_t fel_s2_manual_gates;
    uint32_t igbt_fires;
    uint32_t fel_locked_shots;
} gx9_flash_diag_t;

volatile gx9_flash_diag_t gx9_flash_diag = { 0x48534C46u, 1u, 1u };

/* Verified GX9 V1.5 Strobe, Xenon & Hotshoe RAM Addresses */
#define GX9_FLASH_FCB8_PA           0x0634FCB8u
#define GX9_FLASH_READY_3DC_PA      (GX9_FLASH_FCB8_PA + 0x3DCu) /* 0x06350094 u8: 2=ready, 1=charging, 0=closed */
#define GX9_FLASH_IS_EXT_3E0_PA     (GX9_FLASH_FCB8_PA + 0x3E0u) /* 0x06350098 u32: 1=ext hotshoe, 0=built-in/none */
#define GX9_FLASH_LV_WANT_AF4_PA    (GX9_FLASH_FCB8_PA + 0xAF4u) /* 0x063507AC u32: LV flash wanted flag */
#define GX9_FLASH_B08_MODE_PA       (GX9_FLASH_FCB8_PA + 0xB08u) /* 0x063507C0 u8: 4=BuiltIn Off/Closed, 5=Ext Off */
#define GX9_FLASH_POPUP_FBC_PA      (GX9_FLASH_FCB8_PA + 0xFBCu) /* 0x06350C74 u16: bit8(0x100)=pop-up open (0x040BE69A/0x040BEEC0) */

#define GX9_FLASH_MENU_CFG_PA       0x06352E08u
#define GX9_FLASH_COMP_IDX_PA       (GX9_FLASH_MENU_CFG_PA + 0x21u)  /* 0x06352E29 u8: 0..24 (12 = 0 EV, 1/3 EV step) */
#define GX9_FLASH_BUILTIN_FIRING_PA (GX9_FLASH_MENU_CFG_PA + 0xBEu)  /* 0x06352EC6 u8: 0=TTL, 1=Manual M, 2=Wireless RC */
#define GX9_FLASH_MANUAL_STEP_PA    (GX9_FLASH_MENU_CFG_PA + 0xBFu)  /* 0x06352EC7 u8: 0..21 (1/1 .. 1/128 in 1/3 EV) */
#define GX9_FLASH_SILENT_1E8_PA     (GX9_FLASH_MENU_CFG_PA + 0x1E8u) /* 0x06352FF0 u8: 1=Silent/E-Shutter flash inhibit */

#define GX9_FLASH_S2_BASE_PA        0x05F7DA90u
#define GX9_FLASH_SOLVED_GN_PA      (GX9_FLASH_S2_BASE_PA + 0x242u) /* 0x05F7DCD2 u16: solved main-flash GN*100 */
#define GX9_FLASH_HOTSHOE_TYPE_PA   (GX9_FLASH_S2_BASE_PA + 0x246u) /* 0x05F7DCD6 u8: 0x7F = dumb X-sync trigger */
#define GX9_FLASH_HOTSHOE_MODE_PA   (GX9_FLASH_S2_BASE_PA + 0x247u) /* 0x05F7DCD7 u8: 0=TTL, 1/2=Auto, 3/5=RC, 4=FP-TTL, 6=M */
#define GX9_FLASH_S2_DONE_PA        (GX9_FLASH_S2_BASE_PA + 0x250u) /* 0x05F7DCE0 u32: 1 when S2 flash setup completed */
#define GX9_FLASH_S2_ACTIVE_PA      (GX9_FLASH_S2_BASE_PA + 0x25Cu) /* 0x05F7DCEC u32: 1 when flash fires on this S2 */

#define GX9_EXT_PKT_PA              0x0634F7B4u /* Hotshoe capability packet (+0x15 bits7:6, +0x23>>1 max GN idx) */
#define GX9_EXIF_HOTSHOE_CODE_PA    (0x06126B28u + 0x90Au) /* 0x06127432 u16: 1/8-EV TTL code 0x08..0x58 */

#define GX9_SUBMCU_SW30_PA          (0x0612A264u + 0x30u) /* 0x0612A294 u32: bit20=hotshoe (0x04142F00), bits19:18=pop-up open (0x0414A62E) */
#define GX9_BUILTIN_TBL_IDX_PA      (0x05ECDDA8u + 0x3Cu) /* 0x05ECDDE4 u32: built-in xenon table selector */
#define GX9_HOTSHOE_PWR_PA          0x05ECDE6Du /* u8 (0x04272D26): 2=M43 TTL speedlight ON & ready, 1=handshake, 0=OFF/dumb/none */
#define GX9_XENON_CHG_ACTIVE_PA     0x05ECDEC5u /* u8: 1=built-in xenon actively charging */
#define GX9_XENON_HW_BYTE_PA        0x05ECDECBu /* u8: bit7(0x80)=charge ready, bit6(0x40)=charging */
#define GX9_XENON_POPUP_TRIG_PA     0x05ECDED4u /* u32: 1-shot pop-up charge trigger (0x0425530A(1) -> cleared @ 0x04254766) */

/* Verified Pure-Integer (0-VFP!) Firmware Thumb Entry Points (bit0 = 1) */
typedef int         (*gx9_void_pred_fn)(void);
typedef int         (*gx9_u32_pred_fn)(uint32_t kind);
typedef int         (*gx9_comp_to_ev_fn)(uint32_t idx);
typedef const void *(*gx9_builtin_tbl_fn)(uint32_t sel);
typedef uint16_t    (*gx9_builtin_full_gn_fn)(const void *tbl);
typedef uint16_t    (*gx9_hotshoe_lut_gn_fn)(uint32_t idx);
typedef uint16_t    (*gx9_manual_scale_fn)(uint32_t full_gn, uint32_t step_idx);
typedef void        (*gx9_s2_ctrl_fn)(void *desc);
typedef uint8_t     (*gx9_ext_pwr_enc_fn)(int is_ttl_mode, int ev_256);
typedef void        (*gx9_ext_pwr_pack_fn)(int is_ttl_pkt, int code);

#define GX9_FLASH_INHIBIT_MODE_FN ((gx9_void_pred_fn)0x04062E1Fu)       /* 1 when S2/shutter flash inhibit active */
#define GX9_ESHUTTER_SILENT_FN    ((gx9_u32_pred_fn)0x041A7D1Du)        /* 1 when GUI E-Shutter [E] / Silent / 4K Photo */
#define GX9_IS_WIRELESS_RC_FN     ((gx9_void_pred_fn)0x042734C1u)       /* 1 when Wireless RC active (0x05ECDEB4==2) */
#define GX9_BUILTIN_EXTRA_PF_FN   ((gx9_void_pred_fn)0x0424F135u)       /* Stock extra pre-flash count (1 -> 0) */
#define GX9_COMP_IDX_TO_EV256_FN  ((gx9_comp_to_ev_fn)0x0424C453u)      /* 0..24 -> -1024..+1024 (12 -> 0) */
#define GX9_BUILTIN_TBL_FN        ((gx9_builtin_tbl_fn)0x042C2DC9u)     /* Built-in xenon GN table descriptor */
#define GX9_BUILTIN_FULL_GN_FN    ((gx9_builtin_full_gn_fn)0x0424E751u) /* 1/1 max GN*100 from built-in table */
#define GX9_HOTSHOE_LUT_GN_FN     ((gx9_hotshoe_lut_gn_fn)0x04273445u)  /* 1/1 max GN*100 from hotshoe LUT */
#define GX9_MANUAL_SCALE_FN       ((gx9_manual_scale_fn)0x0424C017u)    /* Stock 1/3-EV GN scaler */
#define GX9_BUILTIN_TTL_S2_FN     ((gx9_s2_ctrl_fn)0x0424F14Fu)         /* Stock Built-in TTL S2 controller */
#define GX9_BUILTIN_MANUAL_S2_FN  ((gx9_s2_ctrl_fn)0x0424EF95u)         /* Stock Built-in 0-preflash Manual S2 */
#define GX9_EXT_TTL2_S2_FN        ((gx9_s2_ctrl_fn)0x0424D9CFu)         /* Stock Hotshoe 2-Stage TTL S2 */
#define GX9_EXT_TTL1_S2_FN        ((gx9_s2_ctrl_fn)0x0424BA8Fu)         /* Stock Hotshoe 1-Stage TTL S2 */
#define GX9_EXT_MANUAL_S2_FN      ((gx9_s2_ctrl_fn)0x0424C137u)         /* Stock Hotshoe 0-preflash Manual S2 */
#define GX9_EXT_PWR_ENC_FN        ((gx9_ext_pwr_enc_fn)0x0427369Fu)     /* 0x55 0x09 power code encoder */
#define GX9_EXT_PWR_PACK_FN       ((gx9_ext_pwr_pack_fn)0x042736E7u)    /* 0x55 0x09 wire byte +0x10 packer */

static volatile uint8_t g_fel_state          = GX9_FEL_OFF;
static volatile uint8_t g_fel_have_ttl       = 0u;
static uint8_t          g_fel_prev_unit      = 0u;
static uint8_t          g_fel_off_debounce   = 0u;
static volatile uint8_t g_fel_hud_dirty      = 0u;
static uint8_t          g_poll_last_vis      = 0u;
static uint32_t         g_poll_last_hash     = 0u;

static volatile uint8_t g_in_fel_builtin_s2  = 0u;
static volatile uint8_t g_in_fel_ext_s2      = 0u;

static volatile int16_t g_fel_last_ev        = 0;
static volatile int16_t g_fel_last_comp      = 0;
static volatile int16_t g_fel_lock_ev        = 0;
static volatile int16_t g_fel_lock_comp      = 0;
static volatile int16_t g_fel_builtin_min_ev = -1536; /* -6.0 EV (1/64) */

/* ---- Pure 32-Bit Integer Guide-Number <-> 1/256-EV Math (0 VFP, 0 libgcc) ----
 * In GX9's strobe engine (verified at 0x0424B4A8 & 0x0424C016), 0x05F7DCD2 stores
 * Guide Number * 100, which scales with sqrt(Power) = 2^(EV / 2):
 *   EV_256 = round(512 * log2(cur_gn / full_gn))
 *   cur_gn = round(full_gn * 2^(EV_256 / 512))
 */
static const uint32_t g_gx9_exp2_hi_q16[16] = {
    65536u, 62757u, 60097u, 57549u, 55109u, 52773u, 50535u, 48393u,
    46341u, 44376u, 42495u, 40693u, 38968u, 37316u, 35734u, 34219u
};

static const uint32_t g_gx9_exp2_lo_q16[32] = {
    65536u, 65447u, 65359u, 65270u, 65182u, 65094u, 65006u, 64918u,
    64830u, 64742u, 64655u, 64567u, 64480u, 64393u, 64306u, 64219u,
    64132u, 64045u, 63958u, 63872u, 63785u, 63699u, 63613u, 63527u,
    63441u, 63355u, 63269u, 63184u, 63098u, 63013u, 62928u, 62843u
};

static int16_t gx9_gn_ratio_to_ev256(uint32_t full_gn, uint32_t cur_gn)
{
    if (full_gn == 0u || cur_gn >= full_gn) return 0;
    if (cur_gn == 0u) return -2560;

    uint32_t num = cur_gn;
    uint32_t den = full_gn;
    int32_t lg_q9 = 0;
    while (num < den) {
        num <<= 1;
        lg_q9 -= 512;
        if (lg_q9 <= -5120) return -2560;
    }
    while (num >= 65536u) {
        num >>= 1;
        den >>= 1;
        if (den == 0u) den = 1u;
    }
    uint32_t x = (num << 15) / den; /* Q15 in [32768, 65535] */
    int32_t frac = 0;
    for (int b = 9; b >= 0; b--) {
        uint32_t sq = (x * x) >> 15; /* x <= 65535 -> x*x <= 0xFFFE0001 (fits in u32!) */
        if (sq >= 65536u) {
            x = sq >> 1;
            frac |= (1 << b);
        } else {
            x = sq;
        }
    }
    int32_t ev = lg_q9 + ((frac + 1) >> 1);
    if (ev < -2560) ev = -2560;
    if (ev > 0)     ev = 0;
    return (int16_t)ev;
}

static uint16_t gx9_scale_gn_by_ev256(uint32_t full_gn, int16_t ev_256)
{
    if (full_gn == 0u) return 0u;
    if (ev_256 >= 0) return (full_gn > 65535u) ? 65535u : (uint16_t)full_gn;

    uint32_t neg = (uint32_t)(-(int32_t)ev_256);
    uint32_t k   = neg >> 9;
    if (k >= 15u) return 1u;

    uint32_t rem  = neg & 511u;
    uint64_t f_hi = (uint64_t)g_gx9_exp2_hi_q16[rem >> 5];
    uint64_t f_lo = (uint64_t)g_gx9_exp2_lo_q16[rem & 31u];
    uint64_t fq16 = (f_hi * f_lo + 32768ULL) >> 16;
    uint32_t sh   = 16u + k;
    uint32_t val  = (uint32_t)((((uint64_t)full_gn * fq16) + (1ULL << (sh - 1u))) >> sh);
    if (val == 0u)   val = 1u;
    if (val > 65535u) val = 65535u;
    return (uint16_t)val;
}

static inline int16_t gx9_read_user_comp_ev256(void)
{
    uint8_t idx = *(volatile uint8_t *)GX9_FLASH_COMP_IDX_PA;
    if (idx > 24u) idx = 12u;
    return (int16_t)GX9_COMP_IDX_TO_EV256_FN((uint32_t)idx);
}

static inline int gx9_b08_is_ext(uint8_t b08)
{
    /* Verified in 0x04254FF6: external hotshoe modes are 5, 6, 9, 10, 14, 15, 16 */
    return (b08 == 5u || b08 == 6u || b08 == 9u || b08 == 10u ||
            (b08 >= 14u && b08 <= 16u)) ? 1 : 0;
}

static inline uint8_t gx9_flash_active_unit(void)
{
    uint8_t  b08  = *(volatile uint8_t *)GX9_FLASH_B08_MODE_PA;
    uint32_t sw30 = *(volatile uint32_t *)GX9_SUBMCU_SW30_PA;

    /* External hotshoe occupied (bit20 @ 0x04142F00, +0x3E0 == 1, or external b08):
     *   - Smart M43/TTL speedlight powered ON & handshake ready (0x05ECDE6D == 2 @ 0x042727E2,
     *     type != 0x7F/0x80 @ 0x0424B090)                                         -> unit 1
     *   - Powered-OFF speedlight (UART timeout -> 0x0427304C -> 0x05ECDE6D == 0)
     *     or dumb/cold-shoe X-sync trigger (0x7F)                                 -> unit 0
     *     (Note: 0x042542A0 sets +0x3DC = 2 for dumb 0x7F hotshoe, so we MUST return 0u here
     *      rather than falling through to the built-in +0x3DC check!) */
    if (((sw30 >> 20) & 1u) != 0u ||
        *(volatile uint32_t *)GX9_FLASH_IS_EXT_3E0_PA == 1u ||
        gx9_b08_is_ext(b08)) {
        uint8_t ht = *(volatile uint8_t *)GX9_FLASH_HOTSHOE_TYPE_PA;
        if (*(volatile uint8_t *)GX9_HOTSHOE_PWR_PA == 2u &&
            ht != 0x7Fu && ht != 0x80u) {
            return 1u;
        }
        return 0u;
    }

    /* 2 = Built-in Pop-Up Xenon physically open (verified on real GX9 hardware across 431 RAM
     *     snapshots: Sub-MCU mechanical pop-up switch bits19:18 @ 0x0612A294 [0x0414A62E] is 1
     *     continuously while open — including throughout capacitor discharge cb=0x03 & recharge
     *     cb=0x42/3dc=1 and temporary menu Forced Flash Off b08=4 — and drops to 0 the instant
     *     the flash head is pushed closed, even while the 300V capacitor remains charged cb=0x83/3dc=2!) */
    if (((sw30 >> 18) & 3u) != 0u ||
        (*(volatile uint16_t *)GX9_FLASH_POPUP_FBC_PA & 0x0100u) != 0u) {
        return 2u;
    }
    return 0u;
}

/* True when flash is in Stock Manual M, Wireless RC, or dumb single-pin X-sync (non-TTL) */
static inline int gx9_flash_is_non_ttl(uint8_t unit)
{
    if (GX9_IS_WIRELESS_RC_FN() != 0) return 1;
    if (unit == 2u) {
        /* menu_cfg[0xBE]: 0 = TTL, 1 = Stock Manual M, 2 = Wireless RC */
        return (*(volatile uint8_t *)GX9_FLASH_BUILTIN_FIRING_PA != 0u) ? 1 : 0;
    }
    if (unit == 1u) {
        if (*(volatile uint8_t *)GX9_FLASH_HOTSHOE_TYPE_PA == 0x7Fu) return 1; /* Dumb X-sync */
        uint8_t hm = *(volatile uint8_t *)GX9_FLASH_HOTSHOE_MODE_PA;
        /* Verified in 0x0424F87C tbb: 0 = TTL, 4 = FP-TTL; 1/2 = Auto, 3/5 = RC, 6 = Manual M */
        return (hm != 0u && hm != 4u) ? 1 : 0;
    }
    return 0;
}

/* True when a physical flash is active AND current shutter/drive/flash mode permits TTL firing */
static int gx9_flash_fire_permitted(void)
{
    uint8_t unit = gx9_flash_active_unit();
    if (unit == 0u) return 0;

    uint8_t b08 = *(volatile uint8_t *)GX9_FLASH_B08_MODE_PA;
    if (b08 == 4u || b08 == 5u) return 0;                         /* Forced Flash Off */
    if (gx9_flash_is_non_ttl(unit)) return 0;                     /* Stock Manual M / RC / X-sync */
    if (p_recording()) return 0;                                  /* Movie recording */
    if (*(volatile uint8_t *)GX9_FLASH_SILENT_1E8_PA != 0u) return 0; /* Silent Mode / Strobe inhibit */
    if (GX9_ESHUTTER_SILENT_FN(0u) != 0) return 0;                /* Electronic Shutter [E] / Silent / 4K Photo */
    if (GX9_FLASH_INHIBIT_MODE_FN() != 0) return 0;               /* Core-0 shutter flash inhibit */
    return 1;
}

static int16_t gx9_flash_min_ev(uint8_t unit)
{
    if (unit == 1u) return -1792; /* External hotshoe: down to 1/128 (-7.0 EV) */
    int16_t m = g_fel_builtin_min_ev;
    if (m >= -512 || m < -2048) m = -1536; /* Default built-in 1/64 (-6.0 EV) */
    return m;
}

/* Effective locked main-flash EV (1/256 EV <= 0) including live user Flash Adjust (+/-EV) delta */
static int16_t gx9_flash_locked_ev(void)
{
    uint8_t unit = gx9_flash_active_unit();
    int32_t min_ev = (int32_t)gx9_flash_min_ev(unit);
    int32_t cur_comp = (int32_t)gx9_read_user_comp_ev256();
    int32_t eff = (int32_t)g_fel_lock_ev + (cur_comp - (int32_t)g_fel_lock_comp);
    if (eff > 0)      eff = 0;
    if (eff < min_ev) eff = min_ev;
    gx9_flash_diag.eff_locked_ev = (int16_t)eff;
    return (int16_t)eff;
}

void gx9_flash_fel_unlock(int notify_ext)
{
    (void)notify_ext;
    uint8_t was = g_fel_state;
    g_fel_state = GX9_FEL_OFF;
    if (was != GX9_FEL_OFF) {
        g_fel_hud_dirty = 1u;
    }
    gx9_flash_diag.fel_state = GX9_FEL_OFF;
}

static void gx9_flash_note_ttl_measurement(int16_t solved_ev256)
{
    int16_t cur_comp = gx9_read_user_comp_ev256();
    if (solved_ev256 > 0) solved_ev256 = 0;
    if (solved_ev256 < -2048) solved_ev256 = -2048;

    g_fel_last_ev   = solved_ev256;
    g_fel_last_comp = cur_comp;
    g_fel_have_ttl  = 1u;

    gx9_flash_diag.have_ttl      = 1u;
    gx9_flash_diag.last_ttl_ev   = solved_ev256;
    gx9_flash_diag.last_ttl_comp = cur_comp;
    gx9_flash_diag.ttl_solves++;

    /* Auto-promote FEL_ARMED -> FEL_LOCKED immediately once Shot #1 S2 solve completes
     * (0x05F7DCE0 == 1), so even continuous burst Shot #2 fires with 0 pre-flashes! */
    if (gx9_fel_mode != 0 &&
        (g_fel_state == GX9_FEL_ARMED || (gx9_fel_mode == 2 && g_fel_state == GX9_FEL_OFF))) {
        g_fel_lock_ev   = solved_ev256;
        g_fel_lock_comp = cur_comp;
        g_fel_state     = GX9_FEL_LOCKED;
        g_fel_hud_dirty = 1u;
        gx9_flash_diag.lock_ev   = solved_ev256;
        gx9_flash_diag.lock_comp = cur_comp;
        gx9_flash_diag.fel_state = GX9_FEL_LOCKED;
        gx9_flash_locked_ev();
    }
}

static inline int gx9_flash_fel_active_now(void)
{
    return (gx9_fel_mode != 0 && g_fel_state == GX9_FEL_LOCKED && gx9_flash_fire_permitted()) ? 1 : 0;
}

static int gx9_flash_fel_should_override_s2(void)
{
    if (!gx9_flash_fel_active_now()) return 0;
    uint8_t unit = gx9_flash_active_unit();
    if (unit == 2u && (*(volatile uint8_t *)GX9_XENON_HW_BYTE_PA & 0x80u) == 0u) {
        return 0; /* Wait for xenon capacitor ready bit before discharging */
    }
    return 1;
}

/* ---- 10 Genuine Strobe/Hotshoe Thumb-2 BL Hooks (Auto-Tracked & Restored by WFGD v1.0.5) ---- */

/* 1 & 2: Built-in Pop-Up Xenon Single Pre-Flash Gate (0x0424F3FC & 0x0424F64C -> 0x0424F134) */
static int gx9_builtin_extra_preflash_hook(void)
{
    int stock_extra = GX9_BUILTIN_EXTRA_PF_FN();
    gx9_flash_diag.s1_calls++;
    if (stock_extra > 0 &&
        gx9_single_preflash != 0 &&
        *(volatile uint32_t *)GX9_FLASH_IS_EXT_3E0_PA == 0u &&
        GX9_IS_WIRELESS_RC_FN() == 0) {
        gx9_flash_diag.s1_shortcircuits++;
        return 0;
    }
    return stock_extra;
}

/* 3: Built-in Manual GN Scaler Hook (0x0424F070 -> 0x0424C016 inside 0x0424EF94) */
static uint16_t gx9_builtin_manual_scale_hook(uint32_t full_gn, uint32_t step_idx)
{
    if (g_in_fel_builtin_s2) {
        int16_t eff_ev = gx9_flash_locked_ev();
        uint16_t target_gn = gx9_scale_gn_by_ev256(full_gn, eff_ev);
        gx9_flash_diag.last_igbt_ev = eff_ev;
        gx9_flash_diag.igbt_fires++;
        return target_gn;
    }
    return GX9_MANUAL_SCALE_FN(full_gn, step_idx);
}

/* Resolve the S2-latched menu_cfg pointer at ((void **)desc)[1] (populated by 0x0424F908 from
 * [s2_pkt + 0x328]). On real 4-core hardware this points to Core-0's S2 snapshot copy rather
 * than 0x06352E08, so we MUST force mcfg[0xBF] = 1u directly on desc->menu_cfg so 0x0424F06C /
 * 0x0424C25E / 0x0424C2A2 cbz never skips our sub-stop GN scaling hook! */
static inline volatile uint8_t *gx9_desc_menu_cfg(void *desc)
{
    uint32_t dpa = (uint32_t)(uintptr_t)desc;
    if (dpa < 0x00010000u || dpa >= 0x1F000000u || (dpa & 3u) != 0u) return NULL;
    uint32_t mpa = ((volatile uint32_t *)desc)[1];
    if (mpa < 0x00010000u || mpa >= 0x1F000000u) return NULL;
    return (volatile uint8_t *)(uintptr_t)mpa;
}

/* 4: Built-in Pop-Up Xenon TTL S2 Controller Hook (0x04250D2A -> 0x0424F14E) */
static void gx9_builtin_ttl_s2_hook(void *desc)
{
    gx9_flash_diag.s2_calls++;
    uint32_t was_done = *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA;

    if (gx9_flash_fel_should_override_s2()) {
        volatile uint8_t *mcfg = gx9_desc_menu_cfg(desc);
        uint8_t saved_bf      = *(volatile uint8_t *)GX9_FLASH_MANUAL_STEP_PA;
        uint8_t saved_desc_bf = (mcfg != NULL) ? mcfg[0xBF] : 0u;
        *(volatile uint8_t *)GX9_FLASH_MANUAL_STEP_PA = 1u;
        if (mcfg != NULL) mcfg[0xBF] = 1u; /* Ensure 0x0424F06C cbz is NEVER taken on S2 mirror! */
        g_in_fel_builtin_s2 = 1u;
        GX9_BUILTIN_MANUAL_S2_FN(desc);
        g_in_fel_builtin_s2 = 0u;
        if (mcfg != NULL) mcfg[0xBF] = saved_desc_bf;
        *(volatile uint8_t *)GX9_FLASH_MANUAL_STEP_PA = saved_bf;

        if (!was_done && *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA == 1u &&
            *(volatile uint32_t *)GX9_FLASH_S2_ACTIVE_PA != 0u) {
            gx9_flash_diag.fel_preflash_skipped++;
            gx9_flash_diag.fel_s2_manual_gates++;
            gx9_flash_diag.fel_locked_shots++;
        }
        return;
    }

    GX9_BUILTIN_TTL_S2_FN(desc);

    if (!was_done && *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA == 1u &&
        *(volatile uint32_t *)GX9_FLASH_S2_ACTIVE_PA != 0u) {
        uint32_t sel = *(volatile uint32_t *)GX9_BUILTIN_TBL_IDX_PA;
        const void *tbl = GX9_BUILTIN_TBL_FN(sel);
        uint32_t tpa = (uint32_t)(uintptr_t)tbl;
        if (tpa >= 0x03E80000u && tpa < 0x1E000000u && (tpa & 1u) == 0u) {
            uint16_t full_gn   = GX9_BUILTIN_FULL_GN_FN(tbl);
            uint16_t min_gn    = *(const volatile uint16_t *)tbl;
            uint16_t solved_gn = *(volatile uint16_t *)GX9_FLASH_SOLVED_GN_PA;
            if (full_gn > 0u && min_gn > 0u && min_gn < full_gn) {
                g_fel_builtin_min_ev = gx9_gn_ratio_to_ev256(full_gn, min_gn);
            }
            gx9_flash_note_ttl_measurement(gx9_gn_ratio_to_ev256(full_gn, solved_gn));
        }
    }
}

/* 5: External Hotshoe 0x55 0x09 Power Encoder Hook (0x0424C23A -> 0x0427369E inside 0x0424C136) */
static uint8_t gx9_ext_power_encode_hook(int is_ttl_mode, int ev_256)
{
    if (g_in_fel_ext_s2) {
        int16_t eff_ev = gx9_flash_locked_ev();
        gx9_flash_diag.last_igbt_ev = eff_ev;
        return GX9_EXT_PWR_ENC_FN(1, (int)eff_ev);
    }
    return GX9_EXT_PWR_ENC_FN(is_ttl_mode, ev_256);
}

/* 6: External Hotshoe 0x55 0x09 Wire Byte +0x10 Packer Hook (0x0424C244 -> 0x042736E6 inside 0x0424C136) */
static void gx9_ext_power_pack_hook(int is_ttl_pkt, int code)
{
    if (g_in_fel_ext_s2) {
        /* Set bit 0 = 1 so TTL-mode speedlights accept the 1/8-EV main-flash power code! */
        GX9_EXT_PWR_PACK_FN(1, code);
        return;
    }
    GX9_EXT_PWR_PACK_FN(is_ttl_pkt, code);
}

/* 7 & 8: External Hotshoe Manual GN Scaler Hook (0x0424C260 & 0x0424C2A4 -> 0x0424C016) */
static uint16_t gx9_ext_manual_scale_hook(uint32_t full_gn, uint32_t step_idx)
{
    if (g_in_fel_ext_s2) {
        int16_t eff_ev = gx9_flash_locked_ev();
        uint16_t target_gn = gx9_scale_gn_by_ev256(full_gn, eff_ev);
        gx9_flash_diag.last_igbt_ev = eff_ev;
        gx9_flash_diag.igbt_fires++;
        return target_gn;
    }
    return GX9_MANUAL_SCALE_FN(full_gn, step_idx);
}

static void gx9_ext_capture_ttl_result(void)
{
    const volatile uint8_t *ext_pkt = (const volatile uint8_t *)GX9_EXT_PKT_PA;
    int16_t solved_ev = 0;
    if ((ext_pkt[0x15] >> 6) != 0u) {
        /* Modern 0x55 0x09 speedlight: 1/8-EV TTL code (0x08..0x58, 0x30 = 1/1) stored at 0x06127432 */
        uint16_t code = *(volatile uint16_t *)GX9_EXIF_HOTSHOE_CODE_PA & 0x7Fu;
        if (code >= 0x08u && code <= 0x58u) {
            int32_t ev = ((int32_t)code - 0x30) * 32;
            if (ev > 0) ev = 0;
            solved_ev = (int16_t)ev;
        } else {
            uint16_t full_gn   = GX9_HOTSHOE_LUT_GN_FN((uint32_t)(ext_pkt[0x23] >> 1));
            uint16_t solved_gn = *(volatile uint16_t *)GX9_FLASH_SOLVED_GN_PA;
            solved_ev = gx9_gn_ratio_to_ev256(full_gn, solved_gn);
        }
    } else {
        /* Legacy 0x55 0x03 speedlight: GN ratio relative to ext_pkt[0x23] >> 1 */
        uint16_t full_gn   = GX9_HOTSHOE_LUT_GN_FN((uint32_t)(ext_pkt[0x23] >> 1));
        uint16_t solved_gn = *(volatile uint16_t *)GX9_FLASH_SOLVED_GN_PA;
        solved_ev = gx9_gn_ratio_to_ev256(full_gn, solved_gn);
    }
    gx9_flash_note_ttl_measurement(solved_ev);
}

static void gx9_ext_run_locked_s2(void *desc, uint32_t was_done)
{
    volatile uint8_t *mcfg = gx9_desc_menu_cfg(desc);
    uint8_t saved_bf      = *(volatile uint8_t *)GX9_FLASH_MANUAL_STEP_PA;
    uint8_t saved_desc_bf = (mcfg != NULL) ? mcfg[0xBF] : 0u;
    *(volatile uint8_t *)GX9_FLASH_MANUAL_STEP_PA = 1u;
    if (mcfg != NULL) mcfg[0xBF] = 1u; /* Ensure 0x0424C25E / 0x0424C2A2 cbz is NEVER taken! */
    g_in_fel_ext_s2 = 1u;
    GX9_EXT_MANUAL_S2_FN(desc);
    g_in_fel_ext_s2 = 0u;
    if (mcfg != NULL) mcfg[0xBF] = saved_desc_bf;
    *(volatile uint8_t *)GX9_FLASH_MANUAL_STEP_PA = saved_bf;

    if (!was_done && *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA == 1u &&
        *(volatile uint32_t *)GX9_FLASH_S2_ACTIVE_PA != 0u) {
        gx9_flash_diag.fel_preflash_skipped++;
        gx9_flash_diag.fel_s2_manual_gates++;
        gx9_flash_diag.fel_locked_shots++;
    }
}

/* 9: External Hotshoe 2-Stage TTL S2 Hook (0x04250D42 -> 0x0424D9CE) */
static void gx9_ext_ttl2_s2_hook(void *desc)
{
    gx9_flash_diag.s2_calls++;
    uint32_t was_done = *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA;
    if (gx9_flash_fel_should_override_s2()) {
        gx9_ext_run_locked_s2(desc, was_done);
        return;
    }
    GX9_EXT_TTL2_S2_FN(desc);
    if (!was_done && *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA == 1u &&
        *(volatile uint32_t *)GX9_FLASH_S2_ACTIVE_PA != 0u) {
        gx9_ext_capture_ttl_result();
    }
}

/* 10: External Hotshoe 1-Stage TTL S2 Hook (0x04250D62 -> 0x0424BA8E) */
static void gx9_ext_ttl1_s2_hook(void *desc)
{
    gx9_flash_diag.s2_calls++;
    uint32_t was_done = *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA;
    if (gx9_flash_fel_should_override_s2()) {
        gx9_ext_run_locked_s2(desc, was_done);
        return;
    }
    GX9_EXT_TTL1_S2_FN(desc);
    if (!was_done && *(volatile uint32_t *)GX9_FLASH_S2_DONE_PA == 1u &&
        *(volatile uint32_t *)GX9_FLASH_S2_ACTIVE_PA != 0u) {
        gx9_ext_capture_ttl_result();
    }
}

static void gx9_flash_install_hooks(void)
{
    int ok = 1;
    ok &= gx9_hook_bl(0x0424F3FCu, (void *)gx9_builtin_extra_preflash_hook, 0xf7ffu, 0xfe9au);
    ok &= gx9_hook_bl(0x0424F64Cu, (void *)gx9_builtin_extra_preflash_hook, 0xf7ffu, 0xfd72u);
    ok &= gx9_hook_bl(0x04250D2Au, (void *)gx9_builtin_ttl_s2_hook,         0xf7feu, 0xfa10u);
    ok &= gx9_hook_bl(0x0424F070u, (void *)gx9_builtin_manual_scale_hook,   0xf7fcu, 0xffd1u);
    ok &= gx9_hook_bl(0x04250D42u, (void *)gx9_ext_ttl2_s2_hook,            0xf7fcu, 0xfe44u);
    ok &= gx9_hook_bl(0x04250D62u, (void *)gx9_ext_ttl1_s2_hook,            0xf7fau, 0xfe94u);
    ok &= gx9_hook_bl(0x0424C23Au, (void *)gx9_ext_power_encode_hook,       0xf027u, 0xfa30u);
    ok &= gx9_hook_bl(0x0424C244u, (void *)gx9_ext_power_pack_hook,         0xf027u, 0xfa4fu);
    ok &= gx9_hook_bl(0x0424C260u, (void *)gx9_ext_manual_scale_hook,       0xf7ffu, 0xfed9u);
    ok &= gx9_hook_bl(0x0424C2A4u, (void *)gx9_ext_manual_scale_hook,       0xf7ffu, 0xfeb7u);
    gx9_flash_diag.hooks_ok = (uint8_t)(ok ? 1u : 0u);
}

/* Lock-free RAM reset called by WFGD right before Wi-Fi / Core-3 suspend */
static void gx9_flash_wifi_suspend(void)
{
    g_fel_state         = GX9_FEL_OFF;
    g_fel_have_ttl      = 0u;
    g_in_fel_builtin_s2 = 0u;
    g_in_fel_ext_s2     = 0u;
    g_fel_prev_unit     = 0u;
    g_fel_off_debounce  = 0u;
    g_poll_last_vis     = 0u;
    g_poll_last_hash    = 0u;
    g_prev_fel_vis      = 0u;
    g_prev_fel_hash     = 0u;
    g_fel_clear_commits = 0u;
    gx9_flash_diag.fel_state = GX9_FEL_OFF;
    gx9_flash_diag.have_ttl  = 0u;
}

void gx9_flash_fel_on_mode_changed(void)
{
    if (gx9_fel_mode == 0) {
        gx9_flash_fel_unlock(1);
    } else if (gx9_fel_mode == 2 && g_fel_state == GX9_FEL_OFF &&
               gx9_flash_active_unit() != 0u && !gx9_flash_is_non_ttl(gx9_flash_active_unit())) {
        g_fel_state     = GX9_FEL_ARMED;
        g_fel_hud_dirty = 1u;
        gx9_flash_diag.fel_state = GX9_FEL_ARMED;
    }
    gx9_flash_diag.fel_mode = (uint8_t)gx9_fel_mode;
}

int gx9_flash_wants_afae_key(void)
{
    return (gx9_fel_mode != 0 && gx9_flash_fire_permitted()) ? 1 : 0;
}

/* Short-press AF/AE LOCK handler: returns 1 if consumed by FEL, 0 to pass through to stock */
int gx9_flash_on_short_afae(void)
{
    if (!gx9_flash_wants_afae_key()) return 0;

    if (g_fel_state == GX9_FEL_LOCKED || g_fel_state == GX9_FEL_ARMED) {
        gx9_flash_fel_unlock(1);
    } else if (g_fel_have_ttl) {
        /* Lock immediately using the most recent TTL shot measured in this flash session! */
        g_fel_lock_ev   = g_fel_last_ev;
        g_fel_lock_comp = g_fel_last_comp;
        g_fel_state     = GX9_FEL_LOCKED;
        gx9_flash_diag.lock_ev   = g_fel_lock_ev;
        gx9_flash_diag.lock_comp = g_fel_lock_comp;
        gx9_flash_diag.fel_state = GX9_FEL_LOCKED;
        gx9_flash_locked_ev();
        g_fel_hud_dirty = 1u;
    } else {
        /* Pre-shot Arm ("FEL --"): auto-locks on the very next TTL shot! */
        g_fel_state     = GX9_FEL_ARMED;
        g_fel_hud_dirty = 1u;
        gx9_flash_diag.fel_state = GX9_FEL_ARMED;
    }

    if (g_plain_stable_ticks >= 25u) {
        update_closed_hud(1);
    }
    return 1;
}

/* ---- Compact Live-View Top-Bar HUD Capsule ("FEL --" / "FEL 1/xx") ---- */

static int gx9_flash_fel_visible(void)
{
    if (gx9_fel_mode == 0 || g_fel_state == GX9_FEL_OFF) return 0;
    if (gx9_float_is_open() || !p_plain_shooting()) return 0;
    return gx9_flash_fire_permitted();
}

/* Format "FEL --" or "FEL 1/16" / "FEL 1/16+0.3" / "FEL 1/16-0.3" in 1/3-EV steps */
static void gx9_flash_fel_format_label(char *out)
{
    out[0] = 'F'; out[1] = 'E'; out[2] = 'L'; out[3] = ' ';
    if (g_fel_state != GX9_FEL_LOCKED) {
        out[4] = '-'; out[5] = '-'; out[6] = '\0';
        return;
    }

    int16_t eff = gx9_flash_locked_ev();
    int diff_ev = -(int)eff; /* EV below 1/1 full power (0 .. 1792) */
    if (diff_ev < 0) diff_ev = 0;

    /* 256 = 1.0 EV (3 thirds), ~85.33 per 1/3 EV -> (diff_ev * 3 + 128) >> 8 */
    int thirds = (diff_ev * 3 + 128) >> 8;
    if (thirds < 0)  thirds = 0;
    if (thirds > 22) thirds = 22;

    int stop = (thirds + 1) / 3; /* 0..7 -> 1/1 .. 1/128 */
    if (stop > 7) stop = 7;
    int rem = stop * 3 - thirds; /* -1, 0, or +1 third-stop */
    int denom = 1 << stop;

    int pos = 4;
    out[pos++] = '1';
    out[pos++] = '/';
    pos += fmt_int(out + pos, denom);
    if (rem > 0) {
        out[pos++] = '+'; out[pos++] = '0'; out[pos++] = '.'; out[pos++] = '3';
    } else if (rem < 0) {
        out[pos++] = '-'; out[pos++] = '0'; out[pos++] = '.'; out[pos++] = '3';
    }
    out[pos] = '\0';
}

static uint32_t gx9_flash_fel_hash(void)
{
    char lbl[24];
    gx9_flash_fel_format_label(lbl);
    uint32_t h = (uint32_t)g_fel_state * 257u;
    for (int i = 0; lbl[i]; i++) {
        h = h * 33u ^ (uint8_t)lbl[i];
    }
    return h;
}

/* Periodic 10ms poll on Task 0x08: returns 1 when Live-View HUD needs an immediate redraw */
static int gx9_flash_poll(uint32_t keys, int menu_open)
{
    (void)keys;
    uint8_t unit    = gx9_flash_active_unit();
    int     non_ttl = gx9_flash_is_non_ttl(unit);
    int     permit  = gx9_flash_fire_permitted();

    gx9_flash_diag.single_preflash = (uint8_t)(gx9_single_preflash ? 1u : 0u);
    gx9_flash_diag.fel_mode        = (uint8_t)gx9_fel_mode;
    gx9_flash_diag.cur_unit        = unit;
    gx9_flash_diag.non_ttl_mode    = (uint8_t)(non_ttl ? 1u : 0u);
    gx9_flash_diag.fire_permitted  = (uint8_t)permit;

    if (gx9_fel_mode == 0) {
        if (g_fel_state != GX9_FEL_OFF) {
            gx9_flash_fel_unlock(1);
        }
        g_fel_prev_unit    = unit;
        g_fel_off_debounce = 0u;
    } else if (unit == 0u) {
        /* 40 ms debounce against single-tick hotshoe contact bounce; note that built-in
         * pop-up unit stays 2 continuously throughout xenon capacitor recharge! */
        if (g_fel_prev_unit != 0u) {
            if (++g_fel_off_debounce >= 4u) {
                g_fel_prev_unit    = 0u;
                g_fel_off_debounce = 0u;
                g_fel_have_ttl     = 0u;
                gx9_flash_diag.have_ttl = 0u;
                gx9_flash_fel_unlock(0);
            }
        }
    } else {
        g_fel_off_debounce = 0u;
        if (unit != g_fel_prev_unit) {
            /* Flash newly popped up / attached (or switched between built-in & hotshoe) */
            g_fel_have_ttl = 0u;
            gx9_flash_diag.have_ttl = 0u;
            gx9_flash_fel_unlock(0);
            g_fel_prev_unit = unit;
            if (gx9_fel_mode == 2 && !non_ttl) {
                g_fel_state     = GX9_FEL_ARMED;
                g_fel_hud_dirty = 1u;
                gx9_flash_diag.fel_state = GX9_FEL_ARMED;
            }
        } else if (g_fel_state != GX9_FEL_OFF && non_ttl) {
            /* User switched camera/speedlight into native Manual M or Wireless RC: unlock cleanly */
            gx9_flash_fel_unlock(1);
        }
    }

    if (g_fel_state == GX9_FEL_LOCKED) {
        int16_t prev_eff = gx9_flash_diag.eff_locked_ev;
        if (gx9_flash_locked_ev() != prev_eff) {
            g_fel_hud_dirty = 1u;
        }
    }

    if (!menu_open) {
        uint8_t  cur_vis  = (uint8_t)(gx9_flash_fel_visible() ? 1u : 0u);
        uint32_t cur_hash = cur_vis ? gx9_flash_fel_hash() : 0u;
        if (cur_vis != g_poll_last_vis || (cur_vis && cur_hash != g_poll_last_hash)) {
            g_poll_last_vis  = cur_vis;
            g_poll_last_hash = cur_hash;
            g_fel_hud_dirty  = 1u;
        }
        if (g_fel_hud_dirty) {
            g_fel_hud_dirty = 0u;
            return 1;
        }
    }
    return 0;
}

static void gx9_flash_fel_render_to_hud(uint32_t *fb)
{
    int locked = (g_fel_state == GX9_FEL_LOCKED);
    char lbl[24];
    gx9_flash_fel_format_label(lbl);

    const font *fn = (!locked || strlen(lbl) <= 9u) ? &F_SMALL : &F_XS;
    int base_y = (fn == &F_SMALL) ? 19 : 18;
    int fel_prefix_w = 0;
    int tw;
    if (!locked) {
        fel_prefix_w = g_text_w(&F_SMALL, "FEL");
        tw = 20 + fel_prefix_w + 18 + 9;
    } else {
        tw = g_text_w(fn, lbl) + 26;
    }
    if (tw < 74)    tw = 74;
    if (tw > FEL_W) tw = FEL_W;
    /* Align pill center to x = 234 (FEL_X + 58), directly underneath stock flash icon (x=224..245) */
    int sx = (FEL_W - tw) / 2;
    if (sx < 0) sx = 0;
    if (sx + tw > FEL_W) sx = FEL_W - tw;

    u32 dot_c = locked ? RGB(255, 179, 22) : RGB(64, 204, 255);
    u32 txt_c = locked ? RGB(255, 206, 72) : RGB(242, 244, 248);

    memset(g_chip_spr, 0, (uint32_t)(FEL_W * FEL_H) * sizeof(u32));
    g_target(g_chip_spr, 0, 0, FEL_W, FEL_H, FEL_W);
    g_clip(0, 0, FEL_W, FEL_H);
    g_rrect(sx, 1, tw, 24, 12, RGBA(16, 16, 19, 222));
    g_rrect(sx + 8, 9, 8, 8, 4, dot_c);
    if (!locked) {
        /* Draw "FEL" + two crisp distinct 5x2 px dashes separated by a 3px gap ("FEL --") */
        g_textb_fit(&F_SMALL, sx + 20, 19, "FEL", txt_c, 0, tw - 24);
        int dx = sx + 20 + fel_prefix_w + 5;
        g_fill(dx,     13, 5, 2, txt_c);
        g_fill(dx + 8, 13, 5, 2, txt_c);
    } else {
        g_textb_fit(fn, sx + 20, base_y, lbl, txt_c, 0, tw - 24);
    }
    g_noclip();

    for (int j = 0; j < FEL_H; j++) {
        uint32_t *row = fb + (uint32_t)(FEL_Y + j) * GX9_OSD_W + (uint32_t)FEL_X;
        const u32 *src = g_chip_spr + j * FEL_W;
        for (int i = 0; i < FEL_W; i++) {
            u32 c = src[i];
            if (c >> 24) row[i] = argb_to_rgba(c);
        }
    }
}

#endif /* GX9_FLASH_INC */
