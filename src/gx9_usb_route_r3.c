/*
 * GX9 NOVA Temporary Live-View USB Service Route Tool — r3 (nova/gx9_usb_route_r3.c)
 *
 * Isolated soft-float ARMv7 Thumb compilation unit built on top of #80 (T02b_usb_route_r2),
 * adding strictly one-way, asynchronous active NOVA Engineering USB (04DA:2370) -> stock
 * GX9 PC Mass Storage (04DA:2372) handoff while the USB cable remains connected.
 *
 * Verified GX9 V1.5 Stock PC Mass Storage & SD Handoff Path (program.bin + postboot1/5.bin,
 * cross-checked in Dual-Task 0x76/0x77 model and 3-core pvc02v RTOS):
 *   1. Stock Setup -> USB Mode (eep_ow shadow 0x03EAF41F / live 0x0613B937):
 *        0 = Select on connection (0x04256B9A -> 0x04255EF2 stock selection screen)
 *        1 = PC (Mass Storage: 0x04256BA0 -> 0x041B2228 -> 0x042603C4 LUN 0 registration ->
 *            0x042529FA -> 0x04260122(0) -> internal req 0 -> postboot5 task 0x77 0x05401FAE
 *            builds 04DA:2372, interface 08/06/50 Bulk-Only Mass Storage descriptors)
 *        2 = PictBridge(PTP) (0x04260122(1) -> internal req 1)
 *        3 = USB Power Supply (0x04260122(5) -> internal req 8, 04DA:2381)
 *   2. Why full top_state 1 -> 3 transition on Main UI Task 0xC1 is mandatory:
 *      - In Live View (top_state == 1), SD slot 0 is mounted by the camera's internal FAT
 *        filesystem (*(uint8_t *)0x05EC6950 == 2, *(uint8_t *)0x05EC6952 == 2). Calling
 *        0x04260122(0) directly from top_state == 1 skips exiting shooting mode, skips
 *        0x041B0630 SD FAT unmount, and skips 0x041B2228 -> 0x042603C4 LUN 0 block handoff.
 *      - nova_tick() executes every 10 ms on Key-Scan Task 0x08 (0x03F793CE), whereas
 *        top_state transitions run on Main UI Task 0xC1 (0x03F6D620 -> 0x041B1586).
 *      - Stock 0x041B1632(3, 0) queues top_state = 3 in 0x05EC7090 (+0x30/+0x58/+0x5C),
 *        and non-blocking 0x0421ACF4(0xC1, 0x08, 0xE8, 0, 0x000E8003, 0, 0, 0) wakes Task 0xC1
 *        to execute 0x041B1586 -> 0x041B0E60 -> 0x041B0A06 on Task 0xC1's own stack:
 *          * exits Live View / shooting pipeline and saves prev_top = 1 in 0x05EC70A0
 *            (so later physical cable unplug runs 0x04143A88 -> 0x041B1566(1, 0) cleanly);
 *          * waits for SD flush idle (0x041B2626) and unmounts camera FAT (0x041B0630 ->
 *            0x05EC6950: 2 -> 3 -> 6, 0x05EC6952: 2 -> 0);
 *          * opens stock top_state == 3 USB screen (0x04256A40 -> 0x04256B72) and starts
 *            stock PC Mass Storage (04DA:2372) when USB Mode == 1 (or stock USB Mode
 *            selection popup when USB Mode == 0).
 *   3. NOVA SD & HUD isolation during R3 handoff and top_state == 3:
 *      - On GX9 V1.5, *(uint16_t *)0x05EC0B4C remains 0x1001 during top_state == 3
 *        (*(uint8_t *)0x05EC0B4E changes instead). Wrapping p_plain_shooting(), p_file_write(),
 *        and p_file_remove() ensures NOVA withdraws its closed-menu HUD and never writes
 *        NOVA.CFG / NOVACSnn.BIN to the SD card while R3 is switching or top_state == 3 owns SD.
 */
#include <stdint.h>
#include "menu.h"
#include "i18n.h"

#define GX9_USB_ROUTE_GATE     (*(volatile uint8_t  *)(0x05EC6EB4u + 0x01u)) /* 0x05EC6EB5 */
#define GX9_USB_ROUTE_MODE     (*(volatile uint8_t  *)(0x05EC6EB4u + 0x02u)) /* 0x05EC6EB6 */
#define GX9_USB_CTRL_STATE     (*(volatile const uint32_t *)(0x05EC9698u + 0x04u)) /* 0x05EC969C */
#define GX9_USB_CTRL_MODE      (*(volatile const uint32_t *)(0x05EC9698u + 0x10u)) /* 0x05EC96A8 */
#define GX9_VBUS_LIVE_REG30    (*(volatile const uint32_t *)(0x0612A210u + 0x30u)) /* 0x0612A240 */
#define GX9_VBUS_LATCH_REG30   (*(volatile const uint32_t *)(0x0612A264u + 0x30u)) /* 0x0612A294 */

#define GX9_TOP_STATE          (*(volatile const uint32_t *)0x05EC7098u)
#define GX9_TOP_BUSY_B0        (*(volatile const uint32_t *)0x05EC70B0u)
#define GX9_TOP_PHASE          (*(volatile const uint32_t *)0x05EC70BCu)
#define GX9_TOP_QUEUED         (*(volatile const uint32_t *)0x05EC70C0u)
#define GX9_POWEROFF_REQ       (*(volatile const uint32_t *)0x05EC70CCu)

#define GX9_USB_EEP_MODE       (*(volatile const uint8_t  *)0x03EAF41Fu) /* Read-only */
#define GX9_USB_RAM_MODE       (*(volatile const uint8_t  *)0x0613B937u) /* Read-only */
#define GX9_SD_UNMOUNT_BUSY    (*(volatile const uint8_t  *)0x05EC6955u)
#define GX9_CAPTURE_PENDING    (*(volatile const uint32_t *)0x05EC985Cu)
#define GX9_RAW_SHUTTER_KEYS   (*(volatile const uint8_t  *)0x062191A8u)

/* postboot5 tasks 0x76 (APP) & 0x77 (DEVICE) engineering 04DA:2370 transfer state (Read-only) */
#define GX9_PB5_APP_REQ        (*(volatile const uint16_t *)0x089B8650u)
#define GX9_PB5_APP_LOCK       (*(volatile const uint8_t  *)0x089B871Cu)
#define GX9_PB5_RPC_STATE      (*(volatile const uint16_t *)0x08AA7B6Cu)
#define GX9_PB5_BULK_STATE     (*(volatile const uint32_t *)0x08AA99E8u)
#define GX9_PB5_BULK_IN_PEND   (*(volatile const uint32_t *)0x08AA99F0u)
#define GX9_PB5_BULK_OUT_PEND  (*(volatile const uint32_t *)0x08AA99F4u)

#define GX9_SVC_GET_STATE      ((uint16_t (*)(void))0x041AE2C7u)
#define GX9_USB_STOP           ((int (*)(void))0x042601E9u)
#define GX9_USB_ALLOWED        ((int (*)(void))0x04260537u)
#define GX9_MOVIE_BUSY         ((int (*)(int))0x041870C5u)
#define GX9_SD_FLUSH_BUSY      ((int (*)(void))0x041B2627u)
#define GX9_QUEUE_TOP          ((void (*)(uint32_t, uint32_t))0x041B1633u)

typedef int (*gx9_send_msg_fn)(uint32_t dst_task, uint32_t src_task,
                               uint32_t group, uint32_t prio,
                               uint32_t msg_code, uint32_t payload,
                               uint32_t arg6, int32_t timeout);
#define GX9_SEND_MSG           ((gx9_send_msg_fn)0x0421ACF5u)

#define GX9_R3_STOP_TIMEOUT_MS     3000u
#define GX9_R3_STORAGE_TIMEOUT_MS  3000u
#define GX9_R3_ZERO_SETTLE_TICKS   2u

enum {
    R3_IDLE         = 0u,
    R3_WAIT_STOP    = 1u,
    R3_WAIT_STORAGE = 2u
};

extern int  real_p_plain_shooting(void);
extern int  real_p_file_write(const char *path, const void *src, uint32_t len);
extern int  real_p_file_remove(const char *path);
extern void real_g9p_tick(uint32_t now, int menu_open);
extern int  p_recording(void);

static uint8_t  g_nova_armed   = 0u;
static uint8_t  g_saved_eb5    = 0u;
static uint8_t  g_saved_eb6    = 2u;

static uint8_t  g_r3_phase     = R3_IDLE;
static uint8_t  g_r3_t0_valid  = 0u;
static uint8_t  g_r3_zero_ticks = 0u;
static uint8_t  g_have_tick_ms = 0u;
static uint32_t g_last_tick_ms = 0u;
static uint32_t g_r3_t0_ms     = 0u;

static inline void usb_route_dmb(void)
{
    __asm__ volatile("dmb sy" ::: "memory");
}

static int usb_route_is_svc_mode(uint32_t mode)
{
    return (mode == 2u || mode == 3u) ? 1 : 0;
}

static int usb_route_cable_latched(void)
{
    return ((GX9_VBUS_LATCH_REG30 & 0x00000300u) != 0u ||
            (GX9_VBUS_LIVE_REG30  & 0x00000300u) != 0u ||
            GX9_TOP_STATE == 3u) ? 1 : 0;
}

static int usb_route_vbus_still_connected(void)
{
    return ((GX9_VBUS_LIVE_REG30  & 0x00000300u) == 0x00000100u &&
            (GX9_VBUS_LATCH_REG30 & 0x00000300u) == 0x00000100u) ? 1 : 0;
}

static int usb_route_owned_live(uint16_t body, uint8_t eb5, uint8_t eb6)
{
    return (g_nova_armed && body == 1u && eb5 == 2u && eb6 == 2u) ? 1 : 0;
}

static int usb_route_is_known_retail_idle(uint16_t body, uint8_t eb5, uint8_t eb6)
{
    return (body == 1u &&
            (eb5 == 0u || eb5 == 1u) &&
            (eb6 == 0u || eb6 == 2u)) ? 1 : 0;
}

static int usb_route_is_known_external_svc(uint16_t body, uint8_t eb5, uint8_t eb6)
{
    if ((body == 0u || body == 2u) && (eb6 == 2u || eb6 == 3u)) {
        return 1;
    }
    if (body == 1u && eb5 == 2u && (eb6 == 2u || eb6 == 3u)) {
        return 1;
    }
    return 0;
}

static int usb_route_shutting_down(void)
{
    if (GX9_POWEROFF_REQ != 0u) return 1;
    if (GX9_TOP_STATE != 1u) return 1;
    if (GX9_TOP_PHASE != 0u) return 1;
    if (GX9_TOP_QUEUED != 0xFFu) return 1;
    return 0;
}

static int usb_route_pc_storage_cfg_ok(void)
{
    uint8_t eep_m = GX9_USB_EEP_MODE;
    uint8_t ram_m = GX9_USB_RAM_MODE;
    return (eep_m <= 1u && ram_m <= 1u) ? 1 : 0;
}

static int usb_route_eng_comm_idle(void)
{
    uint16_t app_req = GX9_PB5_APP_REQ;
    uint16_t rpc_st  = GX9_PB5_RPC_STATE;
    uint32_t blk_st  = GX9_PB5_BULK_STATE;

    if (app_req != 4u) return 0;
    if (GX9_PB5_APP_LOCK != 0u) return 0;
    if (rpc_st == 2u || rpc_st == 4u) return 0;
    if (blk_st == 2u || blk_st == 4u) return 0;
    if (GX9_PB5_BULK_IN_PEND != 0u || GX9_PB5_BULK_OUT_PEND != 0u) return 0;
    return 1;
}

static int usb_route_camera_sd_idle(void)
{
    if (usb_route_shutting_down()) return 0;
    if (GX9_TOP_BUSY_B0 != 0u) return 0;
    if (p_recording() || GX9_MOVIE_BUSY(0) != 0) return 0;
    if (GX9_SD_FLUSH_BUSY() != 0 || GX9_SD_UNMOUNT_BUSY == 1u) return 0;
    if (GX9_CAPTURE_PENDING != 0u) return 0;
    if ((GX9_RAW_SHUTTER_KEYS & 0x03u) != 0u) return 0;
    /* Stock 0x04260536 checks modal/popup idle AND all valid GX9 Live View screen IDs
     * (0x1001, 0x10D8, 0x10CB..0x10CF, 0x110B, etc.), rejecting stock menus/dialogs (e.g. 0x2004). */
    if (GX9_USB_ALLOWED() == 0) return 0;
    return 1;
}

static void usb_route_restore_saved_ram(void)
{
    GX9_USB_ROUTE_GATE = g_saved_eb5;
    usb_route_dmb();
    GX9_USB_ROUTE_MODE = g_saved_eb6;
    usb_route_dmb();
    g_nova_armed = 0u;
}

static void usb_route_cancel_r3(void)
{
    g_r3_phase = R3_IDLE;
    g_r3_t0_valid = 0u;
    g_r3_zero_ticks = 0u;
}

/* Platform wrappers keeping NOVA HUD and NOVA.CFG / NOVACSnn.BIN SD writes out of top_state == 3 */
int p_plain_shooting(void)
{
    if (g_r3_phase != R3_IDLE || GX9_TOP_STATE == 3u) {
        return 0;
    }
    return real_p_plain_shooting();
}

int p_file_write(const char *path, const void *src, uint32_t len)
{
    uint32_t st   = GX9_USB_CTRL_STATE;
    uint32_t mode = GX9_USB_CTRL_MODE;
    if (g_r3_phase != R3_IDLE || GX9_TOP_STATE == 3u ||
        (st != 0u && !usb_route_is_svc_mode(mode))) {
        return -1;
    }
    return real_p_file_write(path, src, len);
}

int p_file_remove(const char *path)
{
    uint32_t st   = GX9_USB_CTRL_STATE;
    uint32_t mode = GX9_USB_CTRL_MODE;
    if (g_r3_phase != R3_IDLE || GX9_TOP_STATE == 3u ||
        (st != 0u && !usb_route_is_svc_mode(mode))) {
        return -1;
    }
    return real_p_file_remove(path);
}

int gx9_usb_route_is_armed(void)
{
    return (int)g_nova_armed;
}

int gx9_usb_route_r3_phase(void)
{
    return (int)g_r3_phase;
}

int gx9_usb_route_enable(int show_toast)
{
    if (g_r3_phase != R3_IDLE) {
        if (show_toast) {
            menu_toast(tr("正在切换至 PC 存储，请稍候"), 2200);
        }
        return -1;
    }

    uint16_t body = GX9_SVC_GET_STATE();
    uint32_t st   = GX9_USB_CTRL_STATE;
    uint8_t  eb5  = GX9_USB_ROUTE_GATE;
    uint8_t  eb6  = GX9_USB_ROUTE_MODE;

    if (g_nova_armed) {
        if (!usb_route_owned_live(body, eb5, eb6)) {
            g_nova_armed = 0u;
            if (show_toast) {
                menu_toast(tr("路由状态已外部变更，保留当前原厂值"), 2400);
            }
            return -1;
        }
        if (st == 0u && !usb_route_cable_latched()) {
            if (show_toast) {
                menu_toast(tr("取景态工程路由已就绪，退回取景后插线"), 2200);
            }
            return 0;
        }
        if (show_toast) {
            menu_toast(tr("请先拔下 USB 线并等待空闲"), 2400);
        }
        return -1;
    }

    if (usb_route_is_known_external_svc(body, eb5, eb6)) {
        if (show_toast) {
            menu_toast(tr("当前已由机身工程态启用工程路由"), 2400);
        }
        return -1;
    }

    if (!usb_route_is_known_retail_idle(body, eb5, eb6)) {
        if (show_toast) {
            menu_toast(tr("USB 路由初值异常，已拒绝修改"), 2400);
        }
        return -1;
    }

    if (st != 0u) {
        if (show_toast) {
            menu_toast(tr("请先安全断开当前 USB 连接"), 2400);
        }
        return -1;
    }

    if (usb_route_cable_latched()) {
        if (show_toast) {
            menu_toast(tr("请先拔下 USB 线再启用"), 2400);
        }
        return -1;
    }

    g_saved_eb5 = eb5;
    g_saved_eb6 = eb6;
    GX9_USB_ROUTE_MODE = 2u;
    usb_route_dmb();
    GX9_USB_ROUTE_GATE = 2u;
    usb_route_dmb();
    g_nova_armed = 1u;

    if (show_toast) {
        menu_toast(tr("已启用取景态工程路由，退回取景后插线"), 2400);
    }
    return 0;
}

int gx9_usb_route_disable(int show_toast)
{
    if (g_r3_phase != R3_IDLE) {
        if (show_toast) {
            menu_toast(tr("正在切换至 PC 存储，请稍候"), 2200);
        }
        return -1;
    }

    uint16_t body = GX9_SVC_GET_STATE();
    uint32_t st   = GX9_USB_CTRL_STATE;
    uint32_t mode = GX9_USB_CTRL_MODE;
    uint8_t  eb5  = GX9_USB_ROUTE_GATE;
    uint8_t  eb6  = GX9_USB_ROUTE_MODE;

    if (!g_nova_armed) {
        if (usb_route_is_known_external_svc(body, eb5, eb6)) {
            if (show_toast) {
                menu_toast(tr("机身工程态路由需断电重启退出"), 2400);
            }
            return -1;
        }
        if (!usb_route_is_known_retail_idle(body, eb5, eb6)) {
            if (show_toast) {
                menu_toast(tr("USB 路由初值异常，已拒绝修改"), 2400);
            }
            return -1;
        }
        if (st != 0u || usb_route_cable_latched()) {
            if (show_toast) {
                menu_toast(tr("请先拔下 USB 线并等待空闲"), 2400);
            }
            return -1;
        }
        if (show_toast) {
            menu_toast(tr("工程 USB 路由未启用"), 2000);
        }
        return -1;
    }

    if (!usb_route_owned_live(body, eb5, eb6)) {
        g_nova_armed = 0u;
        if (show_toast) {
            menu_toast(tr("路由状态已外部变更，保留当前原厂值"), 2400);
        }
        return -1;
    }

    /* Unplugged disable: exact #80 behavior (restore saved RAM route bytes, 0 USB IPC) */
    if (st == 0u && !usb_route_cable_latched()) {
        usb_route_restore_saved_ram();
        if (show_toast) {
            menu_toast(tr("已关闭临时工程 USB 路由"), 2000);
        }
        return 0;
    }

    if (!(st == 2u && mode == 2u)) {
        if (show_toast) {
            menu_toast(tr("请先拔下 USB 线并等待空闲"), 2400);
        }
        return -1;
    }

    /* Cable-connected active NOVA engineering session (04DA:2370 -> Stock PC Mass Storage) */
    if (!usb_route_vbus_still_connected()) {
        if (show_toast) {
            menu_toast(tr("USB 线连接不稳定，请手动拔插 USB 线"), 2600);
        }
        return -1;
    }

    if (!usb_route_pc_storage_cfg_ok()) {
        if (show_toast) {
            menu_toast(tr("机身 USB 模式非 PC 存储，请先设为 PC"), 2600);
        }
        return -1;
    }

    if (!usb_route_eng_comm_idle()) {
        if (show_toast) {
            menu_toast(tr("USB 工程通信忙碌，请稍候再试"), 2400);
        }
        return -1;
    }

    if (!usb_route_camera_sd_idle()) {
        if (show_toast) {
            menu_toast(tr("相机或存储卡忙碌，请空闲后再试"), 2400);
        }
        return -1;
    }

    usb_route_restore_saved_ram();
    if (GX9_USB_STOP() == 0) {
        usb_route_cancel_r3();
        if (show_toast) {
            menu_toast(tr("工程会话状态变化，请手动拔插 USB 线"), 2600);
        }
        return -1;
    }

    g_r3_phase = R3_WAIT_STOP;
    g_r3_t0_ms = g_have_tick_ms ? g_last_tick_ms : 0u;
    g_r3_t0_valid = g_have_tick_ms;
    g_r3_zero_ticks = 0u;

    if (show_toast) {
        menu_toast(tr("正在断开工程模式并切换至 PC 存储..."), 2400);
    }
    return 0;
}

int gx9_usb_route_on_reset(void)
{
    if (g_r3_phase != R3_IDLE) {
        usb_route_cancel_r3();
        if (GX9_USB_CTRL_STATE != 0u || usb_route_cable_latched()) {
            menu_toast(tr("已取消存储切换；请拔线待空闲后再重置"), 2600);
            return -1;
        }
        return 0;
    }

    if (!g_nova_armed) {
        return 0;
    }

    uint16_t body = GX9_SVC_GET_STATE();
    uint32_t st   = GX9_USB_CTRL_STATE;
    uint32_t mode = GX9_USB_CTRL_MODE;
    uint8_t  eb5  = GX9_USB_ROUTE_GATE;
    uint8_t  eb6  = GX9_USB_ROUTE_MODE;

    if (!usb_route_owned_live(body, eb5, eb6)) {
        g_nova_armed = 0u;
        menu_toast(tr("路由状态已外部变更，保留当前原厂值"), 2400);
        return -1;
    }

    if ((st == 0u && !usb_route_cable_latched()) || (st == 2u && mode == 2u)) {
        usb_route_restore_saved_ram();
        return 0;
    }

    menu_toast(tr("USB 状态忙碌，请拔线等待空闲后再重置"), 2400);
    return -1;
}

void gx9_usb_route_wifi_suspend(void)
{
    g_r3_phase = R3_IDLE;
    g_r3_t0_valid = 0u;
    g_r3_zero_ticks = 0u;
    if (g_nova_armed && GX9_USB_CTRL_STATE == 0u && !usb_route_cable_latched()) {
        usb_route_restore_saved_ram();
    }
}

void gx9_usb_route_toggle(void)
{
    if (g_r3_phase != R3_IDLE) {
        menu_toast(tr("正在切换至 PC 存储，请稍候"), 2200);
        return;
    }
    if (g_nova_armed) {
        (void)gx9_usb_route_disable(1);
    } else {
        (void)gx9_usb_route_enable(1);
    }
}

void gx9_usb_route_tick(uint32_t now, int menu_open)
{
    g_last_tick_ms = now;
    g_have_tick_ms = 1u;

    if (g_r3_phase == R3_IDLE) {
        return;
    }

    if (!g_r3_t0_valid) {
        g_r3_t0_ms = now;
        g_r3_t0_valid = 1u;
    }

    if (g_r3_phase == R3_WAIT_STOP) {
        /* 1. Never block or race power-off / external top_state transition */
        if (usb_route_shutting_down()) {
            usb_route_cancel_r3();
            return;
        }

        /* 2. Physical cable unplugged before release completed */
        if (!usb_route_vbus_still_connected()) {
            usb_route_cancel_r3();
            menu_toast(tr("USB 线已拔出，已取消切换存储"), 2400);
            return;
        }

        uint16_t body = GX9_SVC_GET_STATE();
        uint32_t st   = GX9_USB_CTRL_STATE;
        uint32_t mode = GX9_USB_CTRL_MODE;
        uint8_t  eb5  = GX9_USB_ROUTE_GATE;
        uint8_t  eb6  = GX9_USB_ROUTE_MODE;

        /* 3. Unexpected ownership or controller state mutation */
        if (!usb_route_is_known_retail_idle(body, eb5, eb6) ||
            (st != 3u && st != 0u) ||
            (st == 3u && mode != 2u)) {
            usb_route_cancel_r3();
            menu_toast(tr("USB 状态异常变化，请手动拔插 USB 线"), 2600);
            return;
        }

        if (st == 3u) {
            g_r3_zero_ticks = 0u;
            if ((now - g_r3_t0_ms) >= GX9_R3_STOP_TIMEOUT_MS) {
                usb_route_cancel_r3();
                menu_toast(tr("断开工程会话超时，请手动拔插 USB 线"), 2800);
            }
            return;
        }

        /* st == 0: wait 2 consecutive 10 ms ticks so Task 0x08 pin scan refreshes 0x0612A294 */
        if (++g_r3_zero_ticks < GX9_R3_ZERO_SETTLE_TICKS) {
            return;
        }

        if (!usb_route_vbus_still_connected()) {
            usb_route_cancel_r3();
            menu_toast(tr("USB 线已拔出，已取消切换存储"), 2400);
            return;
        }

        if (!usb_route_pc_storage_cfg_ok()) {
            usb_route_cancel_r3();
            menu_toast(tr("机身 USB 模式非 PC 存储，请先设为 PC"), 2600);
            return;
        }

        if (!usb_route_camera_sd_idle()) {
            usb_route_cancel_r3();
            menu_toast(tr("相机忙碌已取消切换，请手动拔插 USB 线"), 2600);
            return;
        }

        /* Withdraw NOVA OSD menu before Task 0xC1 switches top_state 1 -> 3 */
        if (menu_open || menu_is_open()) {
            menu_close();
        }

        g_r3_phase = R3_WAIT_STORAGE;
        g_r3_t0_ms = now;
        g_r3_t0_valid = 1u;
        g_r3_zero_ticks = 0u;

        GX9_QUEUE_TOP(3u, 0u);
        usb_route_dmb();
        (void)GX9_SEND_MSG(0xC1u, 0x08u, 0xE8u, 0u, 0x000E8003u, 0u, 0u, 0);
        return;
    }

    /* R3_WAIT_STORAGE: monitor Task 0xC1 top_state 1 -> 3 + stock PC Storage startup */
    if (GX9_POWEROFF_REQ != 0u || GX9_TOP_STATE == 0u) {
        usb_route_cancel_r3();
        return;
    }

    if (!usb_route_cable_latched()) {
        usb_route_cancel_r3();
        return;
    }

    if (GX9_TOP_STATE == 3u && GX9_TOP_PHASE == 0u) {
        uint32_t st   = GX9_USB_CTRL_STATE;
        uint32_t mode = GX9_USB_CTRL_MODE;
        if (((st == 1u || st == 2u) && mode == 0u) || GX9_USB_EEP_MODE == 0u) {
            usb_route_cancel_r3();
            return;
        }
    }

    if ((now - g_r3_t0_ms) >= GX9_R3_STORAGE_TIMEOUT_MS) {
        usb_route_cancel_r3();
        if (GX9_TOP_STATE == 1u) {
            menu_toast(tr("进入 PC 存储超时，请手动拔插 USB 线"), 2800);
        }
    }
}

void g9p_tick(uint32_t now, int menu_open)
{
    real_g9p_tick(now, menu_open);
    gx9_usb_route_tick(now, menu_open);
}

const char *gx9_usb_route_status_text(void)
{
    if (g_r3_phase != R3_IDLE) {
        return tr("切换存储中");
    }

    uint16_t body = GX9_SVC_GET_STATE();
    uint32_t st   = GX9_USB_CTRL_STATE;
    uint32_t mode = GX9_USB_CTRL_MODE;
    uint8_t  eb5  = GX9_USB_ROUTE_GATE;
    uint8_t  eb6  = GX9_USB_ROUTE_MODE;
    int      owned = usb_route_owned_live(body, eb5, eb6);

    if (st != 0u) {
        if (usb_route_is_svc_mode(mode)) {
            if (st == 1u) {
                return tr("启动请求中");
            }
            if (st == 2u) {
                if (owned) {
                    return tr("本机已响应");
                }
                if (usb_route_is_known_external_svc(body, eb5, eb6)) {
                    return tr("机身工程响应");
                }
                if (usb_route_is_known_retail_idle(body, eb5, eb6)) {
                    return tr("待拔线结束");
                }
                return tr("状态异常");
            }
            if (st == 3u) {
                return tr("断开处理中");
            }
            return tr("状态异常");
        }
        return tr("普通USB占用");
    }

    if (!owned &&
        !usb_route_is_known_external_svc(body, eb5, eb6) &&
        !usb_route_is_known_retail_idle(body, eb5, eb6)) {
        return tr("状态异常");
    }
    if (usb_route_cable_latched()) {
        return tr("USB线已接入");
    }
    if (owned) {
        return tr("待插线(取景)");
    }
    if (usb_route_is_known_external_svc(body, eb5, eb6)) {
        return tr("机身工程路由");
    }
    return tr("未启用");
}
