/*
 * Panasonic LUMIX DC-GX9 (pvc02v) board emulation.
 *
 * Minimal machine to bring up the GX9 boot chain:
 *   loader1 (flash @0) -> loader2 (SRAM) -> loader3 (SRAM) -> program (RTOS)
 *
 * Modeled after the S5 machine (pvc03v.c in Luminol/qemu), but written
 * fresh in C for the GX9 memory map recovered from the firmware loaders:
 *
 *   DDR         0x80000000  512 MiB   (machine->ram)
 *   low alias   0x00000000  -> DDR[0 .. 512M]   (cached alias; program runs here)
 *   SRAM        0x60000000    1 MiB   (loader2/dram_sleep/wake tables/loader3)
 *   GIC dist    0x70001000             GIC-400
 *   GIC cpuif   0x70002000             stride 0x8000
 *   irq ctrl    0x70001f00  256 B     (RAM-backed, no-op)
 *   sysctl      0x7c000000    4 MiB   (RAM-backed clock/reset/DDR, no-op)
 *   bootwin reg 0x7c15024c            (write 0xA00 -> remap 0x0 to SRAM)
 *
 * Boot images are loaded externally with -device loader (see run_pvc02v.sh).
 */
#include "qemu/osdep.h"
#include <stdlib.h>
#include <string.h>
#include "qemu/units.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "hw/boards.h"
#include "hw/arm/boot.h"
#include "hw/intc/arm_gic.h"
#include "hw/loader.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "sysemu/sysemu.h"
#include "exec/address-spaces.h"
#include "exec/cpu-common.h"
#include "qemu/log.h"
#include "target/arm/cpu.h"
#include "sysemu/hw_accel.h"
#include "qemu/main-loop.h"
#include "ui/console.h"
#include "ui/input.h"
#include "hw/sd/sd.h"
#include "sysemu/blockdev.h"
#include "sysemu/block-backend.h"
#include "sysemu/runstate.h"
#include <fcntl.h>
#include <math.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <dispatch/dispatch.h>
#endif

static inline void pvc02v_parallel_for(size_t count,
                                       void (*fn)(size_t idx, void *ctx),
                                       void *ctx)
{
    if (count == 0) {
        return;
    }
    if (count == 1) {
        fn(0, ctx);
        return;
    }
#ifdef __APPLE__
    dispatch_queue_t q = dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0);
    dispatch_apply(count, q, ^(size_t i) {
        fn(i, ctx);
    });
#else
    for (size_t i = 0; i < count; i++) {
        fn(i, ctx);
    }
#endif
}
#ifdef _WIN32
/* windows.h comes in via qemu/osdep.h -> sysemu/os-win32.h.
 * Route fopen() through glib so UTF-8 (e.g. Chinese) paths work. */
#include <glib/gstdio.h>
#undef fopen
#define fopen g_fopen
#define PVC02V_TMP_DIR g_get_tmp_dir()
#else
#include <sys/mman.h>
#define PVC02V_TMP_DIR "/tmp"
#endif

#define PVC02V_MAX_CPUS       4
#define PVC02V_RAM_BASE       0x80000000ULL
#define PVC02V_RAM_SIZE       (1024 * MiB)  /* 真机 DDR 1GB：0x20000000+ 是堆区 */
#define PVC02V_SRAM_BASE      0x60000000ULL
#define PVC02V_SRAM_SIZE      (1 * MiB)
#define PVC02V_SRAM2_BASE     0x60100000ULL   /* 第二 SRAM bank（RTOS 表拷贝目标） */
#define PVC02V_SRAM2_SIZE     (1 * MiB)
#define PVC02V_VENUS_BASE     0xF0000000ULL   /* Venus YC 压缩缓冲窗口（128MiB RAM） */
#define PVC02V_VENUS_SIZE     0x08000000ULL
#define PVC02V_SEC_BOOT       0x03E80004ULL   /* program boot 分发（固件自建栈+rendezvous） */
#define PVC02V_RENDEZVOUS     0x000209C0ULL   /* SMP 屏障表基址（低 RAM/DDR） */
#define PVC02V_SMP_MAILBOX    0x05ED1BCCULL   /* CPU0→副核 rendezvous 发起标志 */
#define PVC02V_SMP_POISON     0xF0F0F0F0u
#define PVC02V_TICK_DESC      0x0617F750ULL   /* RTOS tick 描述符（自指针，[+4]=SGI号） */
#define PVC02V_TICK_SGI       14u             /* tick = SGI14（GX9 与 S5 同构） */
#define PVC02V_FTL_MAP0       0x0614FF1CULL   /* FTL 逻辑块0映射（应=0x62=物理块98） */
#define PVC02V_EEPROM_IMG     0x06126F08ULL   /* EEPROM 镜像字（bit6 决定 postboot 拷贝） */
#define PVC02V_GIC_DIST       0x70001000ULL
#define PVC02V_GIC_CPUIF      0x70002000ULL
#define PVC02V_GIC_STRIDE     0x8000ULL
#define PVC02V_SP804_BASE     0x7F020000ULL
#define PVC02V_SP804_STRIDE   0x1000ULL
#define PVC02V_SP804_COUNT    13
#define PVC02V_SP804_CHANNELS (PVC02V_SP804_COUNT * 2)
#define TYPE_SP804 "sp804"
#define PVC02V_DDR_PHY_BASE   0x7C3C0000ULL
#define PVC02V_DDR_PHY_SIZE   0x20000
#define PVC02V_SYSCTL_BASE    0x7c000000ULL
#define PVC02V_SYSCTL_SIZE    (4 * MiB)
#define PVC02V_IRQCTRL_BASE   0x70001f00ULL
#define PVC02V_IRQCTRL_SIZE   0x100ULL
#define PVC02V_BOOTWIN_ADDR   0x7c15024cULL
#define PVC02V_BOOTWIN_MAGIC  0xA00ULL
#define PVC02V_FLASH_BASE     0x60001000ULL
#define PVC02V_FLASH_SIZE     0x100ULL
#define PVC02V_NAND_PAGE_SIZE 2112
/* DMP SMAPH-H GPU：与 S5 同核同址（P5_S5_DISPLAY_REFERENCE.md §6.1）。
 * 驱动在 postboot1.bin（0x07E3E8xx），完成 IRQ 按同族推断 256/257/258。 */
#define PVC02V_DMP_BASE       0x7C168000ULL
#define PVC02V_DMP_SIZE       0x3000ULL
#define PVC02V_DMP_RAM_OFF    0x168000      /* sysctl RAM 镜像偏移（pmemsave 观察） */
#define PVC02V_IRQ_DMP_RENDER (256 - 32)
#define PVC02V_IRQ_DMP_SURF   (257 - 32)
#define PVC02V_IRQ_DMP_BLT    (258 - 32)
/* AVIO 显示时序 VD 脉冲（INTID 按 S5 同族推断，P5 报告 §2/§6.5）
 * Sensor/ISP VD 脉冲：program.bin 0x041280B0/0x04123DF0 使能 INTID 192(0xC0)/193(0xC1)，
 * 驱动 0x0412420A -> 0x0002C101 -> mbx 0x5C -> 0x040A6356 -> 0x0002C301 ->
 * [0x05EC7090]=0x0F -> 0x0426584E(0) 自动解除开机 OSD 抑制。 */
#define PVC02V_IRQ_SENSOR_VD0    (192 - 32)
#define PVC02V_IRQ_SENSOR_VD1    (193 - 32)
#define PVC02V_IRQ_AVIO_VD_START (196 - 32)
#define PVC02V_IRQ_AVIO_VD0      (230 - 32)
/* Note: INTID 231..233 belong to CODEC CH0 (proven via GX9 ISR table 0x0635DB7C:
 * 231=CODEC0 DMA ISR 0x04094CE4, 232/233=CODEC0 AVC ISRs 0x0414C0A8/0x0414C0A0),
 * NOT AVIO VD, so pvc02v_vd_irq_tick must not drive them. */
/* Panasonic UniPhier / TMIO-SD 控制器（0x7C300000 Core + 0x7C300800 Internal DMAC）
 * 描述符表 program.bin 0x0436C5BC: INTID=0x57(87), base=0x7C300000, dma=0x7C300800 */
#define PVC02V_SD_BASE           0x7C300000ULL
#define PVC02V_SD_SIZE           0x1000ULL
#define PVC02V_IRQ_SD            (87 - 32)
#define PVC02V_LV_W              864
#define PVC02V_LV_H              480

typedef struct PVC02VTimerPulse {
    qemu_irq out;
    QEMUTimer *lower;
} PVC02VTimerPulse;

typedef struct PVC02VState PVC02VState;

typedef struct PVC02VExtIrqCtx {
    PVC02VState *s;
    int bank; /* 0 = 0x7F0DD400, 1 = 0x7F0DE400 */
} PVC02VExtIrqCtx;

typedef struct PVC02VCodecCtx {
    PVC02VState *s;
    int ch; /* 0 = 0x7C060000 (INTID 234), 1 = 0x7C070000 (INTID 240) */
} PVC02VCodecCtx;

typedef struct PVC02VAdcCtx {
    PVC02VState *s;
    int block;
} PVC02VAdcCtx;

/* I2C 控制器上下文（0x7F058000 + index*0x100，GIC INTID 282 + index） */
typedef struct PVC02VI2cCtx {
    PVC02VState *s;
    int index;
    uint32_t regs[5];
    qemu_irq irq;
} PVC02VI2cCtx;

typedef struct PVC02VNvram {
    uint32_t magic;
    uint32_t version;
    int32_t mode_dial;
    int32_t exp_dial;
    int32_t focus_mode;
    uint32_t pmic_438;
    int64_t rtc_offset_sec;
} PVC02VNvram;

#define PVC02V_NVRAM_MAGIC 0x39584750u /* "PGX9" */

/* AE mode selection: host-side APEX vs firmware native 1728-zone closed-loop */
enum {
    PVC02V_AE_APEX   = 0,
    PVC02V_AE_NATIVE = 1,
};

typedef struct PVC02VState {
    MachineState parent_obj;
    ARMCPU *cpus[PVC02V_MAX_CPUS];
    MemoryRegion ram;
    MemoryRegion low_alias;
    /* alias076 已改「复制」模型（无 MR 字段） */
    MemoryRegion alias1;        /* 0x10000000-0x1FFFFFFF → DDR 0x0-0x0FFFFFFF
                                 * （真机 0x1 别名窗口：pb1 代码物理落 0x17DF0000，
                                 * 链接 VA 0x07E67C4C 经此命中，P5 方案 D） */
    MemoryRegion alias9;        /* 0x90000000-0x9FFFFFFF → DDR 0x0-0x0FFFFFFF
                                 * （真机 0x9 非缓存高别名窗口：核3 Linux zboot/dtb/zimage/slram0..1
                                 *   与 ICC2 共享内存环全部位于 0x90120000..0x93DFFFFF） */
    MemoryRegion alias4;        /* 0x40000000-0x5FFFFFFF → DDR 0x0-0x1FFFFFFF
                                 * （真机非缓存别名窗口：L1 0x441 段 0x2002） */
    MemoryRegion aliasC;        /* 0xC0000000-0xDFFFFFFF → DDR 0x0-0x1FFFFFFF
                                 * （第四镜像窗口低段；0xE0000000 段由 aliasE_bank5/6 切换） */
    MemoryRegion aliasE_bank5;  /* 0xE0000000-0xEFFFFFFF -> DDR 0x20000000 (bank 5, default) */
    MemoryRegion aliasE_bank6;  /* 0xE0000000-0xEFFFFFFF -> dedicated bank6_ram (CODEC1 0x60xxxxxx) */
    MemoryRegion bank6_ram;     /* Dedicated 256 MiB RAM for high-DDR Bank 6 (0x60xxxxxx), isolated from 0xB0xxxxxx */
    uint8_t *bank6_ptr;
    MemoryRegion bankwin_mr;    /* 0x7C1502B0..0x7C1502B7 high-DDR bank switch (0x041D86EC) */
    uint32_t bankwin_regs[2];
    bool aliasE_is_bank6;
    MemoryRegion sram;
    MemoryRegion sram_window;   /* boot window: 0x0 -> SRAM, enabled after DDR init */
    MemoryRegion ddr_window;    /* boot window: 0x0 -> DDR (loader3 stage) */
    MemoryRegion sysctl;
    MemoryRegion irqctrl;
    MemoryRegion bootwin;       /* 4-byte trigger register inside sysctl */
    MemoryRegion dbgwatch;      /* 调试写监视 MR（PVC02V_DBGWATCH=1） */
    QEMUTimer *dbgdetect_timer; /* 调试 RAM 变化探测（PVC02V_DBGDETECT=1） */
    uint8_t fix4172_save[0x40]; /* 0x4172B60 预载原始代码副本 */
    QEMUTimer *fix4172_timer;   /* 覆盖检测恢复（PVC02V_FIX4172=1） */
    bool fix4172_done;
    QEMUTimer *pb1map2_timer;   /* pb1 第二映射（PVC02V_PB1MAP2=1） */
    bool pb1map2_done;
    int pb1map2_ticks;
    MemoryRegion ro4172, ro4172_hi, ro4172_a1; /* 0x4172B60 写保护 MR（低/高/alias1 窗口） */
    MemoryRegion trap580[3];  /* 0x0621A580 写陷阱（低/RAM高/aliasC 三窗口） */
    MemoryRegion modeptr_mr;  /* 0x061F7ACC 模式结构指针写陷阱（PVC02V_WATCHMODE=1） */
    MemoryRegion ev8_mr;      /* 0x062132EC 事件组 8 对象写陷阱（PVC02V_WATCHEV8=1） */
    MemoryRegion ptr_mr;      /* 0x07F9418C 请重启文本读陷阱（PVC02V_PTRAP=1） */
    QEMUTimer *fakeev8_timer; /* 事件组 8 set 验证（PVC02V_FAKEEV8=1） */
    QEMUTimer *q9watch_timer; /* 队列 9 消息监视（PVC02V_Q9WATCH=1） */    MemoryRegion alias076_log; /* alias076 写日志 MR（PVC02V_ALIAS076_LOG=1） */
    uint32_t bootwin_val;
    DeviceState *gic;
    DeviceState *sp804[PVC02V_SP804_CHANNELS];
    MemoryRegion sp804_win[PVC02V_SP804_CHANNELS];
    PVC02VTimerPulse sp804_pulse[PVC02V_SP804_CHANNELS];
    DeviceState *core3_sp804;
    MemoryRegion core3_sp804_win;
    MemoryRegion ddr_phy;
    uint32_t ddr_phy_regs[PVC02V_DDR_PHY_SIZE / 4];
    MemoryRegion flash;         /* NAND controller at 0x60001000 */
    uint8_t *flash_img;
    uint64_t flash_len;
    uint32_t flash_pages;
    uint8_t nand_regs[0x1000];
    uint16_t nand_id;           /* READ ID (0x8006) latches this at +0x08 */
    uint32_t nand_addr;         /* page row written to +0x14/+0x15/+0x16 */
    uint32_t nand_page;         /* page of the last 0x78e-class trigger */
    uint32_t nand_block;        /* quarter index 0..3 within the page */
    uint32_t nand_fifo[64];     /* queued quarter offsets (command order) */
    uint32_t nand_fifo_head;
    uint32_t nand_fifo_tail;
    uint32_t nand_fifo_count;
    uint32_t nand_blk_off;
    uint32_t nand_blk_pos;
    bool nand_blk_active;
    bool nand_meta_active;
    uint32_t nand_meta_pos;
    MemoryRegion handshake;
    uint32_t hs_val;
    uint32_t hs_cf4;            /* 0x60009cf4: loader2 'loader3 already loaded?' flag */
    bool in_loader3;            /* true after 0xC00 remap (loader3 via DDR window) */
    MemoryRegion uartwin;
    uint32_t uart_toggle;      /* 8 CPU UART windows at 0x7f040000 */
    MemoryRegion spi2;          /* 0x7F042000 SPI2 (PMIC/retention regs 0x424..0x42A) */
    uint16_t spi2_ctrl;
    uint8_t spi2_tx[8];
    uint8_t spi2_rx[8];
    int spi2_tx_pos;
    int spi2_rx_pos;
    int spi2_rx_len;
    uint8_t pmic_regs[0x1000];  /* cold-boot 0x00; firmware updates 0x424..0x42A */
    bool rtc_sync;              /* PVC02V_RTC_SYNC (default true: sync PMIC RTC to host time) */
    int64_t rtc_offset_sec;     /* offset from host time(NULL) (0 = host local time) */
    time_t rtc_last_sync_sec;   /* cached last synced epoch second */
    char nvram_path[256];       /* PVC02V_NVRAM (default /tmp/gx9_nvram.bin) */
    bool nvram_last_valid;
    PVC02VNvram nvram_last;
    MemoryRegion modctl;
    MemoryRegion hdmitx;        /* 0x7F009000 HDMI TX status/control (overlays modctl) */
    uint8_t hdmitx_regs[0x100];
    MemoryRegion hightcm;
    MemoryRegion clk;           /* PLL/clock lock block at 0x7c03c800 */
    MemoryRegion sensor_spi;    /* Sensor serial master at 0x7c03ca00 */
    uint16_t sensor_spi_regs[0x80];
    MemoryRegion ddrstat;
    MemoryRegion flashwin;
    MemoryRegion sram2;         /* 0x60100000 第二 SRAM bank */
    MemoryRegion venus;         /* 0xF0000000 Venus YC 缓冲窗口（128MiB RAM） */
    MemoryRegion modstat;       /* 0x7C160000 模块状态簇（RTOS 域初始化轮询） */
    uint8_t modstat_regs[0x100];
    MemoryRegion i2c_mr[5];     /* 0x7F058000 I2C 控制器（镜头 IF 等，移植自 S5） */
    PVC02VI2cCtx i2c_ctx[5];
    MemoryRegion modready;      /* 0x7C1C0000 模块就绪（任务命令/应答握手） */
    uint32_t modready_val;
    uint32_t modready_hs_ptr;
    MemoryRegion dmp_gpu;       /* 0x7C168000 DMP SMAPH-H GPU（UI 渲染引擎） */
    uint32_t dmp_regs[0x3000 / 4];
    uint32_t dmp_c1_regs[0x100];    /* cmd1 路径/几何寄存器 */
    uint32_t dmp_c2_regs[0x200];    /* cmd2 表面/paint 寄存器 */
    uint32_t dmp_grad_lut[256];
    uint32_t dmp_grad_idx;
    uint32_t dmp_fb_pa;         /* 运行时从 cmd2[0x01A4] 发现的 framebuffer PA */
    uint32_t dmp_last_fb_pa;    /* last rendered DMP fb PA */
    uint32_t osd_front_pa;      /* last scanned-out front-buffer PA */
    uint32_t osd_plane_a_hash;  /* last scanned-out 8-bit CLUT Plane A signature */
    uint32_t nova_hud_last_seq; /* last scanned-out NOVA closed-menu HUD sequence */
    uint32_t dmp_fb_w;
    uint32_t dmp_fb_h;
    bool dmp_fb_active;
    bool dmp_surface_resized;
    uint32_t dmp_pending;       /* bit0=渲染 bit1=BLT bit2=surf 待完成 */
    uint32_t dmp_job_count;
    QEMUTimer *dmp_timer;
    qemu_irq dmp_irq_render;
    qemu_irq dmp_irq_surf;
    qemu_irq dmp_irq_blt;
    bool dmp_trace;
    uint8_t *ram_ptr;           /* DDR 直指针（GPU 填充/光栅化用） */
    QemuConsole *osd_con;       /* OSD scanout 图形控制台 */
    bool osd_dirty;             /* true when DMP GPU updated framebuffer */
    bool osd_placeholder_drawn; /* true once dark boot placeholder was drawn */
    bool dial_enabled;          /* cached PVC02V_DIAL != 0 */
    bool isp_ready_enabled;     /* cached PVC02V_ISP_READY != 0 */
    bool spi2_trace;            /* cached PVC02V_SPI2_TRACE */
    bool nand_trace;            /* cached PVC02V_NAND_TRACE */
    bool vd_trace;              /* cached PVC02V_VD_TRACE */
    bool dmp_access_trace;      /* cached PVC02V_DMP_ACCESS_TRACE */
    bool dmp_pc_trace;          /* cached PVC02V_DMP_PC_TRACE */
    bool i2c_trace;             /* cached PVC02V_I2C_TRACE */
    bool i2c_no_error;          /* cached PVC02V_I2C_NO_ERROR */
    QEMUTimer *vd_irq_timer;    /* AVIO VD 脉冲（16ms 半帧） */
    QEMUTimer *vd_irq_lower_timer;
    qemu_irq sensor_vd0_irq;
    qemu_irq sensor_vd1_irq;
    qemu_irq vd_start_irq;
    qemu_irq vd_irq_0;
    uint32_t vd_phase;
    uint32_t hud_ready_ticks;
    MemoryRegion adc_mr[3];     /* 0x7F030000/1000/2000 ADC 块（按键/拨盘/电池） */
    PVC02VAdcCtx adc_ctx[3];
    MemoryRegion gpio84;        /* 0x7F084000 GPIO keys (KEY_DELETE / SHUTTER_HALF) */
    uint32_t key_state;         /* GX9 effective key bitmask (phys | latched) */
    uint32_t key_phys_state;    /* physical host keys currently down */
    uint32_t key_latched_state; /* keys held until firmware finishes scanning */
    int64_t key_release_ns[32]; /* QEMU_CLOCK_VIRTUAL deadline per bit */
    int64_t key_last_scan_ns[32]; /* last firmware scan timestamp per bit */
    uint8_t key_scan_cnt[32];   /* distinct firmware scan reads seen per bit */
    QEMUTimer *key_hold_timer;  /* releases latched keys after debounce scans */
    int mode_dial;              /* 0..9 = iA,P,A,S,M,CC,SCN,Pano,C,Movie; -1 = invalid */
    int exp_dial;               /* 0..18 = -3..+3 EV (9 = 0 EV / 0x0B); -1 = invalid */
    int focus_mode;             /* 0..2 = Focus Mode lever (default 1 -> 0x3FF) */
    bool key_trace;             /* PVC02V_KEY_TRACE=1 */
    bool lcd_crop;              /* PVC02V_LCD_CROP (default true: 864x480 viewport) */
    QemuInputHandlerState *kbd_state;
    MemoryRegion pvcpf;         /* 0x7F050000..0x7F057FFF PL011 UART bank (ch0..ch7, incl. PVCPF at 0x7F052000) */
    uint8_t pvcpf_regs[0x8000];
    /* Panasonic TMIO-SD + Internal DMAC (0x7C300000, INTID 87) */
    MemoryRegion sd_mr;
    SDBus sdbus;
    qemu_irq sd_irq;
    bool sd_present;
    bool sd_trace;
    uint32_t sd_cmd;
    uint32_t sd_arg;
    uint32_t sd_stop;
    uint32_t sd_seccnt;
    uint32_t sd_rsp[8];         /* +0x30..+0x68 (stride 8) */
    uint32_t sd_info1;
    uint32_t sd_info2;
    uint32_t sd_info1_mask;
    uint32_t sd_info2_mask;
    uint32_t sd_clk_ctrl;
    uint32_t sd_size;
    uint32_t sd_option;
    uint32_t sd_dma_ext_mode;
    uint32_t sd_soft_rst;
    uint32_t sd_ext_acc;
    uint16_t sd_rca;
    uint8_t sd_last_cmd;
    uint32_t sd_data_rem;       /* remaining bytes in current data phase */
    bool sd_data_read;          /* true = card -> host, false = host -> card */
    bool sd_data_multi;
    bool sd_auto_cmd12;
    uint32_t sd_dm_rst;
    uint32_t sd_dm_ctrl;
    uint32_t sd_dm_mode;
    uint32_t sd_dm_rst30;
    uint32_t sd_dm_info1;
    uint32_t sd_dm_info1_mask;
    uint32_t sd_dm_info2;
    uint32_t sd_dm_info2_mask;
    uint32_t sd_dm_addr;
    bool sd_dm_armed;
    bool sd_acmd22_active;
    uint8_t sd_acmd22_buf[4];
    uint8_t sd_acmd22_pos;
    bool sec_released;          /* 副核 CPU1/2 已释放进 program */
    bool cpu3_boot_pending;     /* 核3 Linux 自旋表唤醒进行中 */
    uint32_t cpu3_boot_cnt;     /* 核3 Linux 累计启动次数 */
    char core3_uart_line[256];
    uint32_t core3_uart_pos;
    QEMUTimer *smp_timer;
    QEMUTimer *sched_timer;     /* SGI14 tick 代发（驱动调度器，仿 S5） */
    QEMUTimer *res_timer;       /* 资源服务 shim（FTL map0 + EEPROM bit6） */
    bool res_shim_done;
    QEMUTimer *pc_timer;

    /* --- NAND write/erase & mmap persistence (pvc02v_nand_persist.inc) --- */
    bool flash_ro;
    bool flash_is_mmap;
    bool soft_poweroff_done;
    bool soft_poweroff_pmic_424_seen;
    bool soft_poweroff_scheduled;
    uint32_t soft_poweroff_41c_ticks;
    int64_t last_nand_prog_ns;
    int64_t soft_poweroff_deadline_ns;
    QEMUTimer *soft_poweroff_timer;
    uint8_t nand_wr_buf[2112];
    uint32_t nand_wr_len;
    uint8_t nand_stream_buf[2112];
    uint32_t nand_stream_pos;
    bool nand_stream_active;
    Notifier flash_exit_notifier;
    Notifier powerdown_notifier;

    /* --- Virtual Live View plane (pvc02v_liveview.inc) --- */
    bool lv_enabled;
    bool lv_anim;
    int lv_applied_exp;
    uint32_t lv_anim_phase;
    QEMUTimer *lv_anim_timer;
    uint32_t *lv_base_fb;
    uint32_t *lv_fb;

    /* --- Virtual CMOS RAW Sensor & Virtual ISP (pvc02v_raw_isp.inc) --- */
    bool raw_loaded;
    int raw_w;                  /* binned linear sensor width (e.g. 1296) */
    int raw_h;                  /* binned linear sensor height (e.g. 972) */
    float *raw_lin_rgb;         /* raw_w * raw_h * 3 linear camera RGB [0..1] */
    float raw_wb_shot[3];       /* as-shot WB multipliers (G=1.0) */
    float raw_wb_presets[7][3]; /* calibrated WB presets from RW2 (G=1.0) */
    float raw_scene_ev100;      /* calibrated scene Ev100 (e.g. 13.64 for P1021104.RW2) */
    float raw_base_scale;       /* linear scale factor so 0 EV matches camera JPEG */
    int lut3d_size;             /* 3D .cube LUT grid size (e.g. 33), 0 = disabled */
    float *lut3d_data;          /* lut3d_size^3 * 3 RGB floats (R fastest, then G, B) */
    float lut3d_dmin[3];        /* DOMAIN_MIN (default 0,0,0) */
    float lut3d_dmax[3];        /* DOMAIN_MAX (default 1,1,1) */
    int lv_active_x0;           /* active non-pillarbox rect inside 864x480 lv_fb */
    int lv_active_w;
    uint32_t isp_last_sig;      /* hash of last applied ISP params */
    uint32_t isp_tick_div;
    uint32_t raw_zebra_mode;    /* 0=off, 1=zebra, 2=blink (from 0x05EC419C) */
    uint32_t raw_zebra_thresh;  /* studio luma 3..251 (from 0x05EC41A4) */
    uint32_t raw_zebra_phase;
    int16_t ae_last_av_q8;
    int16_t ae_last_tv_q8;
    int16_t ae_last_evd;
    uint32_t ae_last_iso;
    uint8_t ae_last_warn;
    bool ae_seeded;
    uint16_t raw_hw_hist[128];
    bool raw_hw_hist_valid;
    int ae_mode;                /* PVC02V_AE_APEX (0) or PVC02V_AE_NATIVE (1) */
    float *raw_grid48_rgb;      /* precomputed 48 * 36 * 3 linear camera RGB */
    float ae_native_applied_ev; /* last exposure EV applied to virtual CMOS */
    float ae_native_visual_ev;  /* exposure offset for rendering lv_fb & stills */
    uint32_t ae_native_last_cnt;
    bool ae_native_calibrated;
    bool ae_dma_valid;
    int32_t ae_dma_gain_q16;
    uint16_t ae_dma_ob[4];
    uint8_t ae_dma_cache[36u * 640u];
    bool nd_scene_motion;       /* flowing waterfall + high-ISO shadow test scene (PVC02V_ND_SCENE=1 or key W) */
    bool nd_fixed_phase;        /* deterministic phase=0 per shot for A/B ND comparison (PVC02V_ND_FIXED_PHASE=1) */
    uint32_t nd_shot_seq;       /* increments once per shutter release (shared by 20MP JPEG + 1440x1080 ScreenNail) */
    float *nd_stack_lin;        /* cached raw_w * raw_h * 3 linear RGB after N-frame uint16_t 12-bit RAW stacking */
    uint64_t nd_stack_key;
    bool nd_stack_valid;

    /* --- EXTIRQ0/1, Front/Rear Command Dials & Capacitive Touch (pvc02v_input_ext.inc) --- */
    MemoryRegion extirq_mr[2];
    PVC02VExtIrqCtx extirq_ctx[2];
    uint32_t extirq_cfg[2][4];
    uint32_t extirq_en[2];
    uint32_t extirq_raw[2];
    qemu_irq extirq0_irq0;
    qemu_irq extirq1_irq0;
    qemu_irq extirq1_irq3;
    qemu_irq extirq1_irq5;
    int32_t front_dial_queue;
    int32_t rear_dial_queue;
    QEMUTimer *dial_step_timer;
    QemuInputHandlerState *mouse_state;
    int32_t mouse_abs_x;
    int32_t mouse_abs_y;
    bool mouse_pos_valid;
    bool mouse_left_down;
    bool mouse_btn_changed;
    bool mouse_pos_changed;
    bool mouse_pressed_in_batch;
    int64_t tp_last_irq_ns;
    bool tp_pending_event;
    QEMUTimer *tp_coalesce_timer;
    uint16_t tp_raw_x;
    uint16_t tp_raw_y;
    bool tp_pressed;
    bool tp_active;
    bool tp_rx_mode;
    bool tp_rx_addr_done;
    uint8_t tp_rx_pos;
    uint8_t tp_buf[13];
    bool touch_trace;
#define PVC02V_TP_QSIZE 16
    struct {
        uint16_t raw_x;
        uint16_t raw_y;
        bool pressed;
        bool is_edge;
    } tp_q[PVC02V_TP_QSIZE];
    uint8_t tp_q_head;
    uint8_t tp_q_tail;
    uint8_t tp_q_count;
    bool tp_inflight;
    int64_t tp_active_since_ns;
    int64_t tp_irq_since_ns;

    /* --- Virtual M43 Lens Interface (0x7C080A00, pvc02v_lens.inc) --- */
    MemoryRegion lens_mr;
    bool lens_enabled;
    bool lens_trace;
    qemu_irq lens_irq_rx0;
    qemu_irq lens_irq_rx1;
    qemu_irq lens_irq_tx;
    qemu_irq lens_irq_done;
    QEMUTimer *lens_irq_timer;
    QEMUTimer *lens_irq_lower_timer;
    uint32_t lens_irq_pending;
    uint32_t lens_irq_raised;
    uint16_t lens_regs[0x100];
    uint8_t lens_bank0[64];
    uint8_t lens_bank1[64];
    uint16_t lens_cmd;
    uint16_t lens_param;
    uint16_t lens_mode;
    uint8_t lens_hdr[4];
    uint32_t lens_hdr_len;
    uint8_t lens_rx_buf[512];
    uint32_t lens_rx_total;
    uint32_t lens_rx_pos;
    bool lens_phase0_sent;
    bool lens_no_rx;
    uint16_t lens_iris_pos;
    uint16_t lens_focus_pos;
    int lens_b0f2_retries;
    bool lens_a0b0_active;

    /* --- Still Capture & Hardware JPEG CODEC (pvc02v_capture.inc) --- */
    MemoryRegion codec_mr[2];
    MemoryRegion bufpool_mr;
    PVC02VCodecCtx codec_ctx[2];
    qemu_irq codec_irq[2];
    qemu_irq codec_dma_irq[2];
    QEMUTimer *codec_timer[2];
    QEMUTimer *codec_irq_lower_timer[2];
    uint16_t codec_top[2][0x100];
    uint16_t codec_stream[2][0x400];
    uint16_t codec_jpeg[2][0x400];
    bool codec_busy[2];
    bool codec_trace;
    uint32_t codec_enc_count;
    int64_t lv_shutter_blink_until_ns;
    int64_t codec_last_done_ns;
    uint8_t shutter_stage;
    bool shutter_spc_down;
    QEMUTimer *shutter_stage_timer;

    /* --- Venus Hardware JPEG Decoder & Playback plane (pvc02v_playback.inc) --- */
    MemoryRegion jdec_mr;
    uint8_t jdec_regs[0x2000];
    bool jdec_triggered;
    bool jdec_trace;
    QEMUTimer *jdec_timer;
    QEMUTimer *jdec_irq_lower_timer;
    qemu_irq jdec_irq_145;
    qemu_irq jdec_irq_148;
    qemu_irq jdec_irq_150;
    uint32_t *pb_fb;
    uint32_t *pb_pipe_fb;
    bool pb_decoded_valid;
#define PVC02V_PB_SLOTS 8
    uint32_t *pb_slot_fb[PVC02V_PB_SLOTS];
    uint32_t pb_slot_y_addr[PVC02V_PB_SLOTS];
    uint32_t pb_slot_seq[PVC02V_PB_SLOTS];
    bool pb_slot_valid[PVC02V_PB_SLOTS];
    uint32_t pb_slot_seq_next;
    int pb_pending_slot[2];
    uint32_t pb_active_y_addr;
    uint8_t pb_active_mute;
    MemoryRegion imgproc_mr;
    uint8_t imgproc_regs[0x1000];
    qemu_irq imgproc_irq[2];
    QEMUTimer *imgproc_timer[2];
    QEMUTimer *imgproc_lower_timer[2];
} PVC02VState;

#define TYPE_PVC02V_MACHINE "pvc02v-machine"
OBJECT_DECLARE_SIMPLE_TYPE(PVC02VState, PVC02V_MACHINE)

static PVC02VState *g_pvc02v_kbd_state;
static bool pvc02v_tp_i2c_write(PVC02VI2cCtx *bus, hwaddr offset, uint64_t value);
static void pvc02v_dial_enqueue(PVC02VState *s, int front_delta, int rear_delta);
static void pvc02v_trigger_soft_poweroff(PVC02VState *s);
static void pvc02v_capture_tick_acks(PVC02VState *s);
static void pvc02v_raw_isp_vd_tick(PVC02VState *s);

static void pvc02v_pc_dump(void *opaque);
static void pvc02v_smp_tick(void *opaque);
static void pvc02v_sched_tickle(void *opaque);
static void pvc02v_res_shim(void *opaque);

/* ---- boot window trigger ------------------------------------------------ */
static uint64_t pvc02v_bootwin_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    return s->bootwin_val;
}

static void pvc02v_bootwin_write(void *opaque, hwaddr offset, uint64_t value,
                                 unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t mode = (uint32_t)(value & 0xF00u);
    s->bootwin_val = value;
    if (mode == 0xC00u && s->in_loader3) {
        /* RTOS periodically writes 0x100c30 to this register; DDR window is
         * already active, so skip redundant memory-region transactions/logs. */
        return;
    }
    {
        CPUState *cs = current_cpu;
        uint32_t pc = cs ? ARM_CPU(cs)->env.regs[15] : 0;
        fprintf(stderr, "BOOTWIN write pc=%x v=%x\n", pc, (unsigned)value);
    }
    if (mode == 0xA00u) {
        /* loader1 stub: boot from SRAM (loader2) */
        memory_region_set_enabled(&s->sram_window, true);
        memory_region_set_enabled(&s->ddr_window, false);
        s->in_loader3 = false;
    }
    if (mode == 0xC00u) {
        /* loader3 stub: boot from DDR (loader3 at 0x80000000) */
        memory_region_set_enabled(&s->sram_window, false);
        memory_region_set_enabled(&s->ddr_window, true);
        s->in_loader3 = true;
        {
            uint8_t *p = memory_region_get_ram_ptr(&s->ram);
            fprintf(stderr, "DDR[0:0x20]=%02x %02x %02x %02x %02x %02x %02x %02x | %02x %02x %02x %02x %02x %02x %02x %02x\n",
                p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],p[8],p[9],p[10],p[11],p[12],p[13],p[14],p[15]);
        }
    }
}

static const MemoryRegionOps pvc02v_bootwin_ops = {
    .read = pvc02v_bootwin_read,
    .write = pvc02v_bootwin_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static uint64_t pvc02v_bankwin_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    unsigned idx = (offset >> 2) & 1u;
    return s->bankwin_regs[idx];
}

static void pvc02v_bankwin_write(void *opaque, hwaddr offset,
                                 uint64_t value, unsigned size)
{
    PVC02VState *s = opaque;
    unsigned idx = (offset >> 2) & 1u;
    s->bankwin_regs[idx] = (uint32_t)value;
    if (idx == 0) {
        uint32_t nib = ((uint32_t)value >> 24) & 0xFu;
        /* Preserve active bank across the 0xF restore sentinel written before
         * asynchronous SD_DMA WR addr=0xe0000000 transfers. */
        if (nib == 5u || nib == 6u || nib == 10u || nib == 11u) {
            bool use_bank6 = (nib == 6u);
            if (s->codec_trace) {
                fprintf(stderr, "[bankwin] reg0=0x%08x nib=%u use_bank6=%d\n",
                        (uint32_t)value, nib, use_bank6 ? 1 : 0);
            }
            if (use_bank6 != s->aliasE_is_bank6) {
                s->aliasE_is_bank6 = use_bank6;
                memory_region_transaction_begin();
                memory_region_set_enabled(&s->aliasE_bank5, !use_bank6);
                memory_region_set_enabled(&s->aliasE_bank6, use_bank6);
                memory_region_transaction_commit();
            }
        } else if (s->codec_trace) {
            fprintf(stderr, "[bankwin] reg0=0x%08x nib=%u (keep use_bank6=%d)\n",
                    (uint32_t)value, nib, s->aliasE_is_bank6 ? 1 : 0);
        }
    }
}

static const MemoryRegionOps pvc02v_bankwin_ops = {
    .read = pvc02v_bankwin_read,
    .write = pvc02v_bankwin_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

/* ---- 调试用：写监视 MR（PVC02V_DBGWATCH=1 时启用，抓数据覆盖者） ---- */#define DBGWATCH_ADDR 0x4172B60ULL
#define DBGWATCH_SIZE 0x40

static uint64_t pvc02v_dbgwatch_read(void *opaque, hwaddr addr, unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    uint64_t v = 0;
    memcpy(&v, ram + DBGWATCH_ADDR + addr, size);
    return v;
}

static void pvc02v_dbgwatch_write(void *opaque, hwaddr addr, uint64_t value,
                                  unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    hwaddr pa = DBGWATCH_ADDR + addr;
    CPUState *cs = current_cpu;
    uint32_t pc = 0, lr = 0;
    if (cs) {
        CPUARMState *env = cpu_env(cs);
        pc = env->regs[15];
        lr = env->regs[14];
    }
    fprintf(stderr, "DBGWATCH wr PA=0x%lx sz=%u val=0x%lx cpu=%d pc=0x%08x lr=0x%08x\n",
            (unsigned long)pa, size, (unsigned long)value,
            cs ? cs->cpu_index : -1, pc, lr);
    memcpy(ram + pa, &value, size);
}

static const MemoryRegionOps pvc02v_dbgwatch_ops = {
    .read = pvc02v_dbgwatch_read,
    .write = pvc02v_dbgwatch_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- 调试用：0x0621A580（fp[0]+0x34 GUI 帧回调槽）写陷阱。
 * 写入瞬间打印写者 pc/lr（比 DBGDETECT 50ms 轮询精确）。
 * PVC02V_TRAP580=1 时在低/RAM高/aliasC 三窗口挂 MR。 ---- */
static uint64_t pvc02v_trap580_read(void *opaque, hwaddr addr, unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    static int rd_logged;
    if (rd_logged < 30) {
        CPUState *cs = current_cpu;
        uint32_t pc = 0, lr = 0;
        if (cs) {
            CPUARMState *env = cpu_env(cs);
            pc = env->regs[15];
            lr = env->regs[14];
        }
        fprintf(stderr, "TRAP580 rd PA=0x%lx sz=%u cpu=%d pc=0x%08x lr=0x%08x\n",
                (unsigned long)(0x0621A580 + addr), size,
                cs ? cs->cpu_index : -1, pc, lr);
        rd_logged++;
    }
    uint64_t v = 0;
    memcpy(&v, ram + 0x0621A580 + addr, size);
    return v;
}

static void pvc02v_trap580_write(void *opaque, hwaddr addr, uint64_t value,
                                 unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    CPUState *cs = current_cpu;
    uint32_t pc = 0, lr = 0;
    if (cs) {
        CPUARMState *env = cpu_env(cs);
        pc = env->regs[15];
        lr = env->regs[14];
    }
    fprintf(stderr, "TRAP580 wr PA=0x%lx sz=%u val=0x%lx cpu=%d pc=0x%08x lr=0x%08x\n",
            (unsigned long)(0x0621A580 + addr), size, (unsigned long)value,
            cs ? cs->cpu_index : -1, pc, lr);
    memcpy(ram + 0x0621A580 + addr, &value, size);
}

static const MemoryRegionOps pvc02v_trap580_ops = {
    .read = pvc02v_trap580_read,
    .write = pvc02v_trap580_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- 调试用：0x061F7ACC（UI 任务模式结构指针）写陷阱。
 * PVC02V_WATCHMODE=1 时挂 4 字节窗口，写入瞬间打印写者 pc/lr。 ---- */
static uint64_t pvc02v_modeptr_read(void *opaque, hwaddr addr, unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    uint64_t v = 0;
    memcpy(&v, ram + 0x061F7ACC + addr, size);
    return v;
}

static void pvc02v_modeptr_write(void *opaque, hwaddr addr, uint64_t value,
                                 unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    CPUState *cs = current_cpu;
    uint32_t pc = 0, lr = 0;
    if (cs) {
        CPUARMState *env = cpu_env(cs);
        pc = env->regs[15];
        lr = env->regs[14];
    }
    static int logged;
    if (++logged <= 30) {
        fprintf(stderr, "WATCHMODE wr PA=0x%lx sz=%u val=0x%lx cpu=%d pc=0x%08x lr=0x%08x\n",
                (unsigned long)(0x061F7ACC + addr), size, (unsigned long)value,
                cs ? cs->cpu_index : -1, pc, lr);
    }
    memcpy(ram + 0x061F7ACC + addr, &value, size);
}

static const MemoryRegionOps pvc02v_modeptr_ops = {
    .read = pvc02v_modeptr_read,
    .write = pvc02v_modeptr_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- 调试用：0x062132EC（事件组 8 对象头）写陷阱。
 * PVC02V_WATCHEV8=1 时挂 4 字节窗口，写入瞬间打印写者 pc/lr。 ---- */
static uint64_t pvc02v_ev8_read(void *opaque, hwaddr addr, unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    uint64_t v = 0;
    memcpy(&v, ram + 0x062132EC + addr, size);
    return v;
}

static void pvc02v_ev8_write(void *opaque, hwaddr addr, uint64_t value,
                             unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    CPUState *cs = current_cpu;
    uint32_t pc = 0, lr = 0;
    if (cs) {
        CPUARMState *env = cpu_env(cs);
        pc = env->regs[15];
        lr = env->regs[14];
    }
    static int logged;
    if (++logged <= 30) {
        fprintf(stderr, "WATCHEV8 wr PA=0x%lx sz=%u val=0x%lx cpu=%d pc=0x%08x lr=0x%08x\n",
                (unsigned long)(0x062132EC + addr), size, (unsigned long)value,
                cs ? cs->cpu_index : -1, pc, lr);
    }
    memcpy(ram + 0x062132EC + addr, &value, size);
}

static const MemoryRegionOps pvc02v_ev8_ops = {
    .read = pvc02v_ev8_read,
    .write = pvc02v_ev8_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- 调试用：0x07F9418C（"Please turn" 文本）读陷阱。
 * PVC02V_PTRAP=1 时挂 4 字节窗口，读取瞬间打印 pc/lr/r0-r3。 ---- */
static uint64_t pvc02v_ptrap_read(void *opaque, hwaddr addr, unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->ram);
    CPUState *cs = current_cpu;
    uint32_t pc = 0, lr = 0, r0 = 0, r1 = 0, r2 = 0, r3 = 0;
    if (cs) {
        CPUARMState *env = cpu_env(cs);
        pc = env->regs[15]; lr = env->regs[14];
        r0 = env->regs[0]; r1 = env->regs[1];
        r2 = env->regs[2]; r3 = env->regs[3];
    }
    static int logged;
    if (++logged <= 30) {
        fprintf(stderr, "PTRAP rd PA=0x%lx sz=%u cpu=%d pc=0x%08x lr=0x%08x r0=0x%08x r1=0x%08x r2=0x%08x r3=0x%08x\n",
                (unsigned long)(0x07F9418C + addr), size,
                cs ? cs->cpu_index : -1, pc, lr, r0, r1, r2, r3);
    }
    uint64_t v = 0;
    memcpy(&v, ram + 0x07F9418C + addr, size);
    return v;
}

static const MemoryRegionOps pvc02v_ptrap_ops = {
    .read = pvc02v_ptrap_read,
    .write = pvc02v_ev8_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- 验证用：PVC02V_FAKEEV8=1 时周期性 set 事件组 8 标志，
 * 看 uiTSK015 是否能被唤醒（验证「只差事件」假设）。 ---- */
static void pvc02v_fakeev8_tick(void *opaque)
{
    PVC02VState *s = opaque;
    uint8_t *rp = memory_region_get_ram_ptr(&s->ram);
    static const uint32_t flag = 1;
    memcpy(rp + 0x062132EC, &flag, 4);   /* 事件标志 = 1（模拟 set） */
    timer_mod_ns(s->fakeev8_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 200 * SCALE_MS);
}

/* ---- 调试用：队列 9 消息监视（PVC02V_Q9WATCH=1）。
 * 队列表 0x06214F54（rcv）/0x0621250C（snd），队列 9 结构 = 表[8]。
 * 每 1ms 查队列结构计数/链表头，变化即打印 4 核 pc/lr（抓 snd_mbf(9) 上游）。 ---- */
static void pvc02v_q9watch_tick(void *opaque)
{
    PVC02VState *s = opaque;
    uint8_t *rp = memory_region_get_ram_ptr(&s->ram);
    static uint32_t last_cnt = 0xDEADBEEF, last_head = 0, last_q = 0;
    static uint32_t last_cnt2 = 0xDEADBEEF, last_head2 = 0, last_q2 = 0;
    static int logged;
    uint32_t qptr = 0, cnt = 0, head = 0;
    uint32_t q2 = 0, cnt2 = 0, head2 = 0;
    memcpy(&qptr, rp + 0x06214F74, 4);
    if (qptr && qptr < PVC02V_RAM_SIZE) {
        memcpy(&cnt, rp + qptr + 0xC, 4);
        memcpy(&head, rp + qptr + 0x118, 4);
    }
    memcpy(&q2, rp + 0x0621252C, 4);
    if (q2 && q2 < PVC02V_RAM_SIZE) {
        memcpy(&cnt2, rp + q2 + 0xC, 4);
        memcpy(&head2, rp + q2 + 0x118, 4);
    }
    if (last_cnt == 0xDEADBEEF) {
        last_cnt = cnt; last_head = head; last_q = qptr;
        last_cnt2 = cnt2; last_head2 = head2; last_q2 = q2;
    } else if (cnt != last_cnt || head != last_head || qptr != last_q ||
               cnt2 != last_cnt2 || head2 != last_head2 || q2 != last_q2) {
        if (logged++ < 30) {
            fprintf(stderr, "Q9WATCH: rcv(q=0x%x cnt 0x%x->0x%x head 0x%x->0x%x) snd(q=0x%x cnt 0x%x->0x%x head 0x%x->0x%x)\n",
                    qptr, last_cnt, cnt, last_head, head,
                    q2, last_cnt2, cnt2, last_head2, head2);
            for (int i = 0; i < 4; i++) {
                CPUState *cs = CPU(s->cpus[i]);
                if (!cs) continue;
                CPUARMState *env = cpu_env(cs);
                fprintf(stderr, "  cpu%d pc=0x%08x lr=0x%08x sp=0x%08x\n",
                        i, (unsigned)env->regs[15], (unsigned)env->regs[14],
                        (unsigned)env->regs[13]);
            }
        }
        last_cnt = cnt; last_head = head; last_q = qptr;
        last_cnt2 = cnt2; last_head2 = head2; last_q2 = q2;
    }
    timer_mod_ns(s->q9watch_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1 * SCALE_MS);
}

/* ---- pb1 代码第二映射：0x07F00000 段 = staging（文件 0x0 起）的拷贝。
 * 0x7F5198A ↔ 文件偏移 0x5198A（bl 0x7F5198A = GPU 驱动初始化目标）。
 * 真机该段在 BSS 区间内由装载链填充；我们缺这段 → bl 跳空。 ---- */
static void pvc02v_pb1map2_tick(void *opaque)
{
    PVC02VState *s = opaque;
    if (s->pb1map2_done) {
        return;
    }
    /* 无条件延迟拷贝：staging 0x047F0000 在装载链早期就绪，
     * 3 秒后拷贝到 0x07F00000（pb1 代码第二映射）。 */
    s->pb1map2_ticks++;
    if (s->pb1map2_ticks >= 300) {   /* 10ms * 300 = 3s */
        uint8_t *rp = memory_region_get_ram_ptr(&s->ram);
        memcpy(rp + 0x07F00000, rp + 0x047F0000, 0x440000);
        s->pb1map2_done = true;
        fprintf(stderr, "PB1MAP2: staging -> 0x07F00000 拷贝完成（无条件）\n");
        return;
    }
    timer_mod_ns(s->pb1map2_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 10 * SCALE_MS);
}

/* ---- 探路 shim：0x4172B60 设备表覆盖修复（PVC02V_FIX4172=1）。
 * 真机该区是 postboot2 按需装载区；我们 flash 布局错误导致「设备表」被
 * 装到代码区，bl 0x4172B6E 跳数据崩。此 shim 检测覆盖特征（首字==1 且
 * 第二字==0x7C050EF0）时恢复预载的原始函数代码，探路看后续卡点。 ---- */
static void pvc02v_fix4172_tick(void *opaque)
{
    PVC02VState *s = opaque;
    uint32_t w0;
    memcpy(&w0, s->ram_ptr + 0x4172B60, 4);
    /* 无条件持续恢复：任何偏离预载原始内容都恢复（探路用）。
     * 真机该区是 postboot2 按需装载区；我们 flash 布局错误致覆盖。
     * gdb fix 实验已证明：恢复文件内容后链稳定运行（UNDEF=0）。 */
    if (w0 != 0x68201e73 && !s->fix4172_done) {
        fprintf(stderr, "FIX4172: 0x4172B60=0x%08x 偏离，恢复原始代码\n", w0);
        memcpy(s->ram_ptr + 0x4172B60, s->fix4172_save, 0x40);
        s->fix4172_done = true;
    }
    timer_mod_ns(s->fix4172_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1 * SCALE_MS);
}

/* ---- 探路 shim 2：0x4172B60 区写保护（PVC02V_RO4172=1）。
 * 只读 MR 叠在 RAM 上：写被吞（打印日志），读转发 RAM。
 * bl 0x4172B6E 永远执行文件原始代码（真机桩），看链能否推进。 ---- */
static uint64_t pvc02v_ro4172_read(void *opaque, hwaddr addr, unsigned size)
{
    PVC02VState *s = opaque;
    uint64_t v = 0;
    memcpy(&v, s->ram_ptr + 0x4172B60 + addr, size);
    return v;
}

static void pvc02v_ro4172_write(void *opaque, hwaddr addr, uint64_t value,
                                unsigned size)
{
    PVC02VState *s = opaque;
    CPUState *cs = current_cpu;
    uint32_t pc = cs ? (uint32_t)cpu_env(cs)->regs[15] : 0;
    static int logged;
    if (++logged <= 8) {
        fprintf(stderr, "RO4172: 写被吞 PA=0x%lx sz=%u val=0x%lx pc=0x%08x\n",
                (unsigned long)(0x4172B60 + addr), size,
                (unsigned long)value, pc);
    }
}

static const MemoryRegionOps pvc02v_ro4172_ops = {
    .read = pvc02v_ro4172_read,
    .write = pvc02v_ro4172_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* 高窗口版：写回调打印时标明高窗口 */
static void pvc02v_ro4172_hi_write(void *opaque, hwaddr addr, uint64_t value,
                                   unsigned size)
{
    PVC02VState *s = opaque;
    CPUState *cs = current_cpu;
    uint32_t pc = cs ? (uint32_t)cpu_env(cs)->regs[15] : 0;
    static int logged;
    if (++logged <= 8) {
        fprintf(stderr, "RO4172HI: 写被吞 PA=0x%lx sz=%u val=0x%lx pc=0x%08x\n",
                (unsigned long)(0x84172B60 + addr), size,
                (unsigned long)value, pc);
    }
}

static const MemoryRegionOps pvc02v_ro4172_ops_hi = {
    .read = pvc02v_ro4172_read,
    .write = pvc02v_ro4172_hi_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- 探路：alias076 写日志（PVC02V_ALIAS076_LOG=1）。
 * 验证假设：guest 写 0x07772B60（alias076 镜像）→ 穿透底层 RAM 覆盖
 * 0x04172B60 代码区（用户洞察：0x07772B60 = 0x07600000+0x172B60，
 * alias076 映射到 RAM 0x04000000+0x172B60 = 0x04172B60）。 ---- */
static uint64_t pvc02v_alias076_log_read(void *opaque, hwaddr addr,
                                          unsigned size)
{
    PVC02VState *s = opaque;
    uint64_t v = 0;
    memcpy(&v, s->ram_ptr + 0x04172B60 + addr, size);
    return v;
}

static void pvc02v_alias076_log_write(void *opaque, hwaddr addr,
                                      uint64_t value, unsigned size)
{
    PVC02VState *s = opaque;
    CPUState *cs = current_cpu;
    uint32_t pc = cs ? (uint32_t)cpu_env(cs)->regs[15] : 0;
    uint32_t lr = cs ? (uint32_t)cpu_env(cs)->regs[14] : 0;
    static int logged;
    if (++logged <= 10) {
        fprintf(stderr, "[ALIAS076LOG] wr VA=0x%lx sz=%u val=0x%lx pc=0x%08x lr=0x%08x\n",
                (unsigned long)(0x07772B60 + addr), size,
                (unsigned long)value, pc, lr);
    }
    memcpy(s->ram_ptr + 0x04172B60 + addr, &value, size);
}

static const MemoryRegionOps pvc02v_alias076_log_ops = {
    .read = pvc02v_alias076_log_read,
    .write = pvc02v_alias076_log_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- 调试用：RAM 变化探测（PVC02V_DBGDETECT=1 时每 50ms 查 0x4172B60） ---- */static void pvc02v_dbgdetect(void *opaque)
{
    PVC02VState *s = opaque;
    static uint32_t last = 0, last2 = 0;
    static int first = 1;
    uint32_t cur, cur2;
    memcpy(&cur, s->ram_ptr + 0x4172B60, 4);
    memcpy(&cur2, s->ram_ptr + 0x0621A580, 4);
    if (first) {
        last = cur;
        last2 = cur2;
        first = 0;
    } else if (cur != last || cur2 != last2) {
        if (cur2 != last2) {
            fprintf(stderr, "DBGDETECT: fp[0]+0x34(0x0621A580) 0x%08x -> 0x%08x\n",
                    last2, cur2);
            for (int i = 0; i < 4; i++) {
                CPUState *cs = CPU(s->cpus[i]);
                if (!cs) continue;
                CPUARMState *env = cpu_env(cs);
                fprintf(stderr, "  cpu%d pc=0x%08x lr=0x%08x sp=0x%08x\n",
                        i, (unsigned)env->regs[15], (unsigned)env->regs[14],
                        (unsigned)env->regs[13]);
            }
            last2 = cur2;
        }
        if (cur == last) {
            timer_mod_ns(s->dbgdetect_timer,
                         qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 10 * SCALE_MS);
            return;
        }
        fprintf(stderr, "DBGDETECT: RAM[0x4172B60] 0x%08x -> 0x%08x\n", last, cur);
        for (int i = 0; i < 4; i++) {
            CPUState *cs = CPU(s->cpus[i]);
            if (!cs) continue;
            CPUARMState *env = cpu_env(cs);
            fprintf(stderr, "  cpu%d pc=0x%08x lr=0x%08x sp=0x%08x cpsr=0x%08x halted=%d\n",
                    i, (unsigned)env->regs[15], (unsigned)env->regs[14],
                    (unsigned)env->regs[13], (unsigned)env->uncached_cpsr,
                    cs->halted);
            fprintf(stderr, "    r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x r5=%08x r6=%08x r7=%08x\n",
                    (unsigned)env->regs[0], (unsigned)env->regs[1],
                    (unsigned)env->regs[2], (unsigned)env->regs[3],
                    (unsigned)env->regs[4], (unsigned)env->regs[5],
                    (unsigned)env->regs[6], (unsigned)env->regs[7]);
        }
        last = cur;
    }
    timer_mod_ns(s->dbgdetect_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 50 * SCALE_MS);
}

/* ---- NAND flash controller (S5 Venus protocol) -------------------------- */
/*
 * Quarter-granularity read FIFO.  +0x14/+0x16 select the page row, +0x12
 * the column; 0x78e-class commands (0x7be) queue the selected quarter into
 * a 64-deep FIFO, 0x700 queues the next quarter of the same page; +0x1c
 * drains 512 data + 8 spare per queued quarter in command order.  +0x40
 * bit4 flushes the FIFO.  This serves both loader1/2 (4 quarters/page,
 * prefetched) and loader3 read_page (1 quarter/page).
 *
 * READ ID (0x8006@+0x04) latches nand_id at +0x08; loader3 accepts makers
 * {0x98,0x01,0x2c,0xad,0xec} and device 0xd3.  +0x20 is a scratch geometry
 * register (loader3 strd write / read back).
 *
 * Backing image: 2112-byte pages, quarters packed at {0,520,1040,1560}.
 */
#include "pvc02v_nand_persist.inc"

/* Multi-CPU handshake register at 0x60009cf0.  The real loaders use it to
 * synchronise CPU1..3; with a single vCPU we satisfy the wait loops by
 * returning the value the current stage expects. */
static uint64_t pvc02v_hs_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t pc = current_cpu ? ARM_CPU(current_cpu)->env.regs[15] : 0;
    uint32_t v = s->hs_val;
    if (offset == 4) {
        /* 0x60009cf4: loader2 checks ==1 to SKIP loading loader3 from flash.
         * Return the value the loaders stored (function 0x78c writes it). */
        return s->hs_cf4;
    }
    /* Stage handshake driven by the value the loaders have written:
     * 0 -> loader1 stub, 0x01010100 -> loader2, anything -> loader3. */
    v = s->hs_val ? (uint32_t)s->hs_val * 0x01010100u : 0x01010100u;
    static int dbg;
    if (dbg < 8) { fprintf(stderr, "HS read off=%llx pc=%x size=%u v=%x\n",
        (unsigned long long)offset, pc, size, v); dbg++; }

    if ((pc >= 0x60009d00 && pc < 0x60009e00) ||
        (pc >= 0x00009d00 && pc < 0x00009e00)) {
        v = 0x01010100;            /* loader1 stub waits for CPUs 1..3 */
    } else if ((pc >= 0x60000230 && pc < 0x60000250) ||
               (pc >= 0x00000230 && pc < 0x00000250)) {
        v = 0x04040400;            /* loader2 late handshake wait */
    } else if ((pc >= 0x60000000 && pc < 0x60009000) ||
               (pc >= 0x00000000 && pc < 0x00009000)) {
        v = 0x02020202;            /* loader2 early handshake wait */
    } else if ((pc >= 0x6000a000 && pc < 0x60014000) ||
               (pc >= 0x0000a000 && pc < 0x00014000)) {
        v = 0x08080800;            /* loader3 (SRAM copy) */
    }
    /* loader3 via DDR window: it runs at 0x0..0xa000 (and 0x80000000..).
     * loader2 has finished by then, so the whole low range is loader3. */
    if (s->in_loader3) {
        if ((pc < 0x10000) || (pc >= 0x80000000 && pc < 0x80010000)) {
            v = 0x08080800;
        }
    }
    return v;
}

static void pvc02v_hs_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    PVC02VState *s = opaque;
    fprintf(stderr, "HS write pc=%x v=%x\n",
            current_cpu ? ARM_CPU(current_cpu)->env.regs[15] : 0, (unsigned)value);
    if (offset == 4) {
        s->hs_cf4 = value;
    } else {
        s->hs_val = value;
    }
}

/* DDR controller status at 0x7C0150A8: loader2 polls bit7 until the
 * initialisation completes.  Report ready. */
static uint64_t pvc02v_ddrstat_read(void *opaque, hwaddr offset, unsigned size)
{
    /* bit5 = factory DDR training complete, bit6 = loader2 DDR status;
     * report both ready so the boot chain proceeds. */
    return 0x60;
}

/* Module status block at 0x7C160000: RTOS bus/domain init polls several
 * status words for "done" bits.  0x60 needs bit0+bit1 (sub_41F486E loop),
 * 0xA8/0xAC need bit4+bit8 (sub_41F4800).  RAM-backed sysctl reads 0 and
 * spins forever; report the ready bits per status word. */
static uint64_t pvc02v_modstat_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < size; i++) {
        v |= (uint32_t)s->modstat_regs[offset + i] << (8 * i);
    }
    /* status words report done bits: bit0/1 (0x5C/0x60 loops) and bit4/8
     * (0xA8/0xAC loops).  Report all ready so the domain-init polls exit. */
    return v | 0x113;
}

static void pvc02v_modstat_write(void *opaque, hwaddr offset, uint64_t value,
                                 unsigned size)
{
    PVC02VState *s = opaque;
    unsigned i;
    for (i = 0; i < size; i++) {
        s->modstat_regs[offset + i] = (value >> (8 * i)) & 0xff;
    }
}

static const MemoryRegionOps pvc02v_modstat_ops = {
    .read = pvc02v_modstat_read,
    .write = pvc02v_modstat_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- I2C 控制器（0x7F058000 + index*0x100，GIC INTID 282 + index）。
 * 固件描述表 0x0474152C: bus 0..4 = INTID 282..286 (SPI 250..254)。
 * 写 START (offset 4, 0xF0/0xB0) 立即置 status bit3 (NACK/error) +
 * ctrl bit4 (IRQ_PEND) 并在 ctrl bit5 (IRQ_EN) 置位时拉高 GIC IRQ，
 * 让 LVF 眼传感器轮询等无应答 I2C 外设在 <0.5ms 内结束而非死等 60ms×4×3。 ---- */
static void pvc02v_i2c_update_irq(PVC02VI2cCtx *bus)
{
    if (bus->irq) {
        qemu_set_irq(bus->irq, ((bus->regs[0] & 0x30u) == 0x30u) ? 1 : 0);
    }
}

static uint64_t pvc02v_i2c_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VI2cCtx *bus = opaque;
    uint32_t v = 0;
    static int rd_logged;
    if ((offset & 3u) == 0u && offset <= 0x10u) {
        v = bus->regs[offset >> 2];
    }
    if (bus->s->i2c_trace && rd_logged < 30) {
        fprintf(stderr, "I2C[%d] rd +0x%02x = 0x%08x\n", bus->index, (unsigned)offset, v);
        rd_logged++;
    }
    return v;
}

static void pvc02v_i2c_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    PVC02VI2cCtx *bus = opaque;
    if ((offset & 3u) != 0u || offset > 0x10u) {
        return;
    }
    if (bus->index == 2 && pvc02v_tp_i2c_write(bus, offset, value)) {
        return;
    }
    if (offset == 0) {
        uint32_t pending = bus->regs[0] & (uint32_t)value & 0x10u;
        bus->regs[0] = ((uint32_t)value & ~0x10u) | pending;
    } else {
        bus->regs[offset >> 2] = (uint32_t)value;
    }
    if (offset == 4 && (((value & 0xf0u) == 0xf0u) ||
                        ((value & 0xf0u) == 0xb0u))) {
        if (!bus->s->i2c_no_error) {
            bus->regs[1] |= 0x08u;
            bus->regs[0] |= 0x10u;
        }
    }
    pvc02v_i2c_update_irq(bus);
    if (bus->s->i2c_trace) {
        static int wr_logged;
        if (wr_logged < 30) {
            fprintf(stderr, "I2C[%d] wr +0x%02x <- 0x%08x (ctrl=0x%08x status=0x%08x)\n",
                    bus->index, (unsigned)offset, (unsigned)value,
                    bus->regs[0], bus->regs[1]);
            wr_logged++;
        }
    }
}

static const MemoryRegionOps pvc02v_i2c_ops = {
    .read = pvc02v_i2c_read,
    .write = pvc02v_i2c_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

#include "pvc02v_input_ext.inc"
#include "pvc02v_lens.inc"

/* Module-ready / sub-CPU shared-SRAM handshake at 0x7C1C0000:
 * - offset 0x00: task command/ack handshake (poll ==1, write 2, poll >2, ...),
 *   modeled as stored+1.
 * - offset 0x04: sub-CPU boot ready flag polled != 0 by program 0x0413ABEC.
 * - offset 0x08: DDR handshake struct pointer written by program 0x0413ABE8.
 *   When written with a valid DDR pointer, populate hs+0x54 (SRAM struct offset
 *   0x0100), hs+0x68 (magic 0x1234), the 6 SRAM magic sentinels at
 *   0x7C1C0100 + {0x0130, 0x31D8, 0x4038, 0x42C0, 0x4474, 0x5C60} checked by
 *   0x0413ABF2..0x0413AC64 (otherwise triggers report_system_error 0x28000090),
 *   and the 3 IBIS axis status words at 0x7C1C0100 + {0x56C4, 0x56C8, 0x56CC}
 *   checked by 0x0413bbf8 -> 0x041C034E (otherwise triggers 0x28000080 after ~4s). */
static uint64_t pvc02v_modready_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    if (offset == 0x04) {
        return 1;
    }
    if (offset == 0x08) {
        return s->modready_hs_ptr;
    }
    return s->modready_val + 1;
}

static void pvc02v_modready_write(void *opaque, hwaddr offset, uint64_t value,
                                  unsigned size)
{
    PVC02VState *s = opaque;
    if (offset == 0x00) {
        s->modready_val = value;
    } else if (offset == 0x08) {
        uint32_t ptr = (uint32_t)value;
        s->modready_hs_ptr = ptr;
        if (ptr != 0 && (ptr & 3u) == 0 &&
            (ptr & 0x3FFFFFFFu) < (PVC02V_RAM_SIZE - 0x100u)) {
            static const struct { uint32_t off; uint32_t val; } magic_tbl[] = {
                { 0x0130u, 0x1234u },
                { 0x31D8u, 0x5678u },
                { 0x4038u, 0x9012u },
                { 0x42C0u, 0x3456u },
                { 0x4474u, 0x7890u },
                { 0x56C4u, 0x0001u },
                { 0x56C8u, 0x0001u },
                { 0x56CCu, 0x0001u },
                { 0x5C60u, 0x5678u },
            };
            uint32_t sram_off = 0x0100u;
            uint16_t hs_magic = 0x1234u;
            hwaddr hs = (hwaddr)ptr;
            hwaddr base = 0x7C1C0000ULL + sram_off;
            cpu_physical_memory_write(hs + 0x54, &sram_off, 4);
            cpu_physical_memory_write(hs + 0x68, &hs_magic, 2);
            for (size_t i = 0; i < ARRAY_SIZE(magic_tbl); i++) {
                uint32_t v = magic_tbl[i].val;
                cpu_physical_memory_write(base + magic_tbl[i].off, &v, 4);
            }
        }
    }
}

static const MemoryRegionOps pvc02v_modready_ops = {
    .read = pvc02v_modready_read,
    .write = pvc02v_modready_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- DMP OpenVG 命令列表光栅化器（移植自 S5 pvc03v.c L974-1625） ----------
 * 两条命令列表是 DDR 字流，指令高字节=opcode。cmd1=路径/几何，cmd2=表面/paint。
 * framebuffer PA 运行时从 cmd2[0x01A4] 发现（& 0x3FFFFFFF 剥 DDR 基址）。
 * 像素格式 0xRRGGBBAA（LE 字节 [A,B,G,R]），top-down，Y 翻转（fb_h-1-y）。
 * GX9 后屏分辨率未确证 → fb 跟踪改为"记录面积最大的 fb"（报告 §7 建议）。 */
typedef struct {
    float x0, y0, x1, y1;
    int8_t dir;
} DmpEdge;

typedef struct {
    DmpEdge *data;
    size_t count;
    size_t cap;
} DmpEdgeList;

typedef struct {
    float x;
    int8_t dir;
} DmpXHit;

static float dmp_f24(uint32_t v)
{
    uint32_t mag = v & 0x7fffffu;
    int exp;
    float mant;

    if (mag == 0) {
        return 0.0f;
    }
    exp = (int)((v >> 16) & 0x7fu) - 63;
    mant = 1.0f + (float)(v & 0xffffu) * (1.0f / 65536.0f);
    return ldexpf((v & 0x800000u) ? -mant : mant, exp);
}

static uint32_t dmp_apply_reg(uint32_t *regs, size_t nregs,
                              uint32_t cmd, uint32_t val, uint32_t *out_reg)
{
    uint32_t mask = (cmd >> 16) & 0xfu;
    uint32_t reg = cmd & 0xffffu;
    uint32_t bmask = 0;

    if (out_reg) {
        *out_reg = reg;
    }
    if (reg >= nregs) {
        return 0;
    }
    if (mask & 1u) { bmask |= 0x000000ffu; }
    if (mask & 2u) { bmask |= 0x0000ff00u; }
    if (mask & 4u) { bmask |= 0x00ff0000u; }
    if (mask & 8u) { bmask |= 0xff000000u; }
    regs[reg] = (regs[reg] & ~bmask) | (val & bmask);
    return regs[reg];
}

static void dmp_edges_push(DmpEdgeList *el, float x0, float y0, float x1, float y1)
{
    if (fabsf(y1 - y0) < 1e-5f) {
        return;
    }
    if (el->count == el->cap) {
        el->cap = el->cap ? el->cap * 2 : 1024;
        el->data = g_realloc_n(el->data, el->cap, sizeof(DmpEdge));
    }
    el->data[el->count++] = (DmpEdge){
        .x0 = x0, .y0 = y0, .x1 = x1, .y1 = y1,
        .dir = (y1 > y0) ? 1 : -1,
    };
}

static void dmp_edges_poly(DmpEdgeList *el, const float *px, const float *py, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        int j = (i + 1) % n;
        dmp_edges_push(el, px[i], py[i], px[j], py[j]);
    }
}

static void dmp_edges_stroke_seg(DmpEdgeList *el,
                                 float x0, float y0, float x1, float y1,
                                 float hw)
{
    static const float c8[8] = {
        1.0f, 0.70710678f, 0.0f, -0.70710678f,
        -1.0f, -0.70710678f, 0.0f, 0.70710678f,
    };
    static const float s8[8] = {
        0.0f, 0.70710678f, 1.0f, 0.70710678f,
        0.0f, -0.70710678f, -1.0f, -0.70710678f,
    };
    float dx = x1 - x0;
    float dy = y1 - y0;
    float d = hypotf(dx, dy);
    float nx, ny;
    float qx[4], qy[4], cx[8], cy[8];
    int k;

    if (d < 1e-4f || hw <= 0.0f) {
        return;
    }
    nx = -dy / d * hw;
    ny = dx / d * hw;
    qx[0] = x0 + nx; qy[0] = y0 + ny;
    qx[1] = x1 + nx; qy[1] = y1 + ny;
    qx[2] = x1 - nx; qy[2] = y1 - ny;
    qx[3] = x0 - nx; qy[3] = y0 - ny;
    dmp_edges_poly(el, qx, qy, 4);

    for (k = 0; k < 8; k++) {
        cx[k] = x0 + hw * c8[k];
        cy[k] = y0 + hw * s8[k];
    }
    dmp_edges_poly(el, cx, cy, 8);
    for (k = 0; k < 8; k++) {
        cx[k] = x1 + hw * c8[k];
        cy[k] = y1 + hw * s8[k];
    }
    dmp_edges_poly(el, cx, cy, 8);
}

static void dmp_edges_quad(DmpEdgeList *el, bool is_stroke, float hw,
                           float x0, float y0, float cx, float cy,
                           float x1, float y1)
{
    int steps = is_stroke ? 6 : 8;
    float px = x0, py = y0;
    int i;

    for (i = 1; i <= steps; i++) {
        float t = (float)i / (float)steps;
        float mt = 1.0f - t;
        float nx = mt * mt * x0 + 2.0f * mt * t * cx + t * t * x1;
        float ny = mt * mt * y0 + 2.0f * mt * t * cy + t * t * y1;
        if (is_stroke) {
            dmp_edges_stroke_seg(el, px, py, nx, ny, hw);
        } else {
            dmp_edges_push(el, px, py, nx, ny);
        }
        px = nx;
        py = ny;
    }
}

static void dmp_edges_cubic(DmpEdgeList *el,
                            float x0, float y0, float x1, float y1,
                            float x2, float y2, float x3, float y3)
{
    int steps = 8;
    float px = x0, py = y0;
    int i;

    for (i = 1; i <= steps; i++) {
        float t = (float)i / (float)steps;
        float mt = 1.0f - t;
        float mt2 = mt * mt;
        float t2 = t * t;
        float nx = mt2 * mt * x0 + 3.0f * mt2 * t * x1 +
                   3.0f * mt * t2 * x2 + t2 * t * x3;
        float ny = mt2 * mt * y0 + 3.0f * mt2 * t * y1 +
                   3.0f * mt * t2 * y2 + t2 * t * y3;
        dmp_edges_push(el, px, py, nx, ny);
        px = nx;
        py = ny;
    }
}

static int dmp_xhit_cmp(const void *a, const void *b)
{
    float ax = ((const DmpXHit *)a)->x;
    float bx = ((const DmpXHit *)b)->x;
    return (ax < bx) ? -1 : (ax > bx ? 1 : 0);
}

static inline uint32_t dmp_sample_tex(const uint8_t *ram, uint32_t tex_off,
                                      uint32_t tex_w, uint32_t tex_h,
                                      uint32_t tex_stride, float u, float v)
{
    int tx, ty;
    uint32_t px;

    if (tex_w == 0 || tex_h == 0 || tex_stride == 0) {
        return 0x60646cffu;
    }
    tx = (int)(u * (float)tex_w);
    ty = (int)(v * (float)tex_h);
    if (tx < 0) { tx = 0; }
    if (tx >= (int)tex_w) { tx = (int)tex_w - 1; }
    if (ty < 0) { ty = 0; }
    if (ty >= (int)tex_h) { ty = (int)tex_h - 1; }
    /* GX9 DMP driver already sets tm[4] = -1/tex_h (mapping OpenVG bottom-up y
     * directly to DDR top-down v: v=0 at top row, v=1 at bottom row), so do NOT
     * flip ty again here. */
    if ((uint64_t)tex_off + ((uint64_t)ty * tex_stride + (uint64_t)tx) * 4ULL + 4ULL >
        PVC02V_RAM_SIZE) {
        return 0x60646cffu;
    }
    memcpy(&px, ram + tex_off + ((size_t)ty * tex_stride + (size_t)tx) * 4u, 4);
    return px;
}

/* Map guest DDR address (including GX9's 0x1xxxxxxx uncached alias of
 * DDR 0x0xxxxxxx, 0x4/5xxxxxxx alias4, 0x8..0xB ram, 0xC..0xE aliasC) to
 * its byte offset inside s->ram_ptr. */
static inline uint32_t pvc02v_ddr_off(uint32_t pa)
{
    if (pa >= 0x10000000u && pa < 0x20000000u) {
        return pa - 0x10000000u;
    }
    if (pa >= 0x40000000u && pa < 0x60000000u) {
        return pa - 0x40000000u;
    }
    return pa & 0x3fffffffu;
}

static void pvc02v_dmp_raster_strip(PVC02VState *s, const DmpEdgeList *el,
                                    const uint32_t *r1, const uint32_t *r2)
{
    uint32_t fb_pa = pvc02v_ddr_off(r2[0x01a4]);
    uint32_t fb_dims = r2[0x01a3];
    uint32_t fb_w = fb_dims & 0xffffu;
    uint32_t fb_h = (fb_dims >> 16) & 0xffffu;
    uint32_t a4 = r2[0x00a4] & 0xffffu;
    uint32_t a5 = r2[0x00a5];
    uint32_t r83 = r1[0x0083];
    bool aa4 = (r1[0x0060] & 2u) != 0;
    bool is_stroke = (r1[0x0060] & 0x100u) == 0;
    uint32_t h_strip = ((r83 >> 16) & 0xffffu) / (aa4 ? 4u : 1u);
    bool rule_eo = is_stroke ? false : ((a5 & 0x100u) == 0);
    int sx0 = 0, sy0 = 0, sx1, sy1;
    int y_start, y_end, y, sub;
    uint32_t paint_mode = r2[0x0184] & 0x0fu;
    bool blend_over = (r2[0x01a5] & 1u) != 0;
    bool scissor_en = (r2[0x0115] & 1u) != 0;
    uint32_t scissor_cnt = scissor_en ? (r2[0x0100] & 0xffu) : 0u;
    int sc_x0[32], sc_x1[32], sc_y0[32], sc_y1[32];
    uint32_t solid = r2[0x0185];
    uint32_t tex_off = pvc02v_ddr_off(r2[0x0155]);
    uint32_t tex_w = (r2[0x0158] >> 16) & 0xffffu;
    uint32_t tex_h = r2[0x0158] & 0xffffu;
    uint32_t tex_stride = (r2[0x0152] >> 16) & 0xffffu;
    float tm[6] = { 0 }, gm[6] = { 0 };
    uint32_t *fb;
    uint8_t *cov;
    DmpXHit *hits = NULL;
    size_t hits_cap = 0;

    if (!s->ram_ptr || fb_w == 0 || fb_h == 0 || fb_w > 2048 || fb_h > 2048) {
        return;
    }
    if ((uint64_t)fb_pa + (uint64_t)fb_w * fb_h * 4ULL > PVC02V_RAM_SIZE) {
        return;
    }
    /* 记录面积最大的 fb 供 scanout（GX9 分辨率动态，不硬编码阈值）。 */
    if ((uint64_t)fb_w * fb_h >= (uint64_t)s->dmp_fb_w * s->dmp_fb_h) {
        s->dmp_fb_pa = fb_pa;
        s->dmp_last_fb_pa = fb_pa;
        s->dmp_fb_w = fb_w;
        s->dmp_fb_h = fb_h;
        s->dmp_fb_active = true;
    }

    if (el->count == 0 || h_strip == 0) {
        return;
    }

    sx1 = (int)fb_w - 1;
    sy1 = (int)fb_h - 1;
    if (scissor_en) {
        uint32_t si;
        if (scissor_cnt == 0) {
            return;
        }
        if (scissor_cnt > 32u) {
            scissor_cnt = 32u;
        }
        sx0 = (int)fb_w;
        sy0 = (int)fb_h;
        sx1 = -1;
        sy1 = -1;
        for (si = 0; si < scissor_cnt; si++) {
            uint32_t c0 = r2[0x00c0 + si * 2u];
            uint32_t c1 = r2[0x00c1 + si * 2u];
            int rx0 = MAX(0, (int)(c0 & 0xffffu));
            int rx1 = MIN((int)fb_w - 1, (int)((c0 >> 16) & 0xffffu));
            int ry0 = MAX(0, (int)(c1 & 0xffffu));
            int ry1 = MIN((int)fb_h - 1, (int)((c1 >> 16) & 0xffffu));
            sc_x0[si] = rx0;
            sc_x1[si] = rx1;
            sc_y0[si] = ry0;
            sc_y1[si] = ry1;
            if (rx0 <= rx1 && ry0 <= ry1) {
                sx0 = MIN(sx0, rx0);
                sx1 = MAX(sx1, rx1);
                sy0 = MIN(sy0, ry0);
                sy1 = MAX(sy1, ry1);
            }
        }
    }
    y_start = MAX(sy0, (int)a4);
    y_end = MIN(sy1 + 1, (int)(a4 + h_strip));
    if (s->dmp_trace) {
        fprintf(stderr,
                "[dmp] strip fb=0x%08x %ux%u clip=%d..%d x=%d..%d edges=%zu"
                " paint=%u solid=0x%08x blend=%u",
                fb_pa, fb_w, fb_h, y_start, y_end - 1, sx0, sx1, el->count,
                paint_mode, solid, blend_over);
        if (paint_mode == 2u) {
            fprintf(stderr, " tex=0x%08x(%ux%u/%u) tm=(%.4f,%.4f,%.4f;%.4f,%.4f,%.4f)",
                    tex_off, tex_w, tex_h, tex_stride,
                    dmp_f24(r2[0x010c]), dmp_f24(r2[0x010d]), dmp_f24(r2[0x010e]),
                    dmp_f24(r2[0x010f]), dmp_f24(r2[0x0110]), dmp_f24(r2[0x0111]));
        }
        fprintf(stderr, "\n");
    }
    if (y_start >= y_end || sx0 > sx1) {
        return;
    }

    if (paint_mode == 2u) {
        tm[0] = dmp_f24(r2[0x010c]); tm[1] = dmp_f24(r2[0x010d]); tm[2] = dmp_f24(r2[0x010e]);
        tm[3] = dmp_f24(r2[0x010f]); tm[4] = dmp_f24(r2[0x0110]); tm[5] = dmp_f24(r2[0x0111]);
    } else if (paint_mode == 0u) {
        gm[0] = dmp_f24(r2[0x0103]); gm[1] = dmp_f24(r2[0x0104]); gm[2] = dmp_f24(r2[0x0105]);
        gm[3] = dmp_f24(r2[0x0106]); gm[4] = dmp_f24(r2[0x0107]); gm[5] = dmp_f24(r2[0x0108]);
    }

    fb = (uint32_t *)(s->ram_ptr + fb_pa);
    cov = g_malloc(fb_w);
    sub = aa4 ? 2 : 1;

    for (y = y_start; y < y_end; y++) {
        int sy;
        int min_x = (int)fb_w, max_x = -1;

        memset(cov + sx0, 0, (size_t)(sx1 - sx0 + 1));
        for (sy = 0; sy < sub; sy++) {
            float yy = (float)y + ((float)sy + 0.5f) / (float)sub;
            size_t nhits = 0, ei, hi;
            int winding = 0;

            for (ei = 0; ei < el->count; ei++) {
                const DmpEdge *e = &el->data[ei];
                if ((e->y0 <= yy && yy < e->y1) || (e->y1 <= yy && yy < e->y0)) {
                    float t = (yy - e->y0) / (e->y1 - e->y0);
                    float ix = e->x0 + t * (e->x1 - e->x0);
                    if (nhits == hits_cap) {
                        hits_cap = hits_cap ? hits_cap * 2 : 128;
                        hits = g_realloc_n(hits, hits_cap, sizeof(DmpXHit));
                    }
                    hits[nhits++] = (DmpXHit){ .x = ix, .dir = e->dir };
                }
            }
            if (nhits < 2) {
                continue;
            }
            qsort(hits, nhits, sizeof(DmpXHit), dmp_xhit_cmp);
            for (hi = 0; hi + 1 < nhits; hi++) {
                winding += hits[hi].dir;
                if (rule_eo ? ((winding & 1) != 0) : (winding != 0)) {
                    int ix0 = (int)(hits[hi].x + 0.5f);
                    int ix1 = (int)(hits[hi + 1].x + 0.5f);
                    int x;
                    if (ix0 < sx0) { ix0 = sx0; }
                    if (ix1 > sx1 + 1) { ix1 = sx1 + 1; }
                    if (ix0 < ix1) {
                        if (ix0 < min_x) { min_x = ix0; }
                        if (ix1 - 1 > max_x) { max_x = ix1 - 1; }
                        for (x = ix0; x < ix1; x++) {
                            cov[x]++;
                        }
                    }
                }
            }
        }
        if (min_x <= max_x) {
            /* 硬件把 OpenVG y 写到 top-down DDR 行 (fb_h-1-y)。 */
            uint32_t fb_y = (fb_h - 1u) - (uint32_t)y;
            uint32_t *row = fb + (size_t)fb_y * fb_w;
            int x;
            for (x = min_x; x <= max_x; x++) {
                uint8_t c = cov[x];
                uint32_t src_col, sa, sr, sg, sb, ea;
                if (c == 0) {
                    continue;
                }
                if (scissor_cnt > 1u) {
                    uint32_t si;
                    bool inside = false;
                    for (si = 0; si < scissor_cnt; si++) {
                        if (x >= sc_x0[si] && x <= sc_x1[si] &&
                            y >= sc_y0[si] && y <= sc_y1[si]) {
                            inside = true;
                            break;
                        }
                    }
                    if (!inside) {
                        continue;
                    }
                }
                if (paint_mode == 2u) {
                    float u = tm[0] * (float)x + tm[1] * (float)y + tm[2];
                    float v = tm[3] * (float)x + tm[4] * (float)y + tm[5];
                    src_col = dmp_sample_tex(s->ram_ptr, tex_off,
                                             tex_w, tex_h, tex_stride, u, v);
                    sr = (src_col >> 24) & 0xffu;
                    sg = (src_col >> 16) & 0xffu;
                    sb = (src_col >> 8) & 0xffu;
                    sa = src_col & 0xffu;
                } else {
                    if (paint_mode == 0u) {
                        float t = gm[0] * (float)x + gm[1] * (float)y + gm[2];
                        int gi;
                        if (t == 0.0f && (gm[3] != 0.0f || gm[4] != 0.0f)) {
                            t = gm[3] * (float)x + gm[4] * (float)y + gm[5];
                        }
                        gi = (int)(t * 255.0f + 0.5f);
                        if (gi < 0) { gi = 0; }
                        if (gi > 255) { gi = 255; }
                        src_col = s->dmp_grad_lut[gi];
                    } else {
                        src_col = solid;
                    }
                    /* 纯色/渐变寄存器 0xAABBGGRR → DDR 0xRRGGBBAA。 */
                    sa = (src_col >> 24) & 0xffu;
                    sb = (src_col >> 16) & 0xffu;
                    sg = (src_col >> 8) & 0xffu;
                    sr = src_col & 0xffu;
                }
                ea = (sa * c) / (uint32_t)sub;
                if (!blend_over) {
                    row[x] = (sr << 24) | (sg << 16) | (sb << 8) | ea;
                } else if (ea == 255u) {
                    row[x] = (sr << 24) | (sg << 16) | (sb << 8) | 0xffu;
                } else if (ea > 0u) {
                    uint32_t dst = row[x];
                    uint32_t dr = (dst >> 24) & 0xffu;
                    uint32_t dg = (dst >> 16) & 0xffu;
                    uint32_t db = (dst >> 8) & 0xffu;
                    uint32_t da = dst & 0xffu;
                    uint32_t inv = 255u - ea;
                    uint32_t or_ = (sr * ea + dr * inv) / 255u;
                    uint32_t og_ = (sg * ea + dg * inv) / 255u;
                    uint32_t ob_ = (sb * ea + db * inv) / 255u;
                    uint32_t oa_ = ea + (da * inv) / 255u;
                    row[x] = (or_ << 24) | (og_ << 16) | (ob_ << 8) | oa_;
                }
            }
        }
    }

    g_free(cov);
    g_free(hits);
}

static void pvc02v_dmp_execute_render(PVC02VState *s)
{
    uint32_t l1_pa = pvc02v_ddr_off(s->dmp_regs[0x10d4 / 4]);
    uint32_t l1_len = s->dmp_regs[0x10dc / 4] * 8u;
    uint32_t l2_pa = pvc02v_ddr_off(s->dmp_regs[0x10e4 / 4]);
    uint32_t l2_len = s->dmp_regs[0x10ec / 4] * 8u;
    const uint8_t *b1, *b2;
    uint32_t p1 = 0, p2 = 0;
    DmpEdgeList el = { 0 };
    float cx = 0.0f, cy = 0.0f;

    if (!s->ram_ptr || l1_len == 0 || l2_len == 0) {
        return;
    }
    if ((uint64_t)l1_pa + l1_len > PVC02V_RAM_SIZE ||
        (uint64_t)l2_pa + l2_len > PVC02V_RAM_SIZE) {
        return;
    }
    b1 = s->ram_ptr + l1_pa;
    b2 = s->ram_ptr + l2_pa;

    while (p1 + 4u <= l1_len) {
        uint32_t w;
        uint32_t top;

        memcpy(&w, b1 + p1, 4);
        top = w >> 24;
        if (top == 0x40u && p1 + 8u <= l1_len) {
            uint32_t val, reg = 0;
            memcpy(&val, b1 + p1 + 4, 4);
            dmp_apply_reg(s->dmp_c1_regs, ARRAY_SIZE(s->dmp_c1_regs), w, val, &reg);
            p1 += 8u;
            if (reg == 0x007cu && val != 0) {
                /* 推进 cmd2 直到匹配的 0x01a6 kick。 */
                bool kicked = false;
                while (p2 + 4u <= l2_len) {
                    uint32_t w2;
                    memcpy(&w2, b2 + p2, 4);
                    if ((w2 >> 24) == 0x40u && p2 + 8u <= l2_len) {
                        uint32_t v2, reg2 = 0;
                        memcpy(&v2, b2 + p2 + 4, 4);
                        dmp_apply_reg(s->dmp_c2_regs, ARRAY_SIZE(s->dmp_c2_regs),
                                      w2, v2, &reg2);
                        p2 += 8u;
                        if (reg2 == 0x016bu) {
                            s->dmp_grad_idx = 0;
                        } else if (reg2 == 0x016cu && s->dmp_grad_idx < 256u) {
                            s->dmp_grad_lut[s->dmp_grad_idx++] = v2;
                        } else if (reg2 == 0x01a6u && v2 != 0) {
                            kicked = true;
                            break;
                        }
                    } else {
                        p2 += 4u;
                    }
                }
                if (kicked) {
                    /* 跳过 mask 表面任务（cmd2 0x01a0/0x0184 bit8）。 */
                    bool mask_job = ((s->dmp_c2_regs[0x01a0] & 0x100u) != 0) ||
                                    ((s->dmp_c2_regs[0x0184] & 0x100u) != 0);
                    if (!mask_job) {
                        pvc02v_dmp_raster_strip(s, &el, s->dmp_c1_regs,
                                                s->dmp_c2_regs);
                    }
                }
                el.count = 0;
            }
        } else if (top == 0x28u && p1 + 12u <= l1_len) {
            float xy[2];
            float m00 = dmp_f24(s->dmp_c1_regs[0x40]);
            float m10 = dmp_f24(s->dmp_c1_regs[0x41]);
            float m01 = dmp_f24(s->dmp_c1_regs[0x43]);
            float m11 = dmp_f24(s->dmp_c1_regs[0x44]);
            float m02 = dmp_f24(s->dmp_c1_regs[0x46]);
            float m12 = dmp_f24(s->dmp_c1_regs[0x47]);
            memcpy(xy, b1 + p1 + 4, 8);
            cx = m00 * xy[0] + m01 * xy[1] + m02;
            cy = m10 * xy[0] + m11 * xy[1] + m12;
            p1 += 12u;
        } else if (top == 0x29u && p1 + 12u <= l1_len) {
            float xy[2], nx, ny;
            float m00 = dmp_f24(s->dmp_c1_regs[0x40]);
            float m10 = dmp_f24(s->dmp_c1_regs[0x41]);
            float m01 = dmp_f24(s->dmp_c1_regs[0x43]);
            float m11 = dmp_f24(s->dmp_c1_regs[0x44]);
            float m02 = dmp_f24(s->dmp_c1_regs[0x46]);
            float m12 = dmp_f24(s->dmp_c1_regs[0x47]);
            bool is_stroke = (s->dmp_c1_regs[0x60] & 0x100u) == 0;
            memcpy(xy, b1 + p1 + 4, 8);
            nx = m00 * xy[0] + m01 * xy[1] + m02;
            ny = m10 * xy[0] + m11 * xy[1] + m12;
            if (is_stroke) {
                dmp_edges_stroke_seg(&el, cx, cy, nx, ny, dmp_f24(s->dmp_c1_regs[0x69]));
            } else {
                dmp_edges_push(&el, cx, cy, nx, ny);
            }
            cx = nx;
            cy = ny;
            p1 += 12u;
        } else if (top == 0x30u && p1 + 20u <= l1_len) {
            float q[4], qtx, qty, nx, ny;
            float m00 = dmp_f24(s->dmp_c1_regs[0x40]);
            float m10 = dmp_f24(s->dmp_c1_regs[0x41]);
            float m01 = dmp_f24(s->dmp_c1_regs[0x43]);
            float m11 = dmp_f24(s->dmp_c1_regs[0x44]);
            float m02 = dmp_f24(s->dmp_c1_regs[0x46]);
            float m12 = dmp_f24(s->dmp_c1_regs[0x47]);
            bool is_stroke = (s->dmp_c1_regs[0x60] & 0x100u) == 0;
            memcpy(q, b1 + p1 + 4, 16);
            qtx = m00 * q[0] + m01 * q[1] + m02;
            qty = m10 * q[0] + m11 * q[1] + m12;
            nx = m00 * q[2] + m01 * q[3] + m02;
            ny = m10 * q[2] + m11 * q[3] + m12;
            dmp_edges_quad(&el, is_stroke, dmp_f24(s->dmp_c1_regs[0x69]),
                           cx, cy, qtx, qty, nx, ny);
            cx = nx;
            cy = ny;
            p1 += 20u;
        } else if (top == 0x31u && p1 + 28u <= l1_len) {
            float c[6];
            float m00 = dmp_f24(s->dmp_c1_regs[0x40]);
            float m10 = dmp_f24(s->dmp_c1_regs[0x41]);
            float m01 = dmp_f24(s->dmp_c1_regs[0x43]);
            float m11 = dmp_f24(s->dmp_c1_regs[0x44]);
            float m02 = dmp_f24(s->dmp_c1_regs[0x46]);
            float m12 = dmp_f24(s->dmp_c1_regs[0x47]);
            float x1, y1, x2, y2, x3, y3;
            bool is_stroke = (s->dmp_c1_regs[0x60] & 0x100u) == 0;
            memcpy(c, b1 + p1 + 4, 24);
            x1 = m00 * c[0] + m01 * c[1] + m02; y1 = m10 * c[0] + m11 * c[1] + m12;
            x2 = m00 * c[2] + m01 * c[3] + m02; y2 = m10 * c[2] + m11 * c[3] + m12;
            x3 = m00 * c[4] + m01 * c[5] + m02; y3 = m10 * c[4] + m11 * c[5] + m12;
            if (!is_stroke) {
                dmp_edges_cubic(&el, cx, cy, x1, y1, x2, y2, x3, y3);
            } else {
                float hw = dmp_f24(s->dmp_c1_regs[0x69]);
                float px = cx, py = cy;
                int si;
                for (si = 1; si <= 6; si++) {
                    float t = (float)si / 6.0f, mt = 1.0f - t;
                    float nx = mt*mt*mt*cx + 3.0f*mt*mt*t*x1 + 3.0f*mt*t*t*x2 + t*t*t*x3;
                    float ny = mt*mt*mt*cy + 3.0f*mt*mt*t*y1 + 3.0f*mt*t*t*y2 + t*t*t*y3;
                    dmp_edges_stroke_seg(&el, px, py, nx, ny, hw);
                    px = nx; py = ny;
                }
            }
            cx = x3;
            cy = y3;
            p1 += 28u;
        } else if (top == 0x33u && p1 + 36u <= l1_len) {
            bool is_stroke = (s->dmp_c1_regs[0x60] & 0x100u) == 0;
            if (!is_stroke) {
                float c[8];
                float m00 = dmp_f24(s->dmp_c1_regs[0x40]);
                float m10 = dmp_f24(s->dmp_c1_regs[0x41]);
                float m01 = dmp_f24(s->dmp_c1_regs[0x43]);
                float m11 = dmp_f24(s->dmp_c1_regs[0x44]);
                float m02 = dmp_f24(s->dmp_c1_regs[0x46]);
                float m12 = dmp_f24(s->dmp_c1_regs[0x47]);
                float x0, y0, x1, y1, x2, y2, x3, y3;
                memcpy(c, b1 + p1 + 4, 32);
                x0 = m00 * c[0] + m01 * c[1] + m02; y0 = m10 * c[0] + m11 * c[1] + m12;
                x1 = m00 * c[2] + m01 * c[3] + m02; y1 = m10 * c[2] + m11 * c[3] + m12;
                x2 = m00 * c[4] + m01 * c[5] + m02; y2 = m10 * c[4] + m11 * c[5] + m12;
                x3 = m00 * c[6] + m01 * c[7] + m02; y3 = m10 * c[6] + m11 * c[7] + m12;
                dmp_edges_cubic(&el, x0, y0, x1, y1, x2, y2, x3, y3);
                cx = x3;
                cy = y3;
            }
            p1 += 36u;
        } else if ((top == 0x2au || top == 0x2bu || top == 0x2cu) &&
                   p1 + 12u <= l1_len) {
            p1 += 12u;
        } else {
            p1 += 4u;
        }
    }

    /* 排空最后一个 kick 之后的 cmd2 寄存器写。 */
    while (p2 + 4u <= l2_len) {
        uint32_t w2;
        memcpy(&w2, b2 + p2, 4);
        if ((w2 >> 24) == 0x40u && p2 + 8u <= l2_len) {
            uint32_t v2, reg2 = 0;
            memcpy(&v2, b2 + p2 + 4, 4);
            dmp_apply_reg(s->dmp_c2_regs, ARRAY_SIZE(s->dmp_c2_regs), w2, v2, &reg2);
            p2 += 8u;
        } else {
            p2 += 4u;
        }
    }

    g_free(el.data);
}

/* ---- DMP SMAPH-H GPU @ 0x7C168000（移植自 S5 pvc03v.c L1627-1797） --------
 * GX9 的 DMP/EGL/OpenVG 驱动在 postboot1.bin：提交命令列表后 wai_sem 死等，
 * 三个 GIC SPI 完成中断唤醒它（handler 0x07E3E8C2/F8/920，动作与 S5 逐条吻合）：
 *   INTID 256 渲染完成：读 +0x34=0x80000000，清 +0x1020=0、+0x1800=0
 *   INTID 257 surf 完成：读 +0x34=0x40000000，清 +0x1C=0
 *   INTID 258 BLT 完成：读 +0x34=0x04000000，清 +0xC18=0
 * 渲染=真光栅化；surf=真填充；BLT=完成桩（同 S5）。
 * PVC02V_DMP_GPU=0 关闭；PVC02V_DMP_TRACE=1 跟踪提交。 */
/* Resolve active AVIO OSD front-buffer PA (0x05F8D89C flips atomically after
 * multi-pass DMP redraw completes, avoiding mid-draw back-buffer flicker). */
static inline uint32_t pvc02v_nova_osd_pa(const PVC02VState *s)
{
    if (!s->ram_ptr || 0x01518020u > PVC02V_RAM_SIZE) {
        return 0u;
    }
    uint32_t pa_raw = 0;
    memcpy(&pa_raw, s->ram_ptr + 0x01518000u + 20u, 4);
    if (pa_raw == 0u) {
        return 0u;
    }
    uint32_t pa = pvc02v_ddr_off(pa_raw);
    if (pa != 0u && s->dmp_fb_w > 0 && s->dmp_fb_h > 0 &&
        (uint64_t)pa + (uint64_t)s->dmp_fb_w * s->dmp_fb_h * 4ULL <= PVC02V_RAM_SIZE) {
        return pa;
    }
    return 0u;
}

static inline uint32_t pvc02v_nova_hud_pa(const PVC02VState *s, uint32_t *out_seq)
{
    if (!s->ram_ptr || 0x01518020u > PVC02V_RAM_SIZE) {
        if (out_seq) { *out_seq = 0u; }
        return 0u;
    }
    uint32_t pa_raw = 0, seq = 0;
    memcpy(&pa_raw, s->ram_ptr + 0x01518000u + 24u, 4);
    memcpy(&seq,    s->ram_ptr + 0x01518000u + 28u, 4);
    if (out_seq) { *out_seq = seq; }
    if (pa_raw == 0u) {
        return 0u;
    }
    uint32_t pa = pvc02v_ddr_off(pa_raw);
    if (pa != 0u &&
        (uint64_t)pa + (uint64_t)PVC02V_LV_W * PVC02V_LV_H * 4ULL <= PVC02V_RAM_SIZE) {
        return pa;
    }
    return 0u;
}

static inline uint8_t pvc02v_nova_night_get(const PVC02VState *s, uint8_t *out_luma)
{
    if (!s->ram_ptr || 0x01518028u > PVC02V_RAM_SIZE) {
        if (out_luma) { *out_luma = 0u; }
        return 0u;
    }
    uint8_t nm = s->ram_ptr[0x01518000u + 32u];
    uint8_t nl = s->ram_ptr[0x01518000u + 33u];
    if (out_luma) { *out_luma = nl; }
    return (nm <= 5u) ? nm : 0u;
}

static inline uint8_t pvc02v_nova_nd_lv_dim_get(const PVC02VState *s)
{
    if (!s->ram_ptr || 0x01518028u > PVC02V_RAM_SIZE) {
        return 0u;
    }
    uint8_t d = s->ram_ptr[0x01518000u + 34u];
    return (d <= 3u) ? d : 0u;
}

static uint32_t pvc02v_osd_front_pa(const PVC02VState *s)
{
    uint32_t nova_pa = pvc02v_nova_osd_pa(s);
    if (nova_pa != 0u) {
        return nova_pa;
    }
    if (s->ram_ptr && s->dmp_fb_w > 0 && s->dmp_fb_h > 0) {
        uint32_t raw = 0;
        memcpy(&raw, s->ram_ptr + 0x05F8D89Cu, 4);
        if (raw != 0) {
            uint32_t pa = pvc02v_ddr_off(raw);
            if (pa != 0 &&
                (uint64_t)pa + (uint64_t)s->dmp_fb_w * s->dmp_fb_h * 4ULL <= PVC02V_RAM_SIZE) {
                return pa;
            }
        }
    }
    return s->dmp_fb_pa;
}

/* Resolve AVIO 8-bit indexed CLUT OSD Plane A (e.g. Live Histogram rendered
 * by postboot1 at 0xD0000000/0xD0040000 via descriptor table 0x07F98358). */
static bool pvc02v_osd_plane_a_get(const PVC02VState *s,
                                   const uint8_t **out_buf,
                                   uint32_t *out_w, uint32_t *out_h,
                                   uint32_t *out_stride,
                                   const uint32_t **out_clut)
{
    uint32_t ctrl = 0;
    uint32_t desc[5];
    uint32_t va, pw, ph, stride, ram_off;
    const uint32_t *clut;

    if (!s->ram_ptr) {
        return false;
    }
    memcpy(&ctrl, s->ram_ptr + 0x07DF53D0u + 0x40u, 4);
    if (ctrl >= 2u) {
        ctrl = 0u;
    }
    memcpy(desc, s->ram_ptr + 0x07F98358u + ctrl * 20u, sizeof(desc));
    pw = desc[2] & 0xFFFFu;
    ph = (desc[2] >> 16) & 0xFFFFu;
    stride = desc[3];
    va = (desc[0] >= 0xC0000000u && desc[0] < 0xE0000000u) ? desc[0] : desc[1];
    if (va < 0xC0000000u || va >= 0xE0000000u ||
        pw == 0u || pw > 1280u || ph == 0u || ph > 720u ||
        stride < pw || stride > 2048u) {
        return false;
    }
    ram_off = va - 0xC0000000u; /* aliasC maps 0xC/0xDxxxxxxx directly into s->ram */
    if ((uint64_t)ram_off + (uint64_t)stride * ph > PVC02V_RAM_SIZE) {
        return false;
    }
    if (s->lcd_crop && pw == 640u && ph == 360u) {
        uint32_t log_w = 0, log_h = 0, full_w = 0, full_h = 0;
        memcpy(&log_w,  s->ram_ptr + 0x07F98268u, 4);
        memcpy(&log_h,  s->ram_ptr + 0x07F9826Cu, 4);
        memcpy(&full_w, s->ram_ptr + 0x07F98278u, 4);
        memcpy(&full_h, s->ram_ptr + 0x07F9827Cu, 4);
        if (log_w > 0u && log_h > 0u &&
            full_w >= log_w && full_h >= log_h &&
            full_w <= 2048u && full_h <= 2048u) {
            uint32_t crop_w = (pw * log_w) / full_w;
            uint32_t crop_h = (ph * log_h) / full_h;
            if (crop_w > 0u && crop_w <= pw && crop_h > 0u && crop_h <= ph) {
                pw = crop_w;
                ph = crop_h;
            }
        } else {
            pw = 360u;
            ph = 240u;
        }
    }
    if (0x0467B88Cu + 256u * 4u > PVC02V_RAM_SIZE) {
        return false;
    }
    clut = (const uint32_t *)(s->ram_ptr + 0x0467B88Cu);
    if (clut[0xFD] != 0xFFFFFFFFu) {
        return false;
    }
    if (out_buf) { *out_buf = s->ram_ptr + ram_off; }
    if (out_w) { *out_w = pw; }
    if (out_h) { *out_h = ph; }
    if (out_stride) { *out_stride = stride; }
    if (out_clut) { *out_clut = clut; }
    return true;
}

static uint32_t pvc02v_osd_plane_a_sig(const PVC02VState *s)
{
    const uint8_t *buf = NULL;
    uint32_t pw = 0, ph = 0, stride = 0;
    const uint32_t *clut = NULL;
    if (!pvc02v_osd_plane_a_get(s, &buf, &pw, &ph, &stride, &clut)) {
        return 0u;
    }
    uint32_t h = 2166136261u;
    uintptr_t addr = (uintptr_t)buf;
    h = (h ^ (uint32_t)addr) * 16777619u;
    h = (h ^ (pw | (ph << 16))) * 16777619u;
    size_t total_bytes = (size_t)stride * ph;
    for (size_t off = 0; off + 4u <= total_bytes; off += 16u) {
        uint32_t wv;
        memcpy(&wv, buf + off, 4);
        h = (h ^ wv) * 16777619u;
    }
    for (size_t off = 0; off < 64u; off += 4u) {
        uint32_t hv;
        memcpy(&hv, s->ram_ptr + 0x07FE069Cu + off, 4);
        h = (h ^ hv) * 16777619u;
    }
    return h ? h : 1u;
}

static void pvc02v_dmp_complete(void *opaque)
{
    PVC02VState *s = opaque;

    if (s->dmp_pending & 1u) {
        s->dmp_pending &= ~1u;
        pvc02v_dmp_execute_render(s);
        {
            uint32_t front_pa = pvc02v_osd_front_pa(s);
            if (front_pa == 0 || front_pa != s->osd_front_pa ||
                s->dmp_last_fb_pa == front_pa) {
                s->osd_dirty = true;
            }
        }
        s->dmp_regs[0x34 / 4] = 0x80000000u;
        if (s->dmp_trace) {
            fprintf(stderr,
                    "[dmp] irq render #%u l1=0x%08x(0x%x) l2=0x%08x(0x%x)\n",
                    s->dmp_job_count,
                    s->dmp_regs[0x10d4 / 4], s->dmp_regs[0x10dc / 4],
                    s->dmp_regs[0x10e4 / 4], s->dmp_regs[0x10ec / 4]);
        }
        qemu_irq_raise(s->dmp_irq_render);
    } else if (s->dmp_pending & 2u) {
        s->dmp_pending &= ~2u;
        s->osd_dirty = true;
        s->dmp_regs[0x34 / 4] = 0x04000000u;
        if (s->dmp_trace) {
            fprintf(stderr,
                    "[dmp] irq blt    #%u src=0x%08x dst=0x%08x\n",
                    s->dmp_job_count,
                    s->dmp_regs[0x0c00 / 4], s->dmp_regs[0x0c04 / 4]);
        }
        qemu_irq_raise(s->dmp_irq_blt);
    } else if (s->dmp_pending & 4u) {
        s->dmp_pending &= ~4u;
        /* surface fill：真填充 [+0x10, +0x14) 区间（同 S5） */
        if (s->ram_ptr) {
            uint32_t s_pa = pvc02v_ddr_off(s->dmp_regs[0x0010 / 4]);
            uint32_t e_pa = pvc02v_ddr_off(s->dmp_regs[0x0014 / 4]);
            uint32_t fill = s->dmp_regs[0x0018 / 4];
            if (e_pa > s_pa && e_pa <= PVC02V_RAM_SIZE &&
                (e_pa - s_pa) <= 0x400000u) {
                if (fill == 0u) {
                    memset(s->ram_ptr + s_pa, 0, e_pa - s_pa);
                } else {
                    uint32_t *p = (uint32_t *)(s->ram_ptr + s_pa);
                    uint32_t n = (e_pa - s_pa) / 4u;
                    for (uint32_t i = 0; i < n; i++) {
                        p[i] = fill;
                    }
                }
            }
        }
        {
            uint32_t front_pa = pvc02v_osd_front_pa(s);
            if (front_pa == 0 || front_pa != s->osd_front_pa ||
                (s->dmp_regs[0x0014 / 4] != 0 &&
                 pvc02v_ddr_off(s->dmp_regs[0x0010 / 4]) <= front_pa &&
                 pvc02v_ddr_off(s->dmp_regs[0x0014 / 4]) > front_pa)) {
                s->osd_dirty = true;
            }
        }
        s->dmp_regs[0x34 / 4] = 0x40000000u;
        if (s->dmp_trace) {
            fprintf(stderr,
                    "[dmp] irq surf   #%u r10=0x%08x r14=0x%08x r18=0x%08x\n",
                    s->dmp_job_count,
                    s->dmp_regs[0x0010 / 4], s->dmp_regs[0x0014 / 4],
                    s->dmp_regs[0x0018 / 4]);
        }
        qemu_irq_raise(s->dmp_irq_surf);
    }

    if (s->dmp_pending) {
        timer_mod_ns(s->dmp_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 100000);
    }
}

static uint64_t pvc02v_dmp_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t idx = offset >> 2;
    uint32_t shift = (offset & 3) * 8;
    uint32_t v;

    if (idx >= ARRAY_SIZE(s->dmp_regs)) {
        return 0;
    }
    v = s->dmp_regs[idx] >> shift;
    if (size < 4) {
        v &= (1u << (size * 8)) - 1u;
    }
    if (s->dmp_access_trace) {
        static int cnt;
        if (++cnt <= 100) {
            CPUState *cs = current_cpu;
            fprintf(stderr, "[dmpacc] R off=%04x v=%08x pc=%08x\n",
                    (unsigned)offset, v,
                    cs ? (uint32_t)ARM_CPU(cs)->env.regs[15] : 0);
        }
    }
    return v;
}

static void pvc02v_dmp_write(void *opaque, hwaddr offset,
                             uint64_t value, unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t idx = offset >> 2;
    uint32_t shift = (offset & 3) * 8;
    uint32_t mask = (size >= 4) ? 0xffffffffu : (((1u << (size * 8)) - 1u) << shift);
    uint32_t val;

    if (idx >= ARRAY_SIZE(s->dmp_regs)) {
        return;
    }
    val = (s->dmp_regs[idx] & ~mask) | (((uint32_t)value << shift) & mask);
    s->dmp_regs[idx] = val;

    if (s->dmp_access_trace) {
        static int cnt;
        if (++cnt <= 100) {
            CPUState *cs = current_cpu;
            fprintf(stderr, "[dmpacc] W off=%04x v=%08x pc=%08x\n",
                    (unsigned)offset, val,
                    cs ? (uint32_t)ARM_CPU(cs)->env.regs[15] : 0);
        }
    }

    if (s->dmp_pc_trace &&
        (offset == 0x10d0 || offset == 0x10e0 || offset == 0x20f0 ||
         offset == 0x0c18 || offset == 0x001c)) {
        CPUState *cs = current_cpu;
        fprintf(stderr, "[dmppc] pc=%08x lr=%08x off=%04x val=%08x\n",
                cs ? (uint32_t)ARM_CPU(cs)->env.regs[15] : 0,
                cs ? (uint32_t)ARM_CPU(cs)->env.regs[14] : 0,
                (unsigned)offset, val);
    }

    /* 镜像进 sysctl RAM，QMP pmemsave 可观察活寄存器值（同 S5） */
    memcpy(memory_region_get_ram_ptr(&s->sysctl) + PVC02V_DMP_RAM_OFF + (idx * 4),
           &val, 4);

    if (offset == 0x10d0 || offset == 0x10e0 || offset == 0x20f0) {
        if (val & 1u) {
            if (!(s->dmp_pending & 1u)) {
                s->dmp_job_count++;
            }
            s->dmp_pending |= 1u;
            timer_mod_ns(s->dmp_timer,
                         qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 100000);
        }
    } else if (offset == 0x1020 && val == 0) {
        s->dmp_regs[0x34 / 4] &= ~0x80000000u;
        qemu_irq_lower(s->dmp_irq_render);
    } else if (offset == 0x0c18) {
        if (val != 0) {
            s->dmp_job_count++;
            s->dmp_pending |= 2u;
            timer_mod_ns(s->dmp_timer,
                         qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 100000);
        } else {
            s->dmp_regs[0x34 / 4] &= ~0x04000000u;
            qemu_irq_lower(s->dmp_irq_blt);
        }
    } else if (offset == 0x001c) {
        if (val != 0) {
            s->dmp_job_count++;
            s->dmp_pending |= 4u;
            timer_mod_ns(s->dmp_timer,
                         qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 100000);
        } else {
            s->dmp_regs[0x34 / 4] &= ~0x40000000u;
            qemu_irq_lower(s->dmp_irq_surf);
        }
    }
}

static const MemoryRegionOps pvc02v_dmp_ops = {
    .read = pvc02v_dmp_read,
    .write = pvc02v_dmp_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* ---- AVIO VD 脉冲（移植自 S5 pvc03v.c L881-949） --------------------------
 * AVIO 时序发生器无 MMIO 模型，VD 事件纯由定时器产生直拉 GIC SPI。
 * LCD 上电序列 / AVIO ChangeVFmt / UI 帧提交都靠这些脉冲推进。
 * 门控 = loader3 IRQ 转发开关 [[0xB000]]&3 ≠ 0（P4 §3.2；GX9 不装 S5 的
 * [0x448] 向量，tick 描述符 0x0617F750 在本机也从未发布）。
 * PVC02V_VD_IRQ=0 关闭。 */
static bool pvc02v_irq_forward_live(void)
{
    uint32_t vec = 0, gate = 0;

    address_space_read(&address_space_memory, 0xB000,
                       MEMTXATTRS_UNSPECIFIED, &vec, 4);
    if (vec == 0 || vec >= 0x100000) {
        return false;
    }
    address_space_read(&address_space_memory, vec,
                       MEMTXATTRS_UNSPECIFIED, &gate, 4);
    return (gate & 3u) != 0;
}

static void pvc02v_vd_irq_lower(void *opaque)
{
    PVC02VState *s = opaque;

    qemu_irq_lower(s->sensor_vd0_irq);
    qemu_irq_lower(s->sensor_vd1_irq);
    qemu_irq_lower(s->vd_start_irq);
    qemu_irq_lower(s->vd_irq_0);
}

static void pvc02v_vd_irq_tick(void *opaque)
{
    PVC02VState *s = opaque;

    if (pvc02v_irq_forward_live()) {
        if ((s->vd_phase & 1u) == 0) {
            if (s->hud_ready_ticks >= 20u) {
                qemu_irq_raise(s->sensor_vd0_irq);
            }
            qemu_irq_raise(s->vd_start_irq);
        } else {
            if (s->hud_ready_ticks >= 20u) {
                qemu_irq_raise(s->sensor_vd1_irq);
            }
            qemu_irq_raise(s->vd_irq_0);
        }
        s->vd_phase++;
        /* When UI task 0xC1 initializes boot-ready mask [0x05EC7090] to
         * 0x0000FF0C (waiting on bit 0 + bit 1), assert ISP/AE-ready bit 1
         * (0x0C -> 0x0E) so that when the firmware's own bit-0 event arrives
         * (0x0E -> 0x0F), 0x041B02EE -> 0x041B03C6 -> 0x0426584E(0) triggers
         * naturally and un-suppresses OSD automatically (no real CMOS/ISP
         * statistics DMA in QEMU).  Disable with PVC02V_ISP_READY=0. */
        if (s->isp_ready_enabled) {
            uint32_t mask = 0;
            uint8_t b0, b1;
            address_space_read(&address_space_memory, 0x05EC7090,
                               MEMTXATTRS_UNSPECIFIED, &mask, 4);
            if ((mask & 0xFFFFu) == 0xFFFFu && s->hud_ready_ticks < 1000u) {
                s->hud_ready_ticks++;
            }
            b0 = (uint8_t)(mask & 0xFFu);
            b1 = (uint8_t)((mask >> 8) & 0xFFu);
            if (b0 == 0x0Cu || b0 == 0x0Du) {
                uint8_t ready = (uint8_t)(b0 | 0x02u);
                address_space_write(&address_space_memory, 0x05EC7090,
                                    MEMTXATTRS_UNSPECIFIED, &ready, 1);
            }
            if (b1 == 0x0Cu || b1 == 0x0Du) {
                uint8_t stop_ready = (uint8_t)(b1 | 0x02u);
                address_space_write(&address_space_memory, 0x05EC7091,
                                    MEMTXATTRS_UNSPECIFIED, &stop_ready, 1);
            }
        }
        if ((((uint8_t *)memory_region_get_ram_ptr(&s->modctl))[0x93080] & 0x20u) != 0) {
            uint16_t usbchg_magic = 0, usbchg_cur = 0;
            uint32_t pm_step = 0;
            address_space_read(&address_space_memory, 0x03F19164,
                               MEMTXATTRS_UNSPECIFIED, &usbchg_magic, 2);
            address_space_read(&address_space_memory, 0x06126F26,
                               MEMTXATTRS_UNSPECIFIED, &usbchg_cur, 2);
            if (usbchg_magic != 0 && usbchg_cur != usbchg_magic) {
                address_space_write(&address_space_memory, 0x06126F26,
                                    MEMTXATTRS_UNSPECIFIED, &usbchg_magic, 2);
            }
            address_space_read(&address_space_memory, 0x0612B110,
                               MEMTXATTRS_UNSPECIFIED, &pm_step, 4);
            if (pm_step == 0x0000041Cu) {
                s->soft_poweroff_41c_ticks++;
                if (s->soft_poweroff_41c_ticks >= 30u) {
                    uint32_t pending = 0;
                    address_space_read(&address_space_memory, 0x0614CB48,
                                       MEMTXATTRS_UNSPECIFIED, &pending, 4);
                    if ((pending & 0x00000100u) != 0) {
                        uint32_t cleared = pending & ~0x00000100u;
                        address_space_write(&address_space_memory, 0x0614CB48,
                                            MEMTXATTRS_UNSPECIFIED, &cleared, 4);
                    }
                }
            } else {
                s->soft_poweroff_41c_ticks = 0;
            }
            if (pm_step == 0x0000051Cu) {
                uint32_t lcd_off = 0;
                address_space_write(&address_space_memory, 0x05EC6764,
                                    MEMTXATTRS_UNSPECIFIED, &lcd_off, 4);
            }
        }
        pvc02v_capture_tick_acks(s);
        pvc02v_raw_isp_vd_tick(s);
        if (s->dmp_fb_active) {
            uint32_t front_pa = pvc02v_osd_front_pa(s);
            if (front_pa != 0 && front_pa != s->osd_front_pa) {
                s->osd_dirty = true;
            }
        }
        timer_mod_ns(s->vd_irq_lower_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 50000);
        if (s->vd_trace) {
            static int cnt;
            if (++cnt <= 20 || cnt % 100 == 0) {
                fprintf(stderr, "VD_PULSE phase=%u cnt=%d\n",
                        s->vd_phase, cnt);
            }
        }
    }
    /* 16ms 半帧（~31Hz 全帧）：偶数相位=VD start(196)，
     * 奇数相位=VD advance/end(230..233)。 */
    timer_mod(s->vd_irq_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 16);
}

#include "pvc02v_liveview.inc"
#include "pvc02v_raw_isp.inc"
#include "pvc02v_playback.inc"

/* ---- OSD scanout 图形控制台（移植自 S5 pvc03v.c L3581-3688） --------------
 * DMP UI 路径：从 ram_ptr + dmp_fb_pa 逐行读 0xRRGGBBAA，按 alpha 与深色背景
 * 混合输出 RGB。fb 尺寸动态（dmp_fb_w/h），首次出帧时把 surface 换成 fb 尺寸。
 * GX9 OSD Plane A 物理地址未确证 → 只实现 DMP fb 路径，无 fb 时显示深色占位。
 * 画面来源即 QEMU 窗口/VNC；headless 下用 QMP screendump 导出 PNG。 */
static void pvc02v_osd_refresh(PVC02VState *s)
{
    DisplaySurface *surface;
    uint8_t *dst;
    int stride, w, h, x, y;

    if (!s->osd_con) {
        return;
    }

    if (s->dmp_fb_active && s->ram_ptr && s->dmp_fb_w && s->dmp_fb_h) {
        uint32_t scan_pa = pvc02v_osd_front_pa(s);
        uint32_t view_w = s->dmp_fb_w;
        uint32_t view_h = s->dmp_fb_h;
        bool resized = false;
        int min_y, max_y;

        if ((uint64_t)scan_pa + (uint64_t)s->dmp_fb_w * s->dmp_fb_h * 4ULL > PVC02V_RAM_SIZE) {
            return;
        }
        s->osd_front_pa = scan_pa;
        if (s->lcd_crop && s->dmp_fb_w == 1280 && s->dmp_fb_h == 720) {
            view_w = 864;
            view_h = 480;
        }
        surface = qemu_console_surface(s->osd_con);
        if (!surface ||
            surface_width(surface) != (int)view_w ||
            surface_height(surface) != (int)view_h) {
            DisplaySurface *ns =
                qemu_create_displaysurface(view_w, view_h);
            dpy_gfx_replace_surface(s->osd_con, ns);
            s->dmp_surface_resized = true;
            resized = true;
            surface = qemu_console_surface(s->osd_con);
        }
        if (!surface) {
            return;
        }
        dst = surface_data(surface);
        stride = surface_stride(surface);
        w = MIN(surface_width(surface), (int)view_w);
        h = MIN(surface_height(surface), (int)view_h);
        {
            bool blink = (s->lv_shutter_blink_until_ns > 0 &&
                          qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) < s->lv_shutter_blink_until_ns);
            bool pb_en = !blink && s->pb_fb != NULL &&
                         pvc02v_playback_render_plane(s, s->pb_fb, PVC02V_LV_W, PVC02V_LV_H);
            bool lv_en = !blink && !pb_en && pvc02v_lv_visible(s) && s->lv_fb != NULL;
            const uint32_t *bg_fb = pb_en ? s->pb_fb : (lv_en ? s->lv_fb : NULL);
            const uint8_t *pa_buf = NULL;
            uint32_t pa_w = 0, pa_h = 0, pa_stride = 0;
            const uint32_t *pa_clut = NULL;
            bool nova_active = (pvc02v_nova_osd_pa(s) != 0u);
            uint32_t hud_pa = (!blink && !nova_active && !pb_en && w == PVC02V_LV_W && h == PVC02V_LV_H)
                ? pvc02v_nova_hud_pa(s, NULL) : 0u;
            bool pa_en = !blink && !nova_active &&
                         pvc02v_osd_plane_a_get(s, &pa_buf, &pa_w, &pa_h, &pa_stride, &pa_clut);
            uint8_t night_luma = 0u;
            uint8_t night_lv = pvc02v_nova_night_get(s, &night_luma);
            uint32_t night_scale = night_lv ? (72u + (uint32_t)night_lv * 36u) : 256u;
            static const uint16_t nd_dim_scale[4] = { 256u, 136u, 100u, 73u };
            uint8_t nd_dim = (lv_en && !nova_active && !night_lv) ? pvc02v_nova_nd_lv_dim_get(s) : 0u;
            uint32_t lv_nd_scale = nd_dim_scale[nd_dim];
            bool lv_1to1 = (w == PVC02V_LV_W && h == PVC02V_LV_H);
            min_y = h;
            max_y = -1;
            for (y = 0; y < h; y++) {
                const uint32_t *src = (const uint32_t *)(s->ram_ptr + scan_pa) +
                                      (size_t)y * s->dmp_fb_w;
                const uint32_t *lv_row = bg_fb
                    ? (bg_fb + (size_t)(lv_1to1 ? y : (y * PVC02V_LV_H) / h) * PVC02V_LV_W)
                    : NULL;
                const uint8_t *pa_row = pa_en
                    ? (pa_buf + (size_t)((y * (int)pa_h) / h) * pa_stride)
                    : NULL;
                const uint32_t *hud_row = hud_pa
                    ? ((const uint32_t *)(s->ram_ptr + hud_pa) + (size_t)y * PVC02V_LV_W)
                    : NULL;
                uint32_t *line = (uint32_t *)(dst + y * stride);
                bool row_changed = false;

                for (x = 0; x < w; x++) {
                    uint32_t px = src[x];
                    uint8_t a = px & 0xffu;
                    uint32_t out;
                    if (a == 255) {
                        out = px >> 8;
                    } else {
                        uint32_t bg = lv_row
                            ? lv_row[lv_1to1 ? x : (x * PVC02V_LV_W) / w]
                            : 0x0016191Eu;
                        if (lv_en && lv_nd_scale < 256u) {
                            uint32_t lr = (((bg >> 16) & 0xffu) * lv_nd_scale + 128u) >> 8;
                            uint32_t lg = (((bg >> 8)  & 0xffu) * lv_nd_scale + 128u) >> 8;
                            uint32_t lb = ((bg         & 0xffu) * lv_nd_scale + 128u) >> 8;
                            bg = (lr << 16) | (lg << 8) | lb;
                        }
                        if (lv_en && s->raw_zebra_mode != 0u && s->raw_zebra_thresh > 0u) {
                            uint32_t lr = (bg >> 16) & 0xffu;
                            uint32_t lg = (bg >> 8) & 0xffu;
                            uint32_t lb = bg & 0xffu;
                            uint32_t y_full = (77u * lr + 150u * lg + 29u * lb) >> 8;
                            uint32_t y_std = (y_full * 219u) / 255u + 16u;
                            if (y_std >= s->raw_zebra_thresh) {
                                if (s->raw_zebra_mode == 1u) {
                                    bg = ((((uint32_t)x + (uint32_t)y + s->raw_zebra_phase) >> 2) & 1u)
                                        ? 0x00181818u : 0x00F0F0F0u;
                                } else if (s->raw_zebra_mode == 2u && (s->raw_zebra_phase & 1u)) {
                                    bg = 0x00101010u;
                                }
                            }
                        }
                        if (pa_row) {
                            uint8_t pidx = pa_row[(x * (int)pa_w) / w];
                            uint32_t cpx = pa_clut[pidx];
                            uint32_t ca = cpx >> 24;
                            if (ca == 255u) {
                                bg = cpx & 0x00FFFFFFu;
                            } else if (ca > 0u) {
                                uint32_t cr = (cpx >> 16) & 0xffu;
                                uint32_t cg = (cpx >> 8) & 0xffu;
                                uint32_t cb = cpx & 0xffu;
                                uint32_t br = (bg >> 16) & 0xffu;
                                uint32_t bg_g = (bg >> 8) & 0xffu;
                                uint32_t bb = bg & 0xffu;
                                uint32_t cinv = 255u - ca;
                                cr = ((cr * ca + br * cinv + 128u) * 257u) >> 16;
                                cg = ((cg * ca + bg_g * cinv + 128u) * 257u) >> 16;
                                cb = ((cb * ca + bb * cinv + 128u) * 257u) >> 16;
                                bg = (cr << 16) | (cg << 8) | cb;
                            }
                        }
                        if (a == 0) {
                            out = bg;
                        } else {
                            uint32_t r = (px >> 24) & 0xffu;
                            uint32_t g = (px >> 16) & 0xffu;
                            uint32_t b = (px >> 8) & 0xffu;
                            uint32_t br = (bg >> 16) & 0xffu;
                            uint32_t bg_g = (bg >> 8) & 0xffu;
                            uint32_t bb = bg & 0xffu;
                            uint32_t inv = 255u - a;
                            r = ((r * a + br * inv + 128u) * 257u) >> 16;
                            g = ((g * a + bg_g * inv + 128u) * 257u) >> 16;
                            b = ((b * a + bb * inv + 128u) * 257u) >> 16;
                            out = (r << 16) | (g << 8) | b;
                        }
                    }
                    if (hud_row) {
                        uint32_t hpx = hud_row[x];
                        uint32_t ha = hpx & 0xffu;
                        if (ha == 255u) {
                            out = hpx >> 8;
                        } else if (ha > 0u) {
                            uint32_t hr = (hpx >> 24) & 0xffu;
                            uint32_t hg = (hpx >> 16) & 0xffu;
                            uint32_t hb = (hpx >> 8) & 0xffu;
                            uint32_t br = (out >> 16) & 0xffu;
                            uint32_t bg_g = (out >> 8) & 0xffu;
                            uint32_t bb = out & 0xffu;
                            uint32_t hinv = 255u - ha;
                            hr = ((hr * ha + br * hinv + 128u) * 257u) >> 16;
                            hg = ((hg * ha + bg_g * hinv + 128u) * 257u) >> 16;
                            hb = ((hb * ha + bb * hinv + 128u) * 257u) >> 16;
                            out = (hr << 16) | (hg << 8) | hb;
                        }
                    }
                    if (night_lv) {
                        uint32_t nr = (out >> 16) & 0xffu;
                        if (night_luma) {
                            uint32_t ng = (out >> 8) & 0xffu;
                            uint32_t nb_ = out & 0xffu;
                            nr = (77u * nr + 150u * ng + 29u * nb_) >> 8;
                        }
                        nr = (nr * night_scale) >> 8;
                        if (nr > 255u) { nr = 255u; }
                        out = nr << 16;
                    }
                    if (line[x] != out) {
                        line[x] = out;
                        row_changed = true;
                    }
                }
                if (row_changed) {
                    if (y < min_y) {
                        min_y = y;
                    }
                    max_y = y;
                }
            }
        }
        if (resized) {
            dpy_gfx_update(s->osd_con, 0, 0, w, h);
        } else if (max_y >= min_y) {
            dpy_gfx_update(s->osd_con, 0, min_y, w, max_y - min_y + 1);
        }
        return;
    }

    if (s->osd_placeholder_drawn) {
        return;
    }
    /* 无 fb：深色占位（区分"还没渲染"）。 */
    surface = qemu_console_surface(s->osd_con);
    if (!surface) {
        return;
    }
    dst = surface_data(surface);
    stride = surface_stride(surface);
    w = surface_width(surface);
    h = surface_height(surface);
    for (y = 0; y < h; y++) {
        uint32_t *line = (uint32_t *)(dst + y * stride);
        for (x = 0; x < w; x++) {
            line[x] = (22u << 16) | (25u << 8) | 30u;
        }
    }
    s->osd_placeholder_drawn = true;
    dpy_gfx_update(s->osd_con, 0, 0, w, h);
}

static void pvc02v_gfx_invalidate(void *opaque)
{
    PVC02VState *s = opaque;
    s->osd_dirty = true;
    s->osd_placeholder_drawn = false;
}

static void pvc02v_gfx_update(void *opaque)
{
    PVC02VState *s = opaque;
    if (s->dmp_fb_active) {
        uint32_t front_pa = pvc02v_osd_front_pa(s);
        if (front_pa != 0 && front_pa != s->osd_front_pa) {
            s->osd_dirty = true;
        }
    }
    pvc02v_playback_check_dirty(s);
    if (s->dmp_fb_active) {
        uint32_t pa_sig = pvc02v_osd_plane_a_sig(s);
        if (pa_sig != s->osd_plane_a_hash) {
            s->osd_plane_a_hash = pa_sig;
            s->osd_dirty = true;
        }
        uint32_t hud_seq = 0;
        pvc02v_nova_hud_pa(s, &hud_seq);
        uint8_t nl = 0;
        uint32_t nm = pvc02v_nova_night_get(s, &nl);
        uint32_t nd = pvc02v_nova_nd_lv_dim_get(s);
        uint32_t combined_seq = hud_seq ^ ((nm << 28) | ((uint32_t)nl << 27) | (nd << 24));
        if (combined_seq != s->nova_hud_last_seq) {
            s->nova_hud_last_seq = combined_seq;
            s->osd_dirty = true;
        }
    }
    if (!s->osd_dirty) {
        return;
    }
    s->osd_dirty = false;
    pvc02v_osd_refresh(s);
}

static const GraphicHwOps pvc02v_gfx_ops = {
    .invalidate = pvc02v_gfx_invalidate,
    .gfx_update = pvc02v_gfx_update,
};

static void pvc02v_key_note_scan(PVC02VState *s, uint32_t bit);

/* Hardware ADC blocks (0x7F030000/1000/2000, 12/7/4 channels).
 * Resistor-ladder keys/dials/battery: data at +0x14+4*ch.
 *   block0 ch0      = battery (0x380 = full 4 bars)
 *   block0 ch6/ch5  = Mode Dial (bank A/B, 0x041B5080)
 *   block0 ch8..11  = 19-detent Exposure Comp Dial (0x041B6020 / 0x05ECB160)
 *   block1 ch0      = 0x200 (neutral)
 *   block1 ch1      = 3-position Focus Mode lever (0x041B5FB8)
 *   block1 ch3/4/5  = Physical button resistor ladders (0x041B57A2/E2/830) */
static uint64_t pvc02v_adc_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VAdcCtx *a = opaque;
    PVC02VState *s = a->s;

    if (offset >= 0x14 && offset <= 0x40 && ((offset - 0x14) & 3) == 0) {
        int ch = (offset - 0x14) / 4;

        /* 默认启用 GX9 拨盘/曝光/对焦/按键 ADC 映射（默认 P 档 + 0 EV）。
         * 仅在 PVC02V_DIAL=0 时回退至旧版 0x3FF 悬空行为（触发 Mode dial 提示）。 */
        if (!s->dial_enabled) {
            if (a->block == 0 && ch == 0) {
                return 0x380;
            }
            if (a->block == 1 && ch == 0) {
                return 0x200;
            }
            return 0x3FF;
        }

        if (a->block == 0) {
            if (ch == 0) {
                return 0x380;
            }
            if (ch == 6) {
                static const uint16_t mode_a_adc[5] = { 755, 593, 414, 179, 0 };
                if (s->mode_dial >= 0 && s->mode_dial <= 4) {
                    return mode_a_adc[s->mode_dial];
                }
                return 0x3FF;
            }
            if (ch == 5) {
                static const uint16_t mode_b_adc[5] = { 0, 179, 414, 593, 755 };
                if (s->mode_dial >= 5 && s->mode_dial <= 9) {
                    return mode_b_adc[s->mode_dial - 5];
                }
                return 0x3FF;
            }
            if (ch >= 8 && ch <= 11) {
                static const uint16_t exp_slot_adc[5] = { 0, 184, 417, 615, 805 };
                if (s->exp_dial >= 0 && s->exp_dial <= 18) {
                    int pos = 18 - s->exp_dial;
                    if (ch == 8 + (pos / 5)) {
                        return exp_slot_adc[pos % 5];
                    }
                }
                return 0x3FF;
            }
        } else if (a->block == 1) {
            if (ch == 0) {
                return 0x200;
            }
            if (ch == 1) {
                if (s->focus_mode == 0) {
                    return 0;
                }
                if (s->focus_mode == 2) {
                    return 0x200;
                }
                return 0x3FF;
            }
            if (ch == 3) {
                if (s->key_state & 0x00000040u) {
                    pvc02v_key_note_scan(s, 0x00000040u);
                    return 0;    /* PLAY (P) */
                }
                if (s->key_state & 0x00000020u) {
                    pvc02v_key_note_scan(s, 0x00000020u);
                    return 184;  /* MENU/SET (M / Enter) */
                }
                if (s->key_state & 0x00004000u) {
                    pvc02v_key_note_scan(s, 0x00004000u);
                    return 387;  /* Q.MENU (Q / Esc) */
                }
                return 0x3FF;
            }
            if (ch == 4) {
                if (s->key_state & 0x00080000u) {
                    pvc02v_key_note_scan(s, 0x00080000u);
                    return 0;    /* Fn1 / LVF (I) */
                }
                if (s->key_state & 0x00000080u) {
                    pvc02v_key_note_scan(s, 0x00000080u);
                    return 184;  /* DISP (D) */
                }
                if (s->key_state & 0x00000400u) {
                    pvc02v_key_note_scan(s, 0x00000400u);
                    return 387;  /* MOVIE REC (R / Tab) */
                }
                if (s->key_state & 0x00000004u) {
                    pvc02v_key_note_scan(s, 0x00000004u);
                    return 602;  /* Fn (F / F4) */
                }
                return 0x3FF;
            }
            if (ch == 5) {
                if (s->key_state & 0x00000010u) {
                    pvc02v_key_note_scan(s, 0x00000010u);
                    return 0;    /* D-pad RIGHT (WB) */
                }
                if (s->key_state & 0x00000008u) {
                    pvc02v_key_note_scan(s, 0x00000008u);
                    return 184;  /* D-pad UP (ISO) */
                }
                if (s->key_state & 0x00000002u) {
                    pvc02v_key_note_scan(s, 0x00000002u);
                    return 387;  /* D-pad LEFT (AF Mode) */
                }
                if (s->key_state & 0x00000001u) {
                    pvc02v_key_note_scan(s, 0x00000001u);
                    return 602;  /* D-pad DOWN (Drive Mode) */
                }
                return 0x3FF;
            }
        }
        return 0x3FF;
    }
    return 0;
}

static void pvc02v_adc_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    /* Conversion trigger/scan-mask writes ignored: reads return idle/active
     * values and base+0 is never busy, so the poll completes immediately. */
}

static const MemoryRegionOps pvc02v_adc_ops = {
    .read = pvc02v_adc_read,
    .write = pvc02v_adc_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* GPIO 0x7F084000 overlay (0x041B58A6):
 *   +0x20 bit3 (active-HIGH) = S1 SHUTTER_HALF (A / Backspace / Space)
 *   +0x40 bit4 (active-LOW)  = S2 SHUTTER_FULL (Space) */
static uint64_t pvc02v_gpio84_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *base = memory_region_get_ram_ptr(&s->modctl) + 0x84000;
    hwaddr word_off = offset & ~3ULL;
    uint32_t v = 0;

    if (word_off + 4 <= 0x100) {
        memcpy(&v, base + word_off, 4);
    }
    if (word_off == 0x20) {
        if (s->key_state & (0x00000100u | 0x00000200u | 0x00000800u)) {
            if (s->key_state & 0x00000100u) {
                pvc02v_key_note_scan(s, 0x00000100u);
            }
            if (s->key_state & 0x00000200u) {
                pvc02v_key_note_scan(s, 0x00000200u);
            }
            v |= (1u << 3);
        } else {
            v &= ~(1u << 3);
        }
    } else if (word_off == 0x40) {
        if (s->key_state & 0x00000800u) {
            pvc02v_key_note_scan(s, 0x00000800u);
            v &= ~(1u << 4);
        } else {
            v |= (1u << 4);
        }
    }
    v >>= (offset & 3u) * 8;
    if (size < 4) {
        v &= (1u << (size * 8)) - 1u;
    }
    return v;
}

static void pvc02v_gpio84_write(void *opaque, hwaddr offset, uint64_t value,
                                unsigned size)
{
    PVC02VState *s = opaque;
    uint8_t *base = memory_region_get_ram_ptr(&s->modctl) + 0x84000;
    if (offset + size <= 0x100) {
        memcpy(base + offset, &value, size);
    }
}

static const MemoryRegionOps pvc02v_gpio84_ops = {
    .read = pvc02v_gpio84_read,
    .write = pvc02v_gpio84_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

static const char *const pvc02v_mode_names[10] = {
    "iA", "P", "A", "S", "M", "CreativeControl", "SCN", "Panorama", "C", "Movie"
};

static uint32_t pvc02v_key_bit(QKeyCode qcode)
{
    switch (qcode) {
    case Q_KEY_CODE_UP:         return 0x00000008u; /* KEY_UP */
    case Q_KEY_CODE_DOWN:       return 0x00000001u; /* KEY_DOWN */
    case Q_KEY_CODE_LEFT:       return 0x00000002u; /* KEY_LEFT */
    case Q_KEY_CODE_RIGHT:      return 0x00000010u; /* KEY_RIGHT */
    case Q_KEY_CODE_RET:
    case Q_KEY_CODE_KP_ENTER:
    case Q_KEY_CODE_M:          return 0x00000020u; /* KEY_CENTER (MENU/SET) */
    case Q_KEY_CODE_P:          return 0x00000040u; /* KEY_PLAY */
    case Q_KEY_CODE_D:          return 0x00000080u; /* KEY_DISPLAY */
    case Q_KEY_CODE_BACKSPACE:
    case Q_KEY_CODE_DELETE:     return 0x00000100u; /* KEY_DELETE / BACK */
    case Q_KEY_CODE_A:          return 0x00000200u; /* KEY_SHUTTER_HALF */
    case Q_KEY_CODE_TAB:
    case Q_KEY_CODE_R:
    case Q_KEY_CODE_G:          return 0x00000400u; /* KEY_AF_AE_LOCK / MOVIE */
    case Q_KEY_CODE_SPC:        return 0x00000800u; /* KEY_SHUTTER_FULL */
    case Q_KEY_CODE_E:          return 0x00001000u; /* KEY_EXPOSE */
    case Q_KEY_CODE_Q:
    case Q_KEY_CODE_ESC:        return 0x00004000u; /* KEY_Q_MENU */
    case Q_KEY_CODE_F:
    case Q_KEY_CODE_F4:         return 0x00000004u; /* Fn */
    case Q_KEY_CODE_I:          return 0x00080000u; /* Fn1 / LVF */
    default:                    return 0;
    }
}

/* Read-count-aware key latch: keeps quick host taps held until the firmware
 * key scanner observes at least 3 distinct samples (>= 8 ms virtual time
 * apart), then releases 5 ms later (500 ms safety ceiling). */
#define PVC02V_KEY_MIN_SCANS    3u
#define PVC02V_KEY_SCAN_GAP_NS  (8LL * SCALE_MS)
#define PVC02V_KEY_TAIL_NS      (5LL * SCALE_MS)
#define PVC02V_KEY_MAX_HOLD_NS  (500LL * SCALE_MS)

#define PVC02V_LADDER_CH3 (0x00000040u | 0x00000020u | 0x00004000u)
#define PVC02V_LADDER_CH4 (0x00080000u | 0x00000080u | 0x00000400u | 0x00000004u)
#define PVC02V_LADDER_CH5 (0x00000002u | 0x00000008u | 0x00000010u | 0x00000001u)

static void pvc02v_key_reschedule_timer(PVC02VState *s)
{
    int64_t next_ns = INT64_MAX;
    uint32_t mask = s->key_latched_state;
    while (mask) {
        int idx = ctz32(mask);
        mask &= mask - 1u;
        if (s->key_release_ns[idx] < next_ns) {
            next_ns = s->key_release_ns[idx];
        }
    }
    if (!s->key_hold_timer) {
        return;
    }
    if (next_ns != INT64_MAX) {
        timer_mod_ns(s->key_hold_timer, next_ns);
    } else {
        timer_del(s->key_hold_timer);
    }
}

static void pvc02v_key_note_scan(PVC02VState *s, uint32_t bit)
{
    int idx;
    int64_t now;

    if (!(s->key_latched_state & bit)) {
        return;
    }
    /* Let pvc02v_shutter_stage_tick own S1/S2 hold duration during 2-stage shutter. */
    if (s->shutter_stage != 0 &&
        (bit == 0x00000200u || bit == 0x00000800u)) {
        return;
    }
    idx = ctz32(bit);
    now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (s->key_scan_cnt[idx] == 0 ||
        (now - s->key_last_scan_ns[idx]) >= PVC02V_KEY_SCAN_GAP_NS) {
        s->key_last_scan_ns[idx] = now;
        if (s->key_scan_cnt[idx] < 255) {
            s->key_scan_cnt[idx]++;
        }
        if (s->key_scan_cnt[idx] >= PVC02V_KEY_MIN_SCANS) {
            if (!(s->key_phys_state & bit)) {
                int64_t rel = now + PVC02V_KEY_TAIL_NS;
                if (rel < s->key_release_ns[idx]) {
                    s->key_release_ns[idx] = rel;
                    pvc02v_key_reschedule_timer(s);
                }
            } else {
                s->key_release_ns[idx] = now;
            }
        }
    }
}

static void pvc02v_key_hold_tick(void *opaque)
{
    PVC02VState *s = opaque;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint32_t mask = s->key_latched_state;
    while (mask) {
        int idx = ctz32(mask);
        mask &= mask - 1u;
        if (now >= s->key_release_ns[idx]) {
            s->key_latched_state &= ~(1u << idx);
        }
    }
    s->key_state = s->key_phys_state | s->key_latched_state;
    if (s->key_trace) {
        fprintf(stderr, "[key] hold_tick state=0x%08x\n", s->key_state);
    }
    pvc02v_key_reschedule_timer(s);
}

static void pvc02v_nvram_save(PVC02VState *s);
#include "pvc02v_capture.inc"

static void pvc02v_key_event(DeviceState *dev, QemuConsole *src, InputEvent *evt)
{
    PVC02VState *s = g_pvc02v_kbd_state;
    QKeyCode q;
    bool down;
    uint32_t bit;

    if (evt->type != INPUT_EVENT_KIND_KEY) {
        return;
    }
    q = qemu_input_key_value_to_qcode(evt->u.key.data->key);
    down = evt->u.key.data->down;
    bit = pvc02v_key_bit(q);
    if (bit) {
        if (bit == 0x00000800u && s->ram_ptr &&
            pvc02v_pb_ram_rd32(s->ram_ptr, 0x05EC7098u) == 1u) {
            if (down) {
                if (!s->shutter_spc_down && s->shutter_stage == 0) {
                    s->shutter_spc_down = true;
                    pvc02v_shutter_full_press(s);
                }
            } else {
                s->shutter_spc_down = false;
            }
            return;
        }
        int idx = ctz32(bit);
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        if (down) {
            uint32_t ladder = 0;
            /* Ignore host OS auto-repeat while key is already held down. */
            if (s->key_phys_state & bit) {
                return;
            }
            /* Release any stale latched sibling on the same ADC ladder so
             * rapid alternate taps (e.g. Down -> Up, M -> Q) never collide. */
            if (bit & PVC02V_LADDER_CH3) {
                ladder = PVC02V_LADDER_CH3;
            } else if (bit & PVC02V_LADDER_CH4) {
                ladder = PVC02V_LADDER_CH4;
            } else if (bit & PVC02V_LADDER_CH5) {
                ladder = PVC02V_LADDER_CH5;
            }
            if (ladder) {
                s->key_latched_state &= ~(ladder & ~bit & ~s->key_phys_state);
            }
            s->key_phys_state |= bit;
            s->key_latched_state |= bit;
            s->key_scan_cnt[idx] = 0;
            s->key_last_scan_ns[idx] = 0;
            s->key_release_ns[idx] = now + PVC02V_KEY_MAX_HOLD_NS;
            pvc02v_key_reschedule_timer(s);
        } else {
            s->key_phys_state &= ~bit;
            if (s->key_scan_cnt[idx] >= PVC02V_KEY_MIN_SCANS ||
                now >= s->key_release_ns[idx]) {
                s->key_latched_state &= ~bit;
                pvc02v_key_reschedule_timer(s);
            }
        }
        s->key_state = s->key_phys_state | s->key_latched_state;
        if (s->key_trace) {
            fprintf(stderr, "[key] qcode=%d %s state=0x%08x\n",
                    (int)q, down ? "DOWN" : "UP", s->key_state);
        }
        return;
    }
    if (!down) {
        return;
    }
    if (q == Q_KEY_CODE_COMMA) {
        pvc02v_dial_enqueue(s, 0, -1);
        return;
    } else if (q == Q_KEY_CODE_DOT) {
        pvc02v_dial_enqueue(s, 0, +1);
        return;
    } else if (q == Q_KEY_CODE_SEMICOLON) {
        pvc02v_dial_enqueue(s, -1, 0);
        return;
    } else if (q == Q_KEY_CODE_APOSTROPHE) {
        pvc02v_dial_enqueue(s, +1, 0);
        return;
    } else if (q == Q_KEY_CODE_O || q == Q_KEY_CODE_F12) {
        pvc02v_trigger_soft_poweroff(s);
        return;
    }
    if (q >= Q_KEY_CODE_1 && q <= Q_KEY_CODE_9) {
        s->mode_dial = (int)(q - Q_KEY_CODE_1);
    } else if (q == Q_KEY_CODE_0) {
        s->mode_dial = 9;
    } else if (q == Q_KEY_CODE_BRACKET_LEFT) {
        s->mode_dial = (s->mode_dial <= 0) ? 9 : (s->mode_dial - 1);
    } else if (q == Q_KEY_CODE_BRACKET_RIGHT) {
        s->mode_dial = (s->mode_dial < 0 || s->mode_dial >= 9) ? 0 : (s->mode_dial + 1);
    } else if (q == Q_KEY_CODE_MINUS) {
        if (s->exp_dial > 0) {
            s->exp_dial--;
        } else if (s->exp_dial < 0) {
            s->exp_dial = 9;
        }
    } else if (q == Q_KEY_CODE_EQUAL) {
        if (s->exp_dial < 0) {
            s->exp_dial = 9;
        } else if (s->exp_dial < 18) {
            s->exp_dial++;
        }
    } else if (q == Q_KEY_CODE_L) {
        s->focus_mode = (s->focus_mode + 1) % 3;
    } else if (q == Q_KEY_CODE_W) {
        s->nd_scene_motion = !s->nd_scene_motion;
        s->nd_stack_valid = false;
        fprintf(stderr, "[pvc02v] Simulated ND flowing-water scene: %s\n",
                s->nd_scene_motion ? "ON" : "OFF");
        pvc02v_raw_isp_tick(s, true);
        s->osd_dirty = true;
        return;
    } else {
        return;
    }
    fprintf(stderr, "[dial] mode=%d(%s) exp=%d focus=%d\n",
            s->mode_dial,
            (s->mode_dial >= 0 && s->mode_dial < 10) ? pvc02v_mode_names[s->mode_dial] : "invalid",
            s->exp_dial, s->focus_mode);
    pvc02v_lv_update_exposure(s, false);
    pvc02v_raw_isp_tick(s, true);
    s->osd_dirty = true;
    pvc02v_nvram_save(s);
}

static const QemuInputHandler pvc02v_kbd_handler = {
    .name  = "pvc02v-keys",
    .mask  = INPUT_EVENT_MASK_KEY,
    .event = pvc02v_key_event,
};

/* PVCPF UART at 0x7F052000 (RTOS console).  sub_42951F4 reads the data port
 * (+0x00) and polls status (+0x18) bit4 for RX-ready; RAM backing reads 0 and
 * spins.  Report RX-ready with a benign byte so the console probe proceeds.
 * Control (+0x30) and config regs are RAM-backed. */
static uint64_t pvc02v_pvcpf_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    unsigned ch = (unsigned)((offset >> 12) & 0x7ULL);
    hwaddr reg = offset & 0xFFFULL;
    uint32_t v = 0;
    unsigned i;
    /* Core-3 Linux console UART3 @ 0x7F053000 (standard ARM PL011 AMBA PrimeCell) */
    if (ch == 3u) {
        static const uint8_t pl011_id[8] = {
            0x11, 0x10, 0x04, 0x00, 0x0d, 0xf0, 0x05, 0xb1
        };
        if (reg >= 0xFE0 && reg <= 0xFFC) {
            return pl011_id[(reg - 0xFE0) >> 2];
        }
        if ((reg & ~3u) == 0x18) {
            return 0x90; /* UARTFR: TXFE (0x80) | RXFE (0x10) */
        }
        if ((reg & ~3u) == 0x00) {
            return 0;
        }
    }
    if ((reg & ~3u) == 0x18) {
        return 0x10;            /* bit4 = RX ready (RTOS PVCPF @ 0x7F052000) */
    }
    if ((reg & ~3u) == 0x00) {
        return 0;               /* RX data: benign null byte */
    }
    for (i = 0; i < size && (offset + i) < sizeof(s->pvcpf_regs); i++) {
        v |= (uint32_t)s->pvcpf_regs[offset + i] << (8 * i);
    }
    return v;
}

static void pvc02v_pvcpf_write(void *opaque, hwaddr offset, uint64_t value,
                               unsigned size)
{
    PVC02VState *s = opaque;
    unsigned ch = (unsigned)((offset >> 12) & 0x7ULL);
    hwaddr reg = offset & 0xFFFULL;
    unsigned i;
    if (ch == 3u && (reg & ~3u) == 0x00) {
        char c = (char)(value & 0xff);
        if (getenv("PVC02V_CORE3_LOG")) {
            if (c == '\n' || s->core3_uart_pos >= sizeof(s->core3_uart_line) - 1) {
                s->core3_uart_line[s->core3_uart_pos] = '\0';
                if (s->core3_uart_pos > 0) {
                    fprintf(stderr, "[CORE3] %s\n", s->core3_uart_line);
                }
                s->core3_uart_pos = 0;
            } else if (c != '\r' && (uint8_t)c >= 0x20) {
                s->core3_uart_line[s->core3_uart_pos++] = c;
            }
        }
    }
    if ((reg & ~3u) == 0x00 && getenv("PVC02V_UART_TRACE")) {
        fprintf(stderr, "PVCPF_TX(ch=%u) %02x\n", ch, (unsigned)(value & 0xff));
    }
    for (i = 0; i < size && (offset + i) < sizeof(s->pvcpf_regs); i++) {
        s->pvcpf_regs[offset + i] = (value >> (8 * i)) & 0xff;
    }
}

static const MemoryRegionOps pvc02v_pvcpf_ops = {
    .read = pvc02v_pvcpf_read,
    .write = pvc02v_pvcpf_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* DDR PHY register file at 0x7C3C0000 (two channels 0x7C3C0000/0x7C3D0000).
 * The factory writes PHY calibration words, then polls bit2 of offset 0x40
 * (and bit3 of 0x170, S5-compatible) for "training complete".  Report the
 * ready bits so the poll loops exit. */
static uint64_t pvc02v_ddr_phy_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t v = 0;
    if (offset < PVC02V_DDR_PHY_SIZE) {
        v = s->ddr_phy_regs[offset >> 2];
    }
    if (offset == 0x40 || offset == 0x10040) {
        v |= 0xFFFFFFFF; /* all PHY phase-done bits ready */
    }
    if (offset == 0x170 || offset == 0x10170) {
        v |= 0x08;   /* bit3 = S5-compatible ready */
    }
    return v;
}

static void pvc02v_ddr_phy_write(void *opaque, hwaddr offset, uint64_t value,
                                 unsigned size)
{
    PVC02VState *s = opaque;
    if (offset < PVC02V_DDR_PHY_SIZE) {
        s->ddr_phy_regs[offset >> 2] = value;
    }
}

static const MemoryRegionOps pvc02v_ddr_phy_ops = {
    .read = pvc02v_ddr_phy_read,
    .write = pvc02v_ddr_phy_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static void pvc02v_ddrstat_write(void *opaque, hwaddr offset, uint64_t value,
                                 unsigned size)
{
}

static const MemoryRegionOps pvc02v_ddrstat_ops = {
    .read = pvc02v_ddrstat_read,
    .write = pvc02v_ddrstat_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

static const MemoryRegionOps pvc02v_hs_ops = {
    .read = pvc02v_hs_read,
    .write = pvc02v_hs_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* PLL/clock lock block at 0x7c03c800: loader3 writes clock config, then
 * polls [0x7c03c836] (halfword) until it reaches the lock value 0x1f70.
 * Report locked so the poll exits. */
static uint64_t pvc02v_clk_read(void *opaque, hwaddr offset, unsigned size)
{
    return 0xffff;
}

static void pvc02v_clk_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
}

static const MemoryRegionOps pvc02v_clk_ops = {
    .read = pvc02v_clk_read,
    .write = pvc02v_clk_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* Sensor serial master at 0x7c03ca00:
 * +0x08 write bit 0 triggers transfer -> sets +0x62 bit 13 (0x2000) TX DONE;
 * +0x4E write bit 13 acknowledges -> clears +0x62 bit 13. */
static uint64_t pvc02v_sensor_spi_read(void *opaque, hwaddr offset,
                                       unsigned size)
{
    PVC02VState *s = opaque;
    unsigned idx = (offset >> 1) & 0x7Fu;
    uint32_t val = s->sensor_spi_regs[idx];
    if (size == 4) {
        val |= ((uint32_t)s->sensor_spi_regs[(idx + 1u) & 0x7Fu]) << 16;
    }
    return val;
}

static void pvc02v_sensor_spi_write16(PVC02VState *s, hwaddr off, uint16_t val)
{
    unsigned idx = (off >> 1) & 0x7Fu;
    s->sensor_spi_regs[idx] = val;
    if (off == 0x08u && (val & 0x0001u)) {
        s->sensor_spi_regs[0x62u >> 1] |= 0x2000u;
    } else if (off == 0x4Eu && (val & 0x2000u)) {
        s->sensor_spi_regs[0x62u >> 1] &= (uint16_t)~0x2000u;
    }
}

static void pvc02v_sensor_spi_write(void *opaque, hwaddr offset, uint64_t value,
                                    unsigned size)
{
    PVC02VState *s = opaque;
    pvc02v_sensor_spi_write16(s, offset, (uint16_t)(value & 0xFFFFu));
    if (size == 4) {
        pvc02v_sensor_spi_write16(s, offset + 2u,
                                  (uint16_t)((value >> 16) & 0xFFFFu));
    }
}

static const MemoryRegionOps pvc02v_sensor_spi_ops = {
    .read = pvc02v_sensor_spi_read,
    .write = pvc02v_sensor_spi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
    .impl = {
        .min_access_size = 2,
        .max_access_size = 4,
    },
};

static uint64_t pvc02v_uart_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    /* minimal PL011-ish window used by the debug console: report a byte
     * available and a fixed RX value so the loader's read loop advances. */
    switch (offset & 0xfff) {
    case 0x0c: {
        /* Alternate "rx ready" so the loader's read loops advance one
         * byte at a time instead of spinning on a permanently-set bit. */
        s->uart_toggle ^= 1;
        return 0x1 | (s->uart_toggle ? 0x6 : 0x0);
    }
    case 0x08: return 0xff;
    default:   return 0;
    }
}

static void pvc02v_uart_write(void *opaque, hwaddr offset, uint64_t value,
                              unsigned size)
{
    if (getenv("PVC02V_UART_TRACE")) {
        fprintf(stderr, "UART %03x <- %02x\n", (unsigned)(offset & 0xfff),
                (unsigned)value);
    }
}

static const MemoryRegionOps pvc02v_uart_ops = {
    .read = pvc02v_uart_read,
    .write = pvc02v_uart_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
};

/* ---- SPI2 PMIC/Retention 控制器（0x7F042000）-----------------------------
 * 固件通过 0x041B6498 -> 0x041B645E -> 0x041EB1B2(dev=2) 读写 0x424..0x42A
 * 4 个保持/PMIC 字节（3 字节 SPI 帧：{addr_hi, addr_lo|1, 0xFF} 读；{..., val} 写）。
 * 冷启动 pmic_regs 全 0，使 uiTSK001 (0x04101348) 与组件加载器 (0x041E7E70)
 * 走正常冷启动拷贝与 event 0x3E=0x7FFFFFFF 路径。 ---- */
static uint8_t pvc02v_to_bcd(int v)
{
    if (v < 0) {
        v = 0;
    } else if (v > 99) {
        v = 99;
    }
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

static int pvc02v_from_bcd(uint8_t b)
{
    return ((b >> 4) & 0x0F) * 10 + (b & 0x0F);
}

static void pvc02v_nvram_save(PVC02VState *s)
{
    PVC02VNvram nv;
    FILE *fp;
    if (!s->nvram_path[0]) {
        return;
    }
    memset(&nv, 0, sizeof(nv));
    nv.magic = PVC02V_NVRAM_MAGIC;
    nv.version = 1;
    nv.mode_dial = s->mode_dial;
    nv.exp_dial = s->exp_dial;
    nv.focus_mode = s->focus_mode;
    nv.pmic_438 = s->pmic_regs[0x438];
    nv.rtc_offset_sec = s->rtc_offset_sec;
    if (s->nvram_last_valid && memcmp(&nv, &s->nvram_last, sizeof(nv)) == 0) {
        return;
    }
    fp = fopen(s->nvram_path, "wb");
    if (fp) {
        fwrite(&nv, sizeof(nv), 1, fp);
        fclose(fp);
        s->nvram_last = nv;
        s->nvram_last_valid = true;
    }
}

static void pvc02v_nvram_load(PVC02VState *s)
{
    PVC02VNvram nv;
    FILE *fp;
    if (!s->nvram_path[0]) {
        return;
    }
    fp = fopen(s->nvram_path, "rb");
    if (!fp) {
        return;
    }
    if (fread(&nv, sizeof(nv), 1, fp) == 1 &&
        nv.magic == PVC02V_NVRAM_MAGIC && nv.version == 1) {
        if (nv.mode_dial >= 0 && nv.mode_dial <= 9) {
            s->mode_dial = nv.mode_dial;
        }
        if (nv.exp_dial >= 0 && nv.exp_dial <= 18) {
            s->exp_dial = nv.exp_dial;
        }
        if (nv.focus_mode >= 0 && nv.focus_mode <= 2) {
            s->focus_mode = nv.focus_mode;
        }
        s->pmic_regs[0x438] = (uint8_t)nv.pmic_438;
        s->rtc_offset_sec = nv.rtc_offset_sec;
        s->nvram_last = nv;
        s->nvram_last_valid = true;
    }
    fclose(fp);
}

static void pvc02v_rtc_sync_regs(PVC02VState *s)
{
    time_t now = time(NULL) + (time_t)s->rtc_offset_sec;
    struct tm tm;
    if (now == s->rtc_last_sync_sec) {
        return;
    }
    s->rtc_last_sync_sec = now;
    localtime_r(&now, &tm);
    s->pmic_regs[0x402] = pvc02v_to_bcd(tm.tm_sec);
    s->pmic_regs[0x404] = pvc02v_to_bcd(tm.tm_min);
    s->pmic_regs[0x406] = pvc02v_to_bcd(tm.tm_hour);
    s->pmic_regs[0x408] = pvc02v_to_bcd(tm.tm_mday);
    s->pmic_regs[0x40A] = pvc02v_to_bcd(tm.tm_mon + 1);
    s->pmic_regs[0x40C] = pvc02v_to_bcd(tm.tm_year >= 100 ? tm.tm_year - 100 : 18);
    s->pmic_regs[0x40E] = 0x00;
    s->pmic_regs[0x410] = 0x01;
    s->pmic_regs[0x438] |= 0x42; /* bit1=clock_set -> skip "Please set the clock" */
    if (s->ram_ptr && pvc02v_ddr_off(0x11518000u) + 0x20u <= PVC02V_RAM_SIZE) {
        uint8_t *io = s->ram_ptr + pvc02v_ddr_off(0x11518000u);
        uint32_t magic = 0x4843544Eu; /* "NTCH" */
        memcpy(io + 0, &magic, 4);
        io[13] = (uint8_t)tm.tm_hour;
        io[14] = (uint8_t)tm.tm_min;
    }
}

static uint64_t pvc02v_spi2_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;

    switch (offset) {
    case 0x04:
        return s->spi2_ctrl;
    case 0x08:
        return (s->spi2_rx_pos < s->spi2_rx_len) ? s->spi2_rx[s->spi2_rx_pos++] : 0;
    case 0x0C:
        return 0x03u | ((s->spi2_rx_pos < s->spi2_rx_len) ? 0x04u : 0u);
    default:
        return 0;
    }
}

static void pvc02v_spi2_write(void *opaque, hwaddr offset, uint64_t value,
                              unsigned size)
{
    PVC02VState *s = opaque;

    switch (offset) {
    case 0x04: {
        uint16_t prev = s->spi2_ctrl;
        s->spi2_ctrl = (uint16_t)value;
        if ((value & 2u) && !(prev & 2u)) {
            s->spi2_tx_pos = 0;
            s->spi2_rx_pos = 0;
            s->spi2_rx_len = 0;
        }
        break;
    }
    case 0x08: {
        uint8_t b = (uint8_t)(value & 0xFFu);
        uint8_t rx = 0;
        if (s->spi2_tx_pos < 8) {
            s->spi2_tx[s->spi2_tx_pos++] = b;
        }
        if (s->spi2_tx_pos == 3) {
            uint16_t cmd = ((uint16_t)s->spi2_tx[0] << 8) | s->spi2_tx[1];
            uint16_t reg = (cmd & ~1u) & 0x0FFFu;
            if (cmd & 1u) {
                if (s->rtc_sync && reg >= 0x402 && reg <= 0x40C) {
                    pvc02v_rtc_sync_regs(s);
                }
                rx = s->pmic_regs[reg];
                if (reg == 0x448) {
                    if (s->key_state & 0x00001000u) {
                        pvc02v_key_note_scan(s, 0x00001000u);
                        rx &= ~0x40u;
                    } else {
                        rx |= 0x40u;
                    }
                } else if (reg == 0x44E) {
                    rx |= 0x10u;
                }
                if (s->spi2_trace) {
                    fprintf(stderr, "SPI2 RD reg=0x%03x -> 0x%02x\n", reg, rx);
                }
            } else {
                s->pmic_regs[reg] = b;
                pvc02v_pmic_check_poweroff(s, reg, b);
                if (reg == 0x410 && b == 0x01 && s->rtc_sync) {
                    /* Firmware committed a new Clock Set value in 0x404..0x40C (BCD). */
                    struct tm tm;
                    time_t host_now = time(NULL);
                    time_t cam_t;
                    memset(&tm, 0, sizeof(tm));
                    tm.tm_year = 100 + pvc02v_from_bcd(s->pmic_regs[0x40C]);
                    tm.tm_mon  = pvc02v_from_bcd(s->pmic_regs[0x40A]) - 1;
                    tm.tm_mday = pvc02v_from_bcd(s->pmic_regs[0x408]);
                    tm.tm_hour = pvc02v_from_bcd(s->pmic_regs[0x406]);
                    tm.tm_min  = pvc02v_from_bcd(s->pmic_regs[0x404]);
                    tm.tm_sec  = 0;
                    tm.tm_isdst = -1;
                    cam_t = mktime(&tm);
                    if (cam_t != (time_t)-1) {
                        s->rtc_offset_sec = (int64_t)(cam_t - host_now);
                        s->rtc_last_sync_sec = 0;
                        pvc02v_nvram_save(s);
                    }
                } else if (reg == 0x438) {
                    pvc02v_nvram_save(s);
                }
                if (s->spi2_trace) {
                    fprintf(stderr, "SPI2 WR reg=0x%03x <- 0x%02x\n", reg, b);
                }
            }
        }
        if (s->spi2_rx_len < 8) {
            s->spi2_rx[s->spi2_rx_len++] = rx;
        }
        break;
    }
    default:
        break;
    }
}

static const MemoryRegionOps pvc02v_spi2_ops = {
    .read = pvc02v_spi2_read,
    .write = pvc02v_spi2_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* ---- HDMI TX 控制器（0x7F009000，覆盖 modctl）-----------------------------
 * uiTSK009 (0x040b4ee8 / 0x040b8842 / 0x040b88b2) 轮询 0x7F009020 bit 0，
 * 置位就绪位避免 CPU0 在 HDMI TX 初始化处死循环。 ---- */
static uint64_t pvc02v_hdmitx_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint64_t val = 0;

    for (unsigned i = 0; i < size; i++) {
        hwaddr idx = offset + i;
        if (idx < sizeof(s->hdmitx_regs)) {
            uint8_t b = s->hdmitx_regs[idx];
            if (idx == 0x20) {
                b |= 0x01u;
            }
            val |= ((uint64_t)b) << (i * 8);
        }
    }
    if (getenv("PVC02V_HDMITX_TRACE")) {
        fprintf(stderr, "HDMITX RD off=0x%02" HWADDR_PRIx " sz=%u -> 0x%" PRIx64 "\n",
                offset, size, val);
    }
    return val;
}

static void pvc02v_hdmitx_write(void *opaque, hwaddr offset, uint64_t value,
                                unsigned size)
{
    PVC02VState *s = opaque;

    if (getenv("PVC02V_HDMITX_TRACE")) {
        fprintf(stderr, "HDMITX WR off=0x%02" HWADDR_PRIx " sz=%u <- 0x%" PRIx64 "\n",
                offset, size, value);
    }
    for (unsigned i = 0; i < size; i++) {
        hwaddr idx = offset + i;
        if (idx < sizeof(s->hdmitx_regs)) {
            s->hdmitx_regs[idx] = (uint8_t)((value >> (i * 8)) & 0xFFu);
        }
    }
}

static const MemoryRegionOps pvc02v_hdmitx_ops = {
    .read = pvc02v_hdmitx_read,
    .write = pvc02v_hdmitx_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

static const MemoryRegionOps pvc02v_nand_ops = {
    .read = pvc02v_nand_read,
    .write = pvc02v_nand_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* SP804 timer IRQ pulse shaper: the RTOS tick ISR (channel 0, INTID 36) does
 * not clear SP804 TimerXIntClr, so a plain level connection yields only one
 * interrupt.  Shape each rising edge into a 1us pulse on the GIC line. */
static void pvc02v_sp804_pulse_lower(void *opaque)
{
    PVC02VTimerPulse *p = opaque;
    qemu_irq_lower(p->out);
}

static void pvc02v_sp804_pulse(void *opaque, int n, int level)
{
    PVC02VTimerPulse *p = opaque;
    static int timer_trace = -1;
    static int timer_hold = -1;
    if (timer_trace < 0) {
        timer_trace = getenv("PVC02V_TIMER_TRACE") != NULL ? 1 : 0;
        timer_hold = getenv("PVC02V_TIMER_HOLD") != NULL ? 1 : 0;
    }
    if (timer_trace) {
        static int cnt;
        if (++cnt <= 20 || cnt % 100 == 0) {
            fprintf(stderr, "SP804_PULSE n=%d level=%d cnt=%d\n", n, level, cnt);
        }
    }
    if (level) {
        if ((n == 0 || n == 4 || n == 6) && !timer_hold) {
            /* Latch SP804 ch0 (INTID 36, RTOS tick), ch4 (INTID 40, M43 lens),
             * and ch6 (INTID 42, sensor power-on sequencer) via 1-byte
             * GICD_ISPENDR1 write so WFI/CPSR.I latency never drops pulses. */
            uint32_t intid = 36u + (uint32_t)n;
            MemTxAttrs attrs = { .secure = 1 };
            if (n != 0) {
                uint32_t isen1 = 0;
                address_space_read(&address_space_memory,
                                   PVC02V_GIC_DIST + 0x104,
                                   attrs, &isen1, 4);
                if ((isen1 & (1u << (intid - 32u))) == 0) {
                    return;
                }
            }
            uint8_t pend = (uint8_t)(1u << (intid & 7u));
            address_space_write(&address_space_memory,
                                PVC02V_GIC_DIST + 0x200 + (intid / 8u),
                                attrs, &pend, 1);
            return;
        }
        qemu_irq_raise(p->out);
        if (!timer_hold) {
            int64_t ns = (n == 6) ? 50 : 1000;
            timer_mod(p->lower, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + ns);
        }
    } else {
        timer_del(p->lower);
        qemu_irq_lower(p->out);
    }
}

/* ---- Panasonic TMIO-SD + Internal DMAC (0x7C300000, INTID 87) -------------
 * Firmware driver Sddr_* (program.bin 0x04276840..0x0428A6A4, descriptor
 * 0x0436C5BC) uses TMIO-SD with bus_shift=2 (64-bit ldrd/strd slots at
 * +0x000..+0x7FF) and Renesas/UniPhier Internal DMAC at +0x800..+0xFFF,
 * backed by QEMU's standard TYPE_SD_CARD (SDBus). */
static void pvc02v_sd_update_irq(PVC02VState *s)
{
    bool pending = false;
    uint32_t i1 = s->sd_info1 & 0x0000FFFFu;
    uint32_t i2 = s->sd_info2 & 0x0000FFFFu;

    if ((i1 & ~s->sd_info1_mask & 0x0000031Du) != 0) {
        pending = true;
    }
    if ((i2 & ~s->sd_info2_mask & 0x0000837Fu) != 0) {
        pending = true;
    }
    if ((s->sd_dm_info1 & ~s->sd_dm_info1_mask) != 0) {
        pending = true;
    }
    if ((s->sd_dm_info2 & ~s->sd_dm_info2_mask) != 0) {
        pending = true;
    }
    if (s->sd_irq) {
        qemu_set_irq(s->sd_irq, pending ? 1 : 0);
    }
}

static void pvc02v_sd_finish_data(PVC02VState *s)
{
    if (s->sd_auto_cmd12) {
        SDRequest stop_req = { .cmd = 12, .arg = 0, .crc = 0 };
        uint8_t stop_resp[16] = { 0 };
        sdbus_do_command(&s->sdbus, &stop_req, stop_resp);
        s->sd_auto_cmd12 = false;
    }
    s->sd_data_rem = 0;
    s->sd_info2 &= ~(0x0100u | 0x0200u); /* clear BRE/BWE */
    s->sd_info1 |= 0x0004u;              /* ACCESS_END */
}

static void pvc02v_sd_run_dma(PVC02VState *s)
{
    uint8_t buf[512];
    uint32_t rem = s->sd_data_rem;
    uint32_t addr = s->sd_dm_addr;
    bool is_read = ((s->sd_dm_mode & 0x00010000u) != 0) || s->sd_data_read;

    if (rem == 0 || !s->sd_present) {
        return;
    }
    if (s->sd_trace) {
        fprintf(stderr, "SD_DMA %s addr=0x%08x len=%u mode=0x%08x\n",
                is_read ? "RD" : "WR", addr, rem, s->sd_dm_mode);
    }
    while (rem > 0) {
        uint32_t chunk = rem > sizeof(buf) ? sizeof(buf) : rem;
        if (is_read) {
            if (s->sd_acmd22_active) {
                uint32_t avail = 4u - s->sd_acmd22_pos;
                if (chunk > avail) {
                    chunk = avail;
                }
                memcpy(buf, s->sd_acmd22_buf + s->sd_acmd22_pos, chunk);
                s->sd_acmd22_pos += chunk;
                if (s->sd_acmd22_pos >= 4u) {
                    s->sd_acmd22_active = false;
                }
            } else {
                sdbus_read_data(&s->sdbus, buf, chunk);
            }
            cpu_physical_memory_write(addr, buf, chunk);
        } else {
            cpu_physical_memory_read(addr, buf, chunk);
            sdbus_write_data(&s->sdbus, buf, chunk);
        }
        addr += chunk;
        rem -= chunk;
    }
    s->sd_dm_addr = addr;
    s->sd_dm_armed = false;
    s->sd_dm_info1 |= is_read ? 0x00020000u : 0x00010000u;
    pvc02v_sd_finish_data(s);
    pvc02v_sd_update_irq(s);
}

static void pvc02v_sd_exec_cmd(PVC02VState *s, uint32_t cmd_reg)
{
    uint8_t cmd = cmd_reg & 0x3Fu;
    bool is_app = (cmd_reg & 0x0040u) != 0;
    bool has_data = (cmd_reg & 0x0800u) != 0;
    bool is_read = (cmd_reg & 0x1000u) != 0;
    bool is_multi = (cmd_reg & 0x2000u) != 0;
    bool no_cmd12 = (cmd_reg & 0x4000u) != 0;
    uint8_t resp[16] = { 0 };
    SDRequest req;
    int rlen = 0;

    if (!s->sd_present) {
        s->sd_info2 |= 0x0040u; /* CMD timeout */
        pvc02v_sd_update_irq(s);
        return;
    }

    if (is_app && s->sd_last_cmd != 55) {
        SDRequest app = { .cmd = 55, .arg = (uint32_t)s->sd_rca << 16, .crc = 0 };
        sdbus_do_command(&s->sdbus, &app, resp);
    }

    req.cmd = cmd;
    req.arg = s->sd_arg;
    req.crc = 0;
    rlen = sdbus_do_command(&s->sdbus, &req, resp);
    s->sd_last_cmd = is_app ? 0 : cmd;

    /* TMIO auto-mode (bits [11:8] == 0): hardware infers data phase, direction,
     * and multi-block from the standard SD command index. */
    if (!has_data) {
        if (is_app && (cmd == 51 || cmd == 13 || cmd == 22)) {
            has_data = true;
            is_read = true;
            is_multi = false;
        } else if (!is_app && (cmd == 6 || cmd == 17 || cmd == 18)) {
            has_data = true;
            is_read = true;
            is_multi = (cmd == 18);
        } else if (!is_app && (cmd == 24 || cmd == 25)) {
            has_data = true;
            is_read = false;
            is_multi = (cmd == 25);
        }
    }

    if (s->sd_trace) {
        fprintf(stderr, "SD_CMD raw=0x%04x %sCMD%u arg=0x%08x -> rlen=%d "
                "resp=%02x%02x%02x%02x\n",
                cmd_reg & 0xFFFFu, is_app ? "A" : "", cmd, s->sd_arg, rlen,
                resp[0], resp[1], resp[2], resp[3]);
    }

    memset(s->sd_rsp, 0, sizeof(s->sd_rsp));
    if (rlen == 4) {
        uint32_t r0 = ((uint32_t)resp[0] << 24) | ((uint32_t)resp[1] << 16) |
                      ((uint32_t)resp[2] << 8)  | (uint32_t)resp[3];
        s->sd_rsp[0] = r0;
        s->sd_rsp[1] = r0 >> 16;
        if (cmd == 3 && !is_app) {
            s->sd_rca = (uint16_t)(r0 >> 16);
        }
    } else if (rlen == 16) {
        /* TMIO R2 drops CRC7|1 (resp[15]) and packs bits [127:8] into RSP0..7 */
        uint32_t r10 = ((uint32_t)resp[11] << 24) | ((uint32_t)resp[12] << 16) |
                       ((uint32_t)resp[13] << 8)  | (uint32_t)resp[14];
        uint32_t r32 = ((uint32_t)resp[7] << 24)  | ((uint32_t)resp[8] << 16) |
                       ((uint32_t)resp[9] << 8)   | (uint32_t)resp[10];
        uint32_t r54 = ((uint32_t)resp[3] << 24)  | ((uint32_t)resp[4] << 16) |
                       ((uint32_t)resp[5] << 8)   | (uint32_t)resp[6];
        uint32_t r76 = ((uint32_t)resp[0] << 16)  | ((uint32_t)resp[1] << 8) |
                       (uint32_t)resp[2];
        s->sd_rsp[0] = r10;
        s->sd_rsp[1] = r10 >> 16;
        s->sd_rsp[2] = r32;
        s->sd_rsp[3] = r32 >> 16;
        s->sd_rsp[4] = r54;
        s->sd_rsp[5] = r54 >> 16;
        s->sd_rsp[6] = r76;
        s->sd_rsp[7] = r76 >> 16;
    }

    s->sd_info1 |= 0x0001u; /* RESP_END */
    if ((cmd_reg & 0x0700u) == 0x0500u) {
        s->sd_info1 |= 0x0004u; /* R1b busy complete -> ACCESS_END */
    }

    if (has_data) {
        uint32_t blksz = s->sd_size ? s->sd_size : 512u;
        uint32_t blkcnt = (is_multi && s->sd_seccnt) ? s->sd_seccnt : 1u;
        s->sd_acmd22_active = false;
        if (is_app && cmd == 22) {
            /* QEMU 8.2.2 hw/sd/sd.c writes sd->blk_written in host endianness
             * instead of SD-spec big-endian; convert to BE32 so Sddr accepts
             * CMD25 multi-block writes. */
            uint8_t raw4[4] = { 0 };
            uint32_t cnt;
            sdbus_read_data(&s->sdbus, raw4, 4);
            cnt = ldl_le_p(raw4);
            stl_be_p(s->sd_acmd22_buf, cnt);
            s->sd_acmd22_active = true;
            s->sd_acmd22_pos = 0;
            blksz = 4u;
            blkcnt = 1u;
        }
        s->sd_data_rem = blksz * blkcnt;
        s->sd_data_read = is_read;
        s->sd_data_multi = is_multi;
        s->sd_auto_cmd12 = is_multi && !no_cmd12 && ((s->sd_stop & 0x0100u) != 0);
        if ((s->sd_dma_ext_mode & 0x02u) && s->sd_dm_armed) {
            pvc02v_sd_run_dma(s);
            return;
        }
        if (!(s->sd_dma_ext_mode & 0x02u)) {
            s->sd_info2 |= is_read ? 0x0100u : 0x0200u; /* BRE / BWE */
        }
    }
    pvc02v_sd_update_irq(s);
}

static uint64_t pvc02v_sd_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t val = 0;

    if (offset >= 0x800) {
        hwaddr doff = offset - 0x800;
        if ((doff & 7u) == 4u) {
            return 0; /* upper 32 bits of 64-bit ldrd */
        }
        switch (doff & ~3u) {
        case 0x008: val = s->sd_dm_rst; break;
        case 0x010: val = s->sd_dm_ctrl; break;
        case 0x020: val = s->sd_dm_mode; break;
        case 0x030: val = s->sd_dm_rst30; break;
        case 0x040: val = s->sd_dm_info1; break;
        case 0x048: val = s->sd_dm_info1_mask; break;
        case 0x050: val = s->sd_dm_info2; break;
        case 0x058: val = s->sd_dm_info2_mask; break;
        case 0x080: val = s->sd_dm_addr; break;
        default: val = 0; break;
        }
        return val;
    }

    if ((offset & 7u) == 4u && (offset & ~7u) != 0x0C0u) {
        return 0; /* upper 32 bits of 64-bit ldrd */
    }
    switch (offset & ~3u) {
    case 0x000: val = s->sd_cmd; break;
    case 0x010: val = s->sd_arg; break;
    case 0x018: val = s->sd_arg >> 16; break;
    case 0x020: val = s->sd_stop; break;
    case 0x028: val = s->sd_seccnt; break;
    case 0x030: val = s->sd_rsp[0]; break;
    case 0x038: val = s->sd_rsp[1]; break;
    case 0x040: val = s->sd_rsp[2]; break;
    case 0x048: val = s->sd_rsp[3]; break;
    case 0x050: val = s->sd_rsp[4]; break;
    case 0x058: val = s->sd_rsp[5]; break;
    case 0x060: val = s->sd_rsp[6]; break;
    case 0x068: val = s->sd_rsp[7]; break;
    case 0x070: /* SD_INFO1: bit5=CD(1=present), bit7=WP(1=writable) */
        val = (s->sd_info1 & ~0x00A0u) | (s->sd_present ? 0x00A0u : 0x0000u);
        break;
    case 0x078: /* SD_INFO2: bit13=SCLKDIVEN(1=ready) */
        val = s->sd_info2 | 0x2000u;
        break;
    case 0x080: val = s->sd_info1_mask; break;
    case 0x088: val = s->sd_info2_mask; break;
    case 0x090: val = s->sd_clk_ctrl; break;
    case 0x098: val = s->sd_size; break;
    case 0x0A0: val = s->sd_option; break;
    case 0x0C0:
    case 0x0C4: /* SD_BUF0 PIO read */
        if (s->sd_data_rem > 0 && s->sd_data_read) {
            uint8_t b[4] = { 0 };
            uint32_t n = size > 4 ? 4 : size;
            if (n > s->sd_data_rem) {
                n = s->sd_data_rem;
            }
            if (s->sd_acmd22_active) {
                uint32_t avail = 4u - s->sd_acmd22_pos;
                if (n > avail) {
                    n = avail;
                }
                memcpy(b, s->sd_acmd22_buf + s->sd_acmd22_pos, n);
                s->sd_acmd22_pos += n;
                if (s->sd_acmd22_pos >= 4u) {
                    s->sd_acmd22_active = false;
                }
            } else {
                sdbus_read_data(&s->sdbus, b, n);
            }
            val = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
                  ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
            s->sd_data_rem -= n;
            if (s->sd_data_rem == 0) {
                pvc02v_sd_finish_data(s);
                pvc02v_sd_update_irq(s);
            }
        }
        break;
    case 0x360: val = s->sd_dma_ext_mode; break;
    case 0x380: val = s->sd_soft_rst; break;
    case 0x390: val = s->sd_ext_acc; break;
    default: val = 0; break;
    }
    return val;
}

static void pvc02v_sd_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    PVC02VState *s = opaque;
    uint32_t v = (uint32_t)value;

    if (offset >= 0x800) {
        hwaddr doff = offset - 0x800;
        if ((doff & 7u) == 4u) {
            return; /* upper 32 bits of 64-bit strd */
        }
        if (s->sd_trace && (doff & ~3u) != 0x040 && (doff & ~3u) != 0x050) {
            fprintf(stderr, "SD_DMA_WR off=0x%03x val=0x%08x\n",
                    (unsigned)doff, v);
        }
        switch (doff & ~3u) {
        case 0x008: s->sd_dm_rst = v; break;
        case 0x010:
            s->sd_dm_ctrl = v;
            if ((v & 0x0002u) && s->sd_data_rem > 0) {
                pvc02v_sd_run_dma(s);
            }
            break;
        case 0x020: s->sd_dm_mode = v; break;
        case 0x030: s->sd_dm_rst30 = v; break;
        case 0x040: s->sd_dm_info1 &= v; pvc02v_sd_update_irq(s); break;
        case 0x048: s->sd_dm_info1_mask = v; pvc02v_sd_update_irq(s); break;
        case 0x050: s->sd_dm_info2 &= v; pvc02v_sd_update_irq(s); break;
        case 0x058: s->sd_dm_info2_mask = v; pvc02v_sd_update_irq(s); break;
        case 0x080:
            s->sd_dm_addr = v;
            s->sd_dm_armed = true;
            if (s->sd_data_rem > 0 && (s->sd_dma_ext_mode & 0x02u)) {
                pvc02v_sd_run_dma(s);
            }
            break;
        default: break;
        }
        return;
    }

    if ((offset & 7u) == 4u && (offset & ~7u) != 0x0C0u) {
        return; /* upper 32 bits of 64-bit strd */
    }
    switch (offset & ~3u) {
    case 0x000:
        s->sd_cmd = v;
        pvc02v_sd_exec_cmd(s, v);
        break;
    case 0x010:
        if (v & 0xFFFF0000u) {
            s->sd_arg = v;
        } else {
            s->sd_arg = (s->sd_arg & 0xFFFF0000u) | (v & 0xFFFFu);
        }
        break;
    case 0x018:
        s->sd_arg = (s->sd_arg & 0x0000FFFFu) | ((v & 0xFFFFu) << 16);
        break;
    case 0x020:
        s->sd_stop = v;
        if ((v & 1u) && s->sd_data_rem > 0) {
            pvc02v_sd_finish_data(s);
            pvc02v_sd_update_irq(s);
        }
        break;
    case 0x028: s->sd_seccnt = v; break;
    case 0x070: s->sd_info1 &= v; pvc02v_sd_update_irq(s); break;
    case 0x078: s->sd_info2 &= v; pvc02v_sd_update_irq(s); break;
    case 0x080: s->sd_info1_mask = v; pvc02v_sd_update_irq(s); break;
    case 0x088: s->sd_info2_mask = v; pvc02v_sd_update_irq(s); break;
    case 0x090: s->sd_clk_ctrl = v; break;
    case 0x098: s->sd_size = v & 0xFFFFu; break;
    case 0x0A0: s->sd_option = v; break;
    case 0x0C0:
    case 0x0C4: /* SD_BUF0 PIO write */
        if (s->sd_data_rem > 0 && !s->sd_data_read) {
            uint8_t b[4] = {
                (uint8_t)v, (uint8_t)(v >> 8),
                (uint8_t)(v >> 16), (uint8_t)(v >> 24),
            };
            uint32_t n = size > 4 ? 4 : size;
            if (n > s->sd_data_rem) {
                n = s->sd_data_rem;
            }
            sdbus_write_data(&s->sdbus, b, n);
            s->sd_data_rem -= n;
            if (s->sd_data_rem == 0) {
                pvc02v_sd_finish_data(s);
                pvc02v_sd_update_irq(s);
            }
        }
        break;
    case 0x360: s->sd_dma_ext_mode = v; break;
    case 0x380:
        s->sd_soft_rst = v;
        if ((v & 1u) == 0) {
            s->sd_info1 = 0;
            s->sd_info2 = 0;
            s->sd_data_rem = 0;
            s->sd_dm_armed = false;
            pvc02v_sd_update_irq(s);
        }
        break;
    case 0x390: s->sd_ext_acc = v; break;
    default: break;
    }
}

static const MemoryRegionOps pvc02v_sd_ops = {
    .read = pvc02v_sd_read,
    .write = pvc02v_sd_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 8 },
    .impl = { .min_access_size = 4, .max_access_size = 4 },
};

/* ---- machine init ------------------------------------------------------- */
/* The GX9 RTOS is an EL1 payload.  The secure loaders leave the core in
 * Monitor mode (EL3), where the RTOS's SMC calls are UNDEFINED.  Start the
 * core at EL1 non-secure and provide a minimal monitor stub (eret) so SMC
 * returns to the caller. */
static void pvc02v_reset(MachineState *machine, ShutdownCause reason)
{
    (void)reason;
    PVC02VState *s = PVC02V_MACHINE(machine);
    CPUARMState *env = &s->cpus[0]->env;
    static const uint32_t eret = 0xe160006e;
    const char *boot = getenv("PVC02V_BOOT");
    if (boot && !strcmp(boot, "loader2")) {
        uint32_t ddr = 0x40;
        memory_region_set_enabled(&s->sram_window, true);
        s->bootwin_val = 0xA00;
        env->uncached_cpsr &= ~CACHED_CPSR_BITS;
        cpsr_write(env, ARM_CPU_MODE_SVC | CPSR_I | CPSR_F,
                   0xFFFFFFFFu, CPSRWriteRaw);
        env->regs[15] = 0x60000000;
        cpu_physical_memory_write(0x7c0150a8, &ddr, 4);
        return;
    }
    return;

    env->cp15.scr_el3 |= SCR_NS;
    env->cp15.vbar_el[3] = 0x6000f000;
    env->uncached_cpsr &= ~CACHED_CPSR_BITS;
    cpsr_write(env, ARM_CPU_MODE_SVC | CPSR_I | CPSR_F,
               0xFFFFFFFFu, CPSRWriteRaw);
    env->regs[15] = 0x0;
    cpu_physical_memory_write(0x6000f008, &eret, sizeof(eret));
}

static void pvc02v_init(MachineState *machine)
{
    PVC02VState *s = PVC02V_MACHINE(machine);
    MemoryRegion *sysmem = get_system_memory();
    int n;

    if (machine->ram_size != PVC02V_RAM_SIZE) {
        warn_report("pvc02v: ignoring -m size, using 512 MiB");
        machine->ram_size = PVC02V_RAM_SIZE;
    }

    /* CPUs.  CPU0 runs the whole loader chain alone (the handshake/NAND
     * models are single-core).  Secondary cores stay powered-off until the
     * RTOS SMP rendezvous releases them (see pvc02v_smp_tick); letting them
     * run loader1 from PC=0 pollutes the single-core handshake and crashes. */
    for (n = 0; n < machine->smp.cpus; n++) {
        Object *cpuobj = object_new(machine->cpu_type);
        object_property_set_int(cpuobj, "mp-affinity", n, &error_abort);
        if (n > 0) {
            object_property_set_bool(cpuobj, "start-powered-off", true,
                                     &error_abort);
        }
        qdev_realize(DEVICE(cpuobj), NULL, &error_fatal);
        s->cpus[n] = ARM_CPU(cpuobj);
    }

    /* DDR */
    memory_region_init_ram(&s->ram, NULL, "pvc02v.ram", PVC02V_RAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC02V_RAM_BASE, &s->ram);

    /* boot/flash window at 0x0 (loader1) */
    memory_region_init_ram(&s->flashwin, NULL, "pvc02v.flashwin", 0x100000,
                           &error_fatal);
    memory_region_add_subregion(sysmem, 0, &s->flashwin);

    /* low alias (identity cached alias of DDR; program/data live here).
     * Starts at 1 MiB so the 0x0..0xFFFFF boot window stays visible.
     * 覆盖 0x00100000-0x40000000（1GB DDR 低窗口）。 */
    memory_region_init_alias(&s->low_alias, NULL, "pvc02v.low_alias",
                             &s->ram, 0x100000,
                             0x40000000 - 0x100000);
    memory_region_add_subregion(sysmem, 0x100000, &s->low_alias);

    /* Venus remap 窗口：真机 0x077x 段是「独立内存」，pb1 装载链把 program
     * 代码「复制」进 12 个跨模块调用点所在段（trampoline 安装，真机实证
     * 0x077B4D0C = 代码副本、0x077 段独立于 0x041 段）。用「复制」而非
     * 「别名」：guest 写 0x077 段（BSS 清零/数据）不再穿透破坏 0x041 段
     * 代码（0x4172B60 被设备表覆盖的根因 = 别名共享可写）。 */
    static const struct {
        uint32_t va;
        uint32_t pa;
    } remap076_segs[] = {
        { 0x07670000, 0x04070000 },
        { 0x07760000, 0x04160000 },
        { 0x077B0000, 0x041B0000 },
        { 0x077D0000, 0x041D0000 },
        { 0x077F0000, 0x041F0000 },
    };
    if (getenv("PVC02V_ALIAS076") &&
        strcmp(getenv("PVC02V_ALIAS076"), "0") != 0) {
        uint8_t *rp = memory_region_get_ram_ptr(&s->ram);
        for (unsigned i = 0; i < ARRAY_SIZE(remap076_segs); i++) {
            memcpy(rp + remap076_segs[i].va,
                   rp + remap076_segs[i].pa, 0x100000);
        }
        fprintf(stderr, "ALIAS076: 5 段代码复制完成（0x077x 独立内存）\n");
    }
    /* alias076 写日志 MR（叠在 alias076 之上，验证 0x07772B60 写入口假设） */
    if (getenv("PVC02V_ALIAS076_LOG") &&
        strcmp(getenv("PVC02V_ALIAS076_LOG"), "0") != 0) {
        memory_region_init_io(&s->alias076_log, NULL, &pvc02v_alias076_log_ops, s,
                              "pvc02v.alias076log", 0x100);
        memory_region_add_subregion_overlap(sysmem, 0x07772B60,
                                            &s->alias076_log, 3);
    }

    /* 0x1 别名窗口：真机 0x1xxxxxxx = 0x0xxxxxxx 同物理（缓存别名）。
     * pb1 的 payload/代码落 0x17DF0000+，链接 VA 0x07E67C4C 经此命中。
     * P5 方案 D（vcam/P5_POSTBOOT_RESOURCE_SERVICE.md §7）。覆盖 low_alias。 */
    memory_region_init_alias(&s->alias1, NULL, "pvc02v.alias1",
                             &s->ram, 0, 0x10000000);
    memory_region_add_subregion_overlap(sysmem, 0x10000000, &s->alias1, 2);

    /* 0x90000000 非缓存高别名窗口（真机 loader3 L1 0x900..0x9FF 段 = DDR 0x0..0x0FFFFFFF）：
     * 核3 Linux 的 zboot(0x90120000)、ICC2 共享内存环(0x9013xxxx)、System RAM(0x90200000..0x930FFFFF)
     * 与 slram0/1(0x93100000..0x93DFFFFF) 均与 RTOS 的 0x0xxxxxxx / 0x1xxxxxxx 指向同一物理 DDR。 */
    if (machine->smp.cpus >= 4 || (getenv("PVC02V_ALIAS9") && strcmp(getenv("PVC02V_ALIAS9"), "0") != 0)) {
        memory_region_init_alias(&s->alias9, NULL, "pvc02v.alias9",
                                 &s->ram, 0, 0x10000000);
        memory_region_add_subregion_overlap(sysmem, 0x90000000, &s->alias9, 2);
    }

    /* 0x40000000 非缓存 DDR 别名窗口：真机 L1 0x400-0x5FF 段 identity
     * 映射（0x2002 属性），0x600+ 是 SRAM/外设 identity——DDR 窗口精确
     * 止于 0x60000000。0x40000000-0x5FFFFFFF → DDR 0x0-0x1FFFFFFF。
     * PVC02V_ALIAS4=0 关闭（默认开）。 */
    memory_region_init_alias(&s->alias4, NULL, "pvc02v.alias4",
                             &s->ram, 0, 0x20000000);
    if (getenv("PVC02V_ALIAS4") == NULL || strcmp(getenv("PVC02V_ALIAS4"), "0") != 0) {
        memory_region_add_subregion(sysmem, 0x40000000, &s->alias4);
    }

    /* 0xC0000000 第四 DDR 镜像窗口：0xC0000000-0xDFFFFFFF → DDR 0x0-0x1FFFFFFF，
     * 以及受 0x7C1502B0 控制的 0xE0000000-0xEFFFFFFF 切换窗口（bank5=0x20000000 / bank6=0x30000000）。 */
    memory_region_init_alias(&s->aliasC, NULL, "pvc02v.aliasC",
                             &s->ram, 0, 0x20000000);
    if (getenv("PVC02V_ALIASC") == NULL || strcmp(getenv("PVC02V_ALIASC"), "0") != 0) {
        memory_region_add_subregion(sysmem, 0xC0000000, &s->aliasC);
        memory_region_init_alias(&s->aliasE_bank5, NULL, "pvc02v.aliasE5",
                                 &s->ram, 0x20000000, 0x10000000);
        memory_region_add_subregion_overlap(sysmem, 0xE0000000, &s->aliasE_bank5, 1);
        memory_region_init_ram(&s->bank6_ram, NULL, "pvc02v.bank6",
                               0x10000000, &error_fatal);
        s->bank6_ptr = memory_region_get_ram_ptr(&s->bank6_ram);
        memory_region_init_alias(&s->aliasE_bank6, NULL, "pvc02v.aliasE6",
                                 &s->bank6_ram, 0, 0x10000000);
        memory_region_add_subregion_overlap(sysmem, 0xE0000000, &s->aliasE_bank6, 1);
        memory_region_set_enabled(&s->aliasE_bank6, false);
        s->aliasE_is_bank6 = false;
    }

    /* SRAM */
    memory_region_init_ram(&s->sram, NULL, "pvc02v.sram", PVC02V_SRAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC02V_SRAM_BASE, &s->sram);

    /* second SRAM bank at 0x60100000: RTOS copies a table here (0x60100C88+,
     * see program 0x03F7A72E); without it the store external-aborts. */
    memory_region_init_ram(&s->sram2, NULL, "pvc02v.sram2", PVC02V_SRAM2_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC02V_SRAM2_BASE, &s->sram2);

    /* Venus YC compression buffer window: 128 MiB RAM at 0xF0000000.  The
     * RTOS bus/domain init probes 16 slots here (sub_41D5078 writes/reads
     * back, no failure branch); RAM backing suffices.  Control registers live
     * in sysctl 0x7C150000 (already RAM-backed). */
    memory_region_init_ram(&s->venus, NULL, "pvc02v.venus", PVC02V_VENUS_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC02V_VENUS_BASE, &s->venus);
    /* 注：真机 RTOS 页表把 VA 0x07600000-0x07800000 别名到 PA 0x04000000-
     * 0x04200000（PA=VA-0x3600000，program 代码窗口；pb1 的 12 个跨模块调用
     * 经此，见 P5_GX9_UI_HARNESS.md）。当前 guest MMU（loader3 建表）缺此
     * 别名、以 identity 映射 0x076xxxxxx；机器级别名会破坏默认启动（guest
     * 确以 identity 访问该区）。正解在 loader3 页表建模，勿在机器级加别名。 */

    /* boot window: 0x0 -> SRAM (disabled until DDR init) */
    memory_region_init_alias(&s->sram_window, NULL, "pvc02v.sram_window",
                             &s->sram, 0, PVC02V_SRAM_SIZE);
    memory_region_add_subregion_overlap(sysmem, 0, &s->sram_window, 1);
    memory_region_set_enabled(&s->sram_window, false);

    /* boot window: 0x0 -> DDR (loader3 stage, enabled by 0xC00) */
    memory_region_init_alias(&s->ddr_window, NULL, "pvc02v.ddr_window",
                             &s->ram, 0, PVC02V_SRAM_SIZE);
    memory_region_add_subregion_overlap(sysmem, 0, &s->ddr_window, 1);
    memory_region_set_enabled(&s->ddr_window, false);

    /* sysctl (clock/reset/DDR regs, RAM-backed no-op) */
    memory_region_init_ram(&s->sysctl, NULL, "pvc02v.sysctl",
                           PVC02V_SYSCTL_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC02V_SYSCTL_BASE, &s->sysctl);

    /* boot window trigger register inside sysctl */
    memory_region_init_io(&s->bootwin, NULL, &pvc02v_bootwin_ops, s,
                          "pvc02v.bootwin", 4);
    memory_region_add_subregion_overlap(sysmem, PVC02V_BOOTWIN_ADDR, &s->bootwin, 1);

    s->bankwin_regs[0] = 0x05000000u;
    s->bankwin_regs[1] = 0x05000000u;
    memory_region_init_io(&s->bankwin_mr, NULL, &pvc02v_bankwin_ops, s,
                          "pvc02v.bankwin", 8);
    memory_region_add_subregion_overlap(sysmem, 0x7c1502b0ULL, &s->bankwin_mr, 2);

    /* 调试写监视（抓 0x4172B60 覆盖者） */
    if (getenv("PVC02V_DBGWATCH") && strcmp(getenv("PVC02V_DBGWATCH"), "0") != 0) {
        memory_region_init_io(&s->dbgwatch, NULL, &pvc02v_dbgwatch_ops, s,
                              "pvc02v.dbgwatch", DBGWATCH_SIZE);
        memory_region_add_subregion_overlap(sysmem, DBGWATCH_ADDR, &s->dbgwatch, 3);
    }
    if (getenv("PVC02V_DBGDETECT") && strcmp(getenv("PVC02V_DBGDETECT"), "0") != 0) {
        s->dbgdetect_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                          pvc02v_dbgdetect, s);
        timer_mod_ns(s->dbgdetect_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    }
    /* 探路 shim：保存 0x4172B60 预载原始内容 + 覆盖检测恢复 */
    if (getenv("PVC02V_FIX4172") && strcmp(getenv("PVC02V_FIX4172"), "0") != 0) {
        s->ram_ptr = memory_region_get_ram_ptr(&s->ram);
        memcpy(s->fix4172_save, s->ram_ptr + 0x4172B60, 0x40);
        s->fix4172_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                        pvc02v_fix4172_tick, s);
        timer_mod_ns(s->fix4172_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    }
    /* pb1 代码第二映射（0x07F00000 段，PVC02V_PB1MAP2=1） */
    if (getenv("PVC02V_PB1MAP2") && strcmp(getenv("PVC02V_PB1MAP2"), "0") != 0) {
        s->pb1map2_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                        pvc02v_pb1map2_tick, s);
        timer_mod_ns(s->pb1map2_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    }
    /* 探路 shim 2：0x4172B60 区写保护（低+高窗口只读 MR） */
    if (getenv("PVC02V_RO4172") && strcmp(getenv("PVC02V_RO4172"), "0") != 0) {
        s->ram_ptr = memory_region_get_ram_ptr(&s->ram);
        memory_region_init_io(&s->ro4172, NULL, &pvc02v_ro4172_ops, s,
                              "pvc02v.ro4172", 0x100);
        memory_region_add_subregion_overlap(sysmem, 0x4172B60, &s->ro4172, 3);
        /* 高窗口 0x84172B60 = 同一 RAM offset，写者可能走这里 */
        memory_region_init_io(&s->ro4172_hi, NULL, &pvc02v_ro4172_ops_hi, s,
                              "pvc02v.ro4172hi", 0x100);
        memory_region_add_subregion_overlap(sysmem, 0x84172B60, &s->ro4172_hi, 3);
        /* alias1 窗口（0x1xxxxxxx = 0x0xxxxxxx）也可能被写者使用 */
        memory_region_init_io(&s->ro4172_a1, NULL, &pvc02v_ro4172_ops_hi, s,
                              "pvc02v.ro4172a1", 0x100);
        memory_region_add_subregion_overlap(sysmem, 0x14172B60, &s->ro4172_a1, 3);
    }
    /* 调试：0x0621A580（GUI 帧回调槽）写陷阱，三窗口（PVC02V_TRAP580=1） */
    if (getenv("PVC02V_TRAP580") && strcmp(getenv("PVC02V_TRAP580"), "0") != 0) {
        static const hwaddr trap_addrs[] = {
            0x0621A580ULL, 0x8621A580ULL, 0xC621A580ULL };
        for (int i = 0; i < 3; i++) {
            memory_region_init_io(&s->trap580[i], NULL, &pvc02v_trap580_ops, s,
                                  "pvc02v.trap580", 0x100);
            memory_region_add_subregion_overlap(sysmem, trap_addrs[i],
                                                &s->trap580[i], 3);
        }
    }
    /* 调试：队列 9 消息监视（PVC02V_Q9WATCH=1） */
    if (getenv("PVC02V_Q9WATCH") && strcmp(getenv("PVC02V_Q9WATCH"), "0") != 0) {
        s->q9watch_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                        pvc02v_q9watch_tick, s);
        timer_mod_ns(s->q9watch_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    }
    /* 调试：0x061F7ACC（UI 任务模式结构指针）写陷阱（PVC02V_WATCHMODE=1） */
    if (getenv("PVC02V_WATCHMODE") && strcmp(getenv("PVC02V_WATCHMODE"), "0") != 0) {
        s->ram_ptr = memory_region_get_ram_ptr(&s->ram);
        memory_region_init_io(&s->modeptr_mr, NULL, &pvc02v_modeptr_ops, s,
                              "pvc02v.modeptr", 4);
        memory_region_add_subregion_overlap(sysmem, 0x061F7ACC,
                                            &s->modeptr_mr, 3);
        memory_region_add_subregion_overlap(sysmem, 0x861F7ACC,
                                            &s->modeptr_mr, 3);
    }
    /* 调试：0x062132EC（事件组 8 对象）写陷阱（PVC02V_WATCHEV8=1） */
    if (getenv("PVC02V_WATCHEV8") && strcmp(getenv("PVC02V_WATCHEV8"), "0") != 0) {
        s->ram_ptr = memory_region_get_ram_ptr(&s->ram);
        memory_region_init_io(&s->ev8_mr, NULL, &pvc02v_ev8_ops, s,
                              "pvc02v.ev8", 0x10);
        memory_region_add_subregion_overlap(sysmem, 0x062132EC, &s->ev8_mr, 3);
        memory_region_add_subregion_overlap(sysmem, 0x862132EC, &s->ev8_mr, 3);
    }
    /* 验证：周期性 set 事件组 8 标志（PVC02V_FAKEEV8=1） */
    if (getenv("PVC02V_FAKEEV8") && strcmp(getenv("PVC02V_FAKEEV8"), "0") != 0) {
        s->fakeev8_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                        pvc02v_fakeev8_tick, s);
        timer_mod_ns(s->fakeev8_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 500 * SCALE_MS);
    }
    /* 调试：0x07F9418C（请重启文本）读陷阱（PVC02V_PTRAP=1） */
    if (getenv("PVC02V_PTRAP") && strcmp(getenv("PVC02V_PTRAP"), "0") != 0) {
        s->ram_ptr = memory_region_get_ram_ptr(&s->ram);
        memory_region_init_io(&s->ptr_mr, NULL, &pvc02v_ptrap_ops, s,
                              "pvc02v.ptrap", 4);
        memory_region_add_subregion_overlap(sysmem, 0x07F9418C, &s->ptr_mr, 3);
    }
    /* high TCM/scratch window (RTOS stack/vector area seen at 0xfff00000) */
    memory_region_init_ram(&s->hightcm, NULL, "pvc02v.hightcm", 0x1000,
                           &error_fatal);
    memory_region_add_subregion(sysmem, 0xFFF00000, &s->hightcm);

    /* module control / misc registers around 0x7F000000 (RAM-backed) */
    memory_region_init_ram(&s->modctl, NULL, "pvc02v.modctl", 0x100000,
                           &error_fatal);
    memory_region_add_subregion(sysmem, 0x7F000000, &s->modctl);
    /* 0x7F083010 bit 2 (active-LOW): physical Lens Release button.
     * Default released (= 1) so the camera does not think the lens release
     * button is held down at boot (which blocks 0x5A init & raises the
     * "Do not push lens release button" warning). */
    ((uint8_t *)memory_region_get_ram_ptr(&s->modctl))[0x83010] |= 0x04;

    /* HDMI TX register bank (0x7F009000, overlays modctl; reg 0x20 bit 0 = ready) */
    memory_region_init_io(&s->hdmitx, NULL, &pvc02v_hdmitx_ops, s,
                          "pvc02v.hdmitx", 0x100);
    memory_region_add_subregion_overlap(sysmem, 0x7F009000, &s->hdmitx, 2);

    /* PLL/clock lock block (loader3 polls 0x7c03c836 >= 0x1f70) */
    memory_region_init_io(&s->clk, NULL, &pvc02v_clk_ops, s,
                          "pvc02v.clk", 0x100);
    memory_region_add_subregion_overlap(sysmem, 0x7C03C800, &s->clk, 2);

    /* Sensor serial master (0x7c03ca00): unblocks SensorVD0_ISR TX-done poll */
    memory_region_init_io(&s->sensor_spi, NULL, &pvc02v_sensor_spi_ops, s,
                          "pvc02v.sensor_spi", 0x100);
    memory_region_add_subregion_overlap(sysmem, 0x7C03CA00,
                                        &s->sensor_spi, 2);

    /* DDR controller ready status */
    memory_region_init_io(&s->ddrstat, NULL, &pvc02v_ddrstat_ops, s,
                          "pvc02v.ddrstat", 4);
    memory_region_add_subregion_overlap(sysmem, 0x7C0150A8, &s->ddrstat, 2);

    /* module status block (RTOS bus/domain init polls 0x7C160060/A8/AC) */
    memory_region_init_io(&s->modstat, NULL, &pvc02v_modstat_ops, s,
                          "pvc02v.modstat", 0x100);
    memory_region_add_subregion_overlap(sysmem, 0x7C160000, &s->modstat, 2);

    /* module-ready register (task polls 0x7C1C0000 == 1) */
    memory_region_init_io(&s->modready, NULL, &pvc02v_modready_ops, s,
                          "pvc02v.modready", 0x100);
    memory_region_add_subregion_overlap(sysmem, 0x7C1C0000, &s->modready, 2);

    /* Hardware ADC blocks (keys/dials/battery) + GPIO 0x7F084000, overlay
     * modctl RAM.  Initialize Mode Dial (default P=1), Exposure Comp Dial
     * (default 0 EV = 9), Focus Mode lever (default 1), and LCD crop. */
    s->mode_dial = 1;
    {
        const char *m = getenv("PVC02V_MODE_DIAL");
        if (m && m[0]) {
            if (!strcasecmp(m, "invalid")) {
                s->mode_dial = -1;
            } else {
                int matched = -1;
                for (int i = 0; i < 10; i++) {
                    if (!strcasecmp(m, pvc02v_mode_names[i]) ||
                        (i == 5 && !strcasecmp(m, "cc")) ||
                        (i == 7 && !strcasecmp(m, "pano"))) {
                        matched = i;
                        break;
                    }
                }
                if (matched >= 0) {
                    s->mode_dial = matched;
                } else {
                    long v = strtol(m, NULL, 0);
                    s->mode_dial = (v >= 0 && v <= 9) ? (int)v : -1;
                }
            }
        }
    }
    s->exp_dial = 9;
    {
        const char *e = getenv("PVC02V_EXP_DIAL");
        if (e && e[0]) {
            if (!strcasecmp(e, "invalid")) {
                s->exp_dial = -1;
            } else {
                long v = strtol(e, NULL, 0);
                s->exp_dial = (v >= 0 && v <= 18) ? (int)v : -1;
            }
        }
    }
    s->focus_mode = 1;
    {
        const char *f = getenv("PVC02V_FOCUS_MODE");
        if (f && f[0]) {
            long v = strtol(f, NULL, 0);
            if (v >= 0 && v <= 2) {
                s->focus_mode = (int)v;
            }
        }
    }
    s->key_trace = (getenv("PVC02V_KEY_TRACE") != NULL &&
                    strcmp(getenv("PVC02V_KEY_TRACE"), "0") != 0);
    s->dial_enabled = (getenv("PVC02V_DIAL") == NULL ||
                       strcmp(getenv("PVC02V_DIAL"), "0") != 0);
    s->isp_ready_enabled = (getenv("PVC02V_ISP_READY") == NULL ||
                            strcmp(getenv("PVC02V_ISP_READY"), "0") != 0);
    s->spi2_trace = (getenv("PVC02V_SPI2_TRACE") != NULL &&
                     strcmp(getenv("PVC02V_SPI2_TRACE"), "0") != 0);
    s->nand_trace = (getenv("PVC02V_NAND_TRACE") != NULL &&
                     strcmp(getenv("PVC02V_NAND_TRACE"), "0") != 0);
    s->vd_trace = (getenv("PVC02V_VD_TRACE") != NULL &&
                   strcmp(getenv("PVC02V_VD_TRACE"), "0") != 0);
    s->dmp_access_trace = (getenv("PVC02V_DMP_ACCESS_TRACE") != NULL &&
                           strcmp(getenv("PVC02V_DMP_ACCESS_TRACE"), "0") != 0);
    s->dmp_pc_trace = (getenv("PVC02V_DMP_PC_TRACE") != NULL &&
                       strcmp(getenv("PVC02V_DMP_PC_TRACE"), "0") != 0);
    s->i2c_trace = (getenv("PVC02V_I2C_TRACE") != NULL &&
                    strcmp(getenv("PVC02V_I2C_TRACE"), "0") != 0);
    s->i2c_no_error = (getenv("PVC02V_I2C_NO_ERROR") != NULL &&
                       strcmp(getenv("PVC02V_I2C_NO_ERROR"), "0") != 0);
    s->osd_dirty = true;
    s->lcd_crop = (getenv("PVC02V_LCD_CROP") == NULL ||
                   strcmp(getenv("PVC02V_LCD_CROP"), "0") != 0);
    s->rtc_sync = (getenv("PVC02V_RTC_SYNC") == NULL ||
                   strcmp(getenv("PVC02V_RTC_SYNC"), "0") != 0);
    {
        int env_mode = s->mode_dial;
        int env_exp = s->exp_dial;
        const char *m_env = getenv("PVC02V_MODE_DIAL");
        const char *e_env = getenv("PVC02V_EXP_DIAL");
        const char *nvp = getenv("PVC02V_NVRAM");
        g_autofree char *nvp_def = NULL;
        if (!nvp) {
            nvp_def = g_build_filename(PVC02V_TMP_DIR, "gx9_nvram.bin", NULL);
            nvp = nvp_def;
        }
        if (strcmp(nvp, "0") != 0 && nvp[0] != '\0') {
            snprintf(s->nvram_path, sizeof(s->nvram_path), "%s", nvp);
            pvc02v_nvram_load(s);
        }
        if (m_env && m_env[0] != '\0') {
            s->mode_dial = env_mode;
        }
        if (e_env && e_env[0] != '\0') {
            s->exp_dial = env_exp;
        }
    }
    if (s->rtc_sync) {
        pvc02v_rtc_sync_regs(s);
    }
    pvc02v_lv_init(s);
    pvc02v_raw_isp_init(s);

    for (n = 0; n < 3; n++) {
        s->adc_ctx[n].s = s;
        s->adc_ctx[n].block = n;
        memory_region_init_io(&s->adc_mr[n], NULL, &pvc02v_adc_ops,
                              &s->adc_ctx[n], "pvc02v.adc", 0x1000);
        memory_region_add_subregion_overlap(sysmem, 0x7F030000 + n * 0x1000,
                                            &s->adc_mr[n], 2);
    }
    memory_region_init_io(&s->gpio84, NULL, &pvc02v_gpio84_ops, s,
                          "pvc02v.gpio84", 0x100);
    memory_region_add_subregion_overlap(sysmem, 0x7F084000, &s->gpio84, 2);

    /* PL011 UART bank (ch0..ch7 at 0x7F050000..0x7F057FFF), overlays modctl RAM */
    memory_region_init_io(&s->pvcpf, NULL, &pvc02v_pvcpf_ops, s,
                          "pvc02v.pvcpf", 0x8000);
    memory_region_add_subregion_overlap(sysmem, 0x7F050000, &s->pvcpf, 2);

    /* DDR PHY register file (factory training/calibration) */
    memory_region_init_io(&s->ddr_phy, NULL, &pvc02v_ddr_phy_ops, s,
                          "pvc02v.ddr_phy", PVC02V_DDR_PHY_SIZE);
    memory_region_add_subregion(sysmem, PVC02V_DDR_PHY_BASE, &s->ddr_phy);

    /* multi-CPU handshake register */
    memory_region_init_io(&s->handshake, NULL, &pvc02v_hs_ops, s,
                          "pvc02v.handshake", 8);
    memory_region_add_subregion_overlap(sysmem, 0x60009cf0, &s->handshake, 2);

    /* NAND controller (overlays SRAM at 0x60001000) */
    {
        const char *fpath = getenv("PVC02V_FLASH");
        g_autofree char *fpath_def = NULL;
        if (!fpath) {
            fpath_def = g_build_filename(PVC02V_TMP_DIR, "gx9_flash_boot.bin", NULL);
            fpath = fpath_def;
        }
        pvc02v_nand_init_storage(s, fpath);
    }

    memory_region_init_io(&s->flash, NULL, &pvc02v_nand_ops, s,
                          "pvc02v.nand", PVC02V_FLASH_SIZE);
    memory_region_add_subregion_overlap(sysmem, PVC02V_FLASH_BASE, &s->flash, 1);

    /* loader2/3 console UART windows: 8 x 4KB at 0x7f040000 */
    memory_region_init_io(&s->uartwin, NULL, &pvc02v_uart_ops, s,
                          "pvc02v.uartwin", 0x8000);
    memory_region_add_subregion(sysmem, 0x7f040000, &s->uartwin);

    /* SPI2 PMIC/Retention 控制器（0x7F042000，覆盖 uartwin） */
    if (getenv("PVC02V_SPI2") == NULL || strcmp(getenv("PVC02V_SPI2"), "0") != 0) {
        memory_region_init_io(&s->spi2, NULL, &pvc02v_spi2_ops, s,
                              "pvc02v.spi2", 0x1000);
        memory_region_add_subregion_overlap(sysmem, 0x7f042000, &s->spi2, 2);
    }

    /* GIC-400 */
    s->gic = qdev_new(TYPE_ARM_GIC);
    qdev_prop_set_uint32(s->gic, "num-cpu", machine->smp.cpus);
    qdev_prop_set_uint32(s->gic, "num-irq", 320);
    qdev_prop_set_uint32(s->gic, "revision", 2);
    qdev_prop_set_bit(s->gic, "has-security-extensions", false);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(s->gic), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(s->gic), 0, PVC02V_GIC_DIST);
    sysbus_mmio_map(SYS_BUS_DEVICE(s->gic), 1, PVC02V_GIC_CPUIF);

    for (n = 0; n < machine->smp.cpus; n++) {
        sysbus_connect_irq(SYS_BUS_DEVICE(s->gic), n,
                           qdev_get_gpio_in(DEVICE(s->cpus[n]), ARM_CPU_IRQ));
        /* per-core GICC windows (firmware uses fixed bases).  QEMU 8.2.2
         * (virt_extn=0): core n's fixed GICC region is sysbus index 2+n
         * (index 1 is the current-cpu-banked main GICC used by core 0). */
        if (n > 0) {
            sysbus_mmio_map(SYS_BUS_DEVICE(s->gic), 2 + n,
                            PVC02V_GIC_CPUIF + n * PVC02V_GIC_STRIDE);
        }
    }

    /* Per-core GIC distributor aliases: the firmware addresses SGIR/SPENDSGIR
     * at 0x70001F00/0x70001F10 + cpuid*0x8000 (RTOS IPI 0x4200164, loader
     * secondary cores clear pending SGI).  Alias the whole dist per core. */
    {
        MemoryRegion *dist = sysbus_mmio_get_region(SYS_BUS_DEVICE(s->gic), 0);
        for (n = 1; n < machine->smp.cpus; n++) {
            MemoryRegion *alias = g_new(MemoryRegion, 1);
            memory_region_init_alias(alias, NULL, "pvc02v.gic_dist_alias",
                                     dist, 0, memory_region_size(dist));
            memory_region_add_subregion(sysmem,
                                        PVC02V_GIC_DIST + n * PVC02V_GIC_STRIDE,
                                        alias);
        }
    }

    /* I2C 控制器 ×5（0x7F058000 + n*0x100，GIC INTID 282 + n，overlay modctl RAM）
     * 默认启用；PVC02V_I2C=0 关闭。接通 GIC IRQ 后 LVF 眼传感器轮询等 I2C 读取在
     * <0.5 ms 内收到 NACK 中断返回，彻底消除 930 ms 按键扫描冻结。 */
    if (getenv("PVC02V_I2C") == NULL || strcmp(getenv("PVC02V_I2C"), "0") != 0) {
        for (n = 0; n < 5; n++) {
            memset(&s->i2c_ctx[n], 0, sizeof(s->i2c_ctx[n]));
            s->i2c_ctx[n].s = s;
            s->i2c_ctx[n].index = n;
            s->i2c_ctx[n].irq = qdev_get_gpio_in(s->gic, (282 + n) - 32);
            memory_region_init_io(&s->i2c_mr[n], NULL, &pvc02v_i2c_ops,
                                  &s->i2c_ctx[n], "pvc02v.i2c", 0x100);
            memory_region_add_subregion_overlap(sysmem, 0x7F058000 + n * 0x100,
                                                &s->i2c_mr[n], 2);
        }
    }

    g_pvc02v_kbd_state = s;
    pvc02v_input_ext_init(s, sysmem);
    pvc02v_lens_init(s, sysmem);

    /* boot from flash @ 0x0 (loader1) */
    s->cpus[0]->env.regs[15] = 0x0;

    /* SP804 timers: 13 dual-timer blocks at 0x7F020000 (stride 0x1000).
     * The factory DDR-init poll loop reads the free-running timer counter
     * via loader2's table lookup (0x764 -> *(*(0x1174 + n*4) + 4)). */
    for (n = 0; n < PVC02V_SP804_CHANNELS; n++) {
        DeviceState *dev = qdev_new(TYPE_SP804);
        SysBusDevice *sbd = SYS_BUS_DEVICE(dev);
        hwaddr base = PVC02V_SP804_BASE +
                      (n / 2) * PVC02V_SP804_STRIDE +
                      (n % 2) * 0x20;
        char name[32];

        qdev_prop_set_uint32(dev, "freq0",
                             (n == 0 || n == 4 || n == 6) ? 27000000 : 1000000);
        qdev_prop_set_uint32(dev, "freq1", 1000000);
        sysbus_realize_and_unref(sbd, &error_fatal);
        snprintf(name, sizeof(name), "pvc02v.sp804[%d]", n);
        memory_region_init_alias(&s->sp804_win[n], NULL, name,
                                 sysbus_mmio_get_region(sbd, 0), 0, 0x20);
        memory_region_add_subregion_overlap(sysmem, base,
                                            &s->sp804_win[n], 1);
        s->sp804[n] = dev;
        /* Wire SP804 ch0 (1ms RTOS tick, INTID 36), ch4 (M43 lens timer, INTID 40),
         * and ch6 (sensor power-on sequencer, INTID 42); all latch via GICD_ISPENDR1. */
        if (n == 0 || n == 4 || n == 6) {
            s->sp804_pulse[n].out = qdev_get_gpio_in(s->gic, (36 + n) - 32);
            s->sp804_pulse[n].lower =
                timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc02v_sp804_pulse_lower,
                             &s->sp804_pulse[n]);
            if (getenv("PVC02V_TIMER_PULSE") == NULL ||
                strcmp(getenv("PVC02V_TIMER_PULSE"), "0") != 0) {
                sysbus_connect_irq(sbd, 0,
                                   qemu_allocate_irq(pvc02v_sp804_pulse,
                                                     &s->sp804_pulse[n], n));
            } else {
                sysbus_connect_irq(sbd, 0, s->sp804_pulse[n].out);
            }
        }
    }

    /* Full AMBA SP804 dual-timer block #10 @ 0x7F02A000..0x7F02AFFF for Core-3 Linux
     * (dtb.bin: timer@7f02a000, tim_clk=27MHz, SPI 0x18 = INTID 56, level-high, incl. +0xFE0 PrimeCell ID). */
    if (machine->smp.cpus >= 4) {
        DeviceState *c3t = qdev_new(TYPE_SP804);
        SysBusDevice *c3sbd = SYS_BUS_DEVICE(c3t);
        qdev_prop_set_uint32(c3t, "freq0", 27000000);
        qdev_prop_set_uint32(c3t, "freq1", 27000000);
        sysbus_realize_and_unref(c3sbd, &error_fatal);
        memory_region_init_alias(&s->core3_sp804_win, NULL, "pvc02v.sp804.core3",
                                 sysbus_mmio_get_region(c3sbd, 0), 0, 0x1000);
        memory_region_add_subregion_overlap(sysmem, PVC02V_SP804_BASE + 10 * PVC02V_SP804_STRIDE,
                                            &s->core3_sp804_win, 2);
        sysbus_connect_irq(c3sbd, 0, qdev_get_gpio_in(s->gic, 24));
        s->core3_sp804 = c3t;
    }

    /* prime both counters of every SP804 block into free-running 32-bit
     * mode (CTRL = ENABLE|32BIT = 0x82), matching the S5 boot flow, so the
     * factory DDR-init delay loop sees the counter advance immediately. */
    for (n = 0; n < PVC02V_SP804_COUNT; n++) {
        hwaddr base = PVC02V_SP804_BASE + n * PVC02V_SP804_STRIDE;
        uint32_t ctrl = 0x82;
        address_space_write(&address_space_memory, base + 0x0C,
                            MEMTXATTRS_UNSPECIFIED, &ctrl, sizeof(ctrl));
        address_space_write(&address_space_memory, base + 0x2C,
                            MEMTXATTRS_UNSPECIFIED, &ctrl, sizeof(ctrl));
    }

    /* DMP GPU（UI 渲染引擎）：盖在 sysctl RAM 上，IRQ 256/257/258。
     * 不建模时 +0x34 恒读 0 → postboot1 DMP 驱动 wai_sem 死等 → UI 不渲染。 */
    s->ram_ptr = memory_region_get_ram_ptr(&s->ram);

    /* Panasonic TMIO-SD + Internal DMAC (0x7C300000, INTID 87): overlays
     * sysctl RAM.  Backed by QEMU TYPE_SD_CARD when -drive if=sd is passed. */
    if (getenv("PVC02V_SD") == NULL || strcmp(getenv("PVC02V_SD"), "0") != 0) {
        DriveInfo *dinfo = drive_get(IF_SD, 0, 0);
        s->sd_trace = (getenv("PVC02V_SD_TRACE") != NULL &&
                       strcmp(getenv("PVC02V_SD_TRACE"), "0") != 0);
        s->sd_irq = qdev_get_gpio_in(s->gic, PVC02V_IRQ_SD);
        s->sd_info1_mask = 0xFFFFu;
        s->sd_info2_mask = 0xFFFFu;
        s->sd_dm_info1_mask = 0xFFFFFFFFu;
        s->sd_dm_info2_mask = 0xFFFFFFFFu;
        s->sd_size = 512u;
        s->sd_soft_rst = 1u;
        qbus_init(&s->sdbus, sizeof(s->sdbus), TYPE_SD_BUS, s->gic, "sd-bus");
        if (dinfo) {
            DeviceState *card = qdev_new(TYPE_SD_CARD);
            qdev_prop_set_drive_err(card, "drive", blk_by_legacy_dinfo(dinfo),
                                    &error_fatal);
            qdev_realize_and_unref(card, BUS(&s->sdbus), &error_fatal);
            s->sd_present = true;
            s->sd_info1 |= 0x0010u; /* CARD_INSERT pending */
        }
        memory_region_init_io(&s->sd_mr, NULL, &pvc02v_sd_ops, s,
                              "pvc02v.sd", PVC02V_SD_SIZE);
        memory_region_add_subregion_overlap(sysmem, PVC02V_SD_BASE,
                                            &s->sd_mr, 2);
    }
    if (getenv("PVC02V_DMP_GPU") == NULL ||
        strcmp(getenv("PVC02V_DMP_GPU"), "0") != 0) {
        s->dmp_trace = (getenv("PVC02V_DMP_TRACE") != NULL &&
                        strcmp(getenv("PVC02V_DMP_TRACE"), "0") != 0);
        s->dmp_irq_render = qdev_get_gpio_in(s->gic, PVC02V_IRQ_DMP_RENDER);
        s->dmp_irq_surf = qdev_get_gpio_in(s->gic, PVC02V_IRQ_DMP_SURF);
        s->dmp_irq_blt = qdev_get_gpio_in(s->gic, PVC02V_IRQ_DMP_BLT);
        s->dmp_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc02v_dmp_complete, s);
        memory_region_init_io(&s->dmp_gpu, NULL, &pvc02v_dmp_ops, s,
                              "pvc02v.dmp_gpu", PVC02V_DMP_SIZE);
        memory_region_add_subregion_overlap(sysmem, PVC02V_DMP_BASE,
                                            &s->dmp_gpu, 2);
    }

    pvc02v_capture_init(s, sysmem);
    pvc02v_playback_init(s, sysmem);

    /* AVIO VD 脉冲定时器：首次 arm +2000ms（同 S5，等 RTOS 异常入口装好） */
    if (getenv("PVC02V_VD_IRQ") == NULL ||
        strcmp(getenv("PVC02V_VD_IRQ"), "0") != 0) {
        s->sensor_vd0_irq = qdev_get_gpio_in(s->gic, PVC02V_IRQ_SENSOR_VD0);
        s->sensor_vd1_irq = qdev_get_gpio_in(s->gic, PVC02V_IRQ_SENSOR_VD1);
        s->vd_start_irq = qdev_get_gpio_in(s->gic, PVC02V_IRQ_AVIO_VD_START);
        s->vd_irq_0 = qdev_get_gpio_in(s->gic, PVC02V_IRQ_AVIO_VD0);
        s->vd_irq_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                       pvc02v_vd_irq_tick, s);
        s->vd_irq_lower_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                             pvc02v_vd_irq_lower, s);
        timer_mod(s->vd_irq_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 500);
    }

    /* OSD scanout 控制台：初始 320x240 占位，首次 DMP 出帧后换成 fb 尺寸。
     * 由 QEMU DisplayChangeListener / screendump 按需经 pvc02v_gfx_update
     * 在 osd_dirty 时刷新（无冗余 33ms 轮询表）。PVC02V_OSD=0 关闭。 */
    if (getenv("PVC02V_OSD") == NULL ||
        strcmp(getenv("PVC02V_OSD"), "0") != 0) {
        s->osd_con = graphic_console_init(NULL, 0, &pvc02v_gfx_ops, s);
        dpy_gfx_replace_surface(s->osd_con,
                                qemu_create_displaysurface(320, 240));
    }
    g_pvc02v_kbd_state = s;
    s->key_hold_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc02v_key_hold_tick, s);
    /* 二分实验：PVC02V_NO_KBD=1 时禁用键盘 handler（验证其是否触发「请重启」） */
    if (getenv("PVC02V_NO_KBD") == NULL ||
        strcmp(getenv("PVC02V_NO_KBD"), "0") == 0) {
        s->kbd_state = qemu_input_handler_register(NULL, &pvc02v_kbd_handler);
        qemu_input_handler_activate(s->kbd_state);
    }

    if (getenv("PVC02V_PC_TRACE")) {
        s->pc_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc02v_pc_dump, s);
        timer_mod_ns(s->pc_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
    }

    /* SMP rendezvous release: poll for CPU0's mailbox and release CPU1/2 into
     * the program reset vector so the firmware runs its own secondary-core
     * bring-up (stacks + rendezvous ACK).  Only needed with secondary cores. */
    if (machine->smp.cpus > 1) {
        s->smp_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc02v_smp_tick, s);
        timer_mod_ns(s->smp_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
    }

    /* SGI tickle (PVC02V_RTOS_TICKLE=1 to enable; default OFF).  With the
     * secondary GICC enabled above, the firmware's own pending IPIs deliver,
     * so external injection is usually unnecessary.  Cold SGI14 injection
     * faults (timer list not yet built, see P4_SGI_INJECTION_EXPERIMENTS.md);
     * kept experimental/off pending a proper time-tick model. */
    if (getenv("PVC02V_RTOS_TICKLE") != NULL &&
        strcmp(getenv("PVC02V_RTOS_TICKLE"), "0") != 0) {
        const char *e = getenv("PVC02V_TICKLE_DELAY_MS");
        uint64_t delay = e ? strtoull(e, NULL, 0) : 1000;

        s->sched_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc02v_sched_tickle, s);
        timer_mod_ns(s->sched_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + delay * SCALE_MS);
    }

    /* Resource-service shim (default OFF, PVC02V_RES_SHIM=1 to enable).
     * EEPROM bit6 清除会让加载器走拷贝路径 → postboot1 经 VA 别名从 staging
     * 执行 → 入口跳错 → UNDEF 风暴（待修）。flash 根治（mk_gx9_flash_full.py
     * program 块擦除态）已消除 FTL 污染，不再需要 map 补丁。 */
    if (getenv("PVC02V_RES_SHIM") != NULL &&
        strcmp(getenv("PVC02V_RES_SHIM"), "0") != 0) {
        s->res_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc02v_res_shim, s);
        timer_mod_ns(s->res_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
    }
}

/* Release CPU1/2 once CPU0 has poisoned the rendezvous table and raised the
 * mailbox.  They enter at the program boot dispatch 0x03E80004 (ARM, SVC) so
 * the firmware builds its own SYS/SVC/IRQ/FIQ stacks and runs the rendezvous
 * (0x04327F40), then joins the scheduler.  CPU3 stays powered-off (RTOS only
 * waits for cores 1/2; core 3 is Linux).
 *
 * Release is done manually (NOT arm_set_cpu_on, whose async cpu_reset clears
 * CPACR/FPEXC and races the core to the scheduler's vpop at 0x04319950).  VFP
 * is enabled here exactly as loader3 0x80002600 does per core on real hardware
 * (CPACR CP10/11 + NSACR + FPEXC.EN); without it the vpop UNDEFs. */
static void pvc02v_cpu3_boot_on_vcpu(CPUState *cs, run_on_cpu_data data)
{
    PVC02VState *s = data.host_ptr;
    ARMCPU *cpu = ARM_CPU(cs);
    uint32_t entry = 0;

    address_space_read(&address_space_memory, 0x90128000ULL,
                       MEMTXATTRS_UNSPECIFIED, &entry, 4);
    if (entry != 0x90120000u) {
        return;
    }
    {
        /* Re-arm spin-table mailbox to 0xFFFFFFFF (matching loader3.bin 0x3b0..0x3b8)
         * so subsequent post-Wi-Fi / Bluetooth Core-3 reboots writing 0x90120000 re-trigger cleanly! */
        uint32_t sentinel = 0xFFFFFFFFu;
        address_space_write(&address_space_memory, 0x90128000ULL,
                            MEMTXATTRS_UNSPECIFIED, &sentinel, 4);
    }

    /* Cleanly reset CPU3 MMU/TLB/caches (handles both cold boot and post-Wi-Fi Core-3 reboots) */
    cpu_reset(cs);
    cpu->env.regs[15] = 0x90120000u;
    cpu->env.uncached_cpsr &= ~CACHED_CPSR_BITS;
    cpsr_write(&cpu->env, ARM_CPU_MODE_SVC | CPSR_I | CPSR_F,
               0xFFFFFFFFu, CPSRWriteRaw);
    cpu->env.cp15.cpacr_el1 |= 0x00F00000; /* CP10/CP11 = 3 */
    cpu->env.cp15.nsacr |= 0x00000C00;     /* NS CP10/CP11 */
    cpu->env.vfp.xregs[ARM_VFP_FPEXC] = 0x40000000;
    arm_rebuild_hflags(&cpu->env);
    {
        uint32_t one = 1, pmr = 0xF0;
        hwaddr gicc = PVC02V_GIC_CPUIF + 3 * PVC02V_GIC_STRIDE;
        address_space_write(&address_space_memory, gicc + 0x00,
                            MEMTXATTRS_UNSPECIFIED, &one, 4);
        address_space_write(&address_space_memory, gicc + 0x04,
                            MEMTXATTRS_UNSPECIFIED, &pmr, 4);
    }
    cpu->power_state = PSCI_ON;
    cs->halted = 0;
    s->cpu3_boot_cnt++;
    fprintf(stderr, "SMP: released CPU3 (Core-3 Linux #%u) -> 0x90120000\n",
            s->cpu3_boot_cnt);
    cpu_resume(cs);
}

static void pvc02v_smp_tick(void *opaque)
{
    PVC02VState *s = opaque;
    uint32_t mailbox = 0, slot1 = 0;

    if (!s->sec_released) {
        address_space_read(&address_space_memory, PVC02V_SMP_MAILBOX,
                           MEMTXATTRS_UNSPECIFIED, &mailbox, 4);
        address_space_read(&address_space_memory, PVC02V_RENDEZVOUS + 4,
                           MEMTXATTRS_UNSPECIFIED, &slot1, 4);
        if (mailbox == 1 && slot1 == PVC02V_SMP_POISON) {
            int n;
            for (n = 1; n <= 2 && n < PVC02V_MAX_CPUS && s->cpus[n]; n++) {
                CPUState *cs = CPU(s->cpus[n]);
                ARMCPU *cpu = ARM_CPU(cs);
                cpu_synchronize_state(cs);
                cpu->env.regs[15] = PVC02V_SEC_BOOT;
                cpu->env.uncached_cpsr &= ~CACHED_CPSR_BITS;
                cpsr_write(&cpu->env, ARM_CPU_MODE_SVC | CPSR_I | CPSR_F,
                           0xFFFFFFFFu, CPSRWriteRaw);
                cpu->env.cp15.cpacr_el1 |= 0x00F00000; /* CP10/CP11 = 3 */
                cpu->env.cp15.nsacr |= 0x00000C00;     /* NS CP10/CP11 */
                cpu->env.vfp.xregs[ARM_VFP_FPEXC] = 0x40000000;
                arm_rebuild_hflags(&cpu->env);
                /* Enable this core's GICC (CTLR=1, PMR=0xF0).  The manual
                 * release bypasses loader1's secondary path which normally
                 * does this; without it the core's GICC stays at reset 0 and
                 * the firmware's own pending IPIs never deliver (WFI starve).
                 * The fixed per-core GICC region routes by backref (core n). */
                {
                    uint32_t one = 1, pmr = 0xF0;
                    hwaddr gicc = PVC02V_GIC_CPUIF + n * PVC02V_GIC_STRIDE;
                    address_space_write(&address_space_memory, gicc + 0x00,
                                        MEMTXATTRS_UNSPECIFIED, &one, 4);
                    address_space_write(&address_space_memory, gicc + 0x04,
                                        MEMTXATTRS_UNSPECIFIED, &pmr, 4);
                }
                cpu->power_state = PSCI_ON;
                cs->halted = 0;
                cpu_resume(cs);
            }
            s->sec_released = true;
            fprintf(stderr, "SMP: released CPU1/2 -> %#llx (boot dispatch, VFP on)\n",
                    (unsigned long long)PVC02V_SEC_BOOT);
        }
    }

    /* Monitor Core-3 Linux spin-table release mailbox @ 0x90128000 (written to 0x90120000
     * by RTOS 0x04200514 on cold boot and after every 0x5004 Wi-Fi/BT Core-3 reboot;
     * zboot.bin immediately writes 3 to 0x90128000 upon entry). */
    if (s->cpus[3]) {
        uint32_t c3_mbox = 0;
        address_space_read(&address_space_memory, 0x90128000ULL,
                           MEMTXATTRS_UNSPECIFIED, &c3_mbox, 4);
        if (c3_mbox == 0x90120000u) {
            if (!s->cpu3_boot_pending) {
                s->cpu3_boot_pending = true;
                async_run_on_cpu(CPU(s->cpus[3]), pvc02v_cpu3_boot_on_vcpu,
                                 RUN_ON_CPU_HOST_PTR(s));
            }
        } else if (s->cpu3_boot_pending) {
            s->cpu3_boot_pending = false;
        }
    }

    if (s->sec_released && !s->cpus[3]) {
        return;
    }
    timer_mod_ns(s->smp_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
}

/* Resource-service bring-up shim (PVC02V_RES_SHIM=0 to disable, default on).
 * The postboot1 loader (uiTSK168) checks an EEPROM image bit (0x06126F08/9
 * bit6) and FTL logical-block map[0].  The real flash's storage block 98 (L=0)
 * holds postboot1's "LOAD", but our synthesized image pads program blocks with
 * spare[2..3]=0, which the RTOS FTL maps as logical 0 -> a program block (0x30)
 * instead of block 98; and the EEPROM read (SPI2 0x7F042000, unmodeled) yields
 * 0xFF -> bit6 set -> the loader skips the flash->staging copy and the "LOAD"
 * check fails, leaving uiTSK168 WAITING.  Force the two values the real camera
 * would see (eep_fix[0x424/0x426]=0, logical 0 -> block 98).  See
 * vcam/P5_POSTBOOT_RESOURCE_SERVICE.md. */
static void pvc02v_res_shim(void *opaque)
{
    PVC02VState *s = opaque;
    uint8_t b0 = 0, b1 = 0;

    if (!s->res_shim_done) {
        /* EEPROM 镜像位 bit6 决定 postboot1 拷贝分支。真机 eep_fix[0x424/0x426]=0，
         * SPI2 0x7F042000 未建模读 0xFF → 镜像全 1 → 加载器跳过拷贝。持续清
         * bit6 直到 postboot1 落位（幂等；镜像在启动早期由固件写一次）。 */
        address_space_read(&address_space_memory, PVC02V_EEPROM_IMG,
                           MEMTXATTRS_UNSPECIFIED, &b0, 1);
        address_space_read(&address_space_memory, PVC02V_EEPROM_IMG + 1,
                           MEMTXATTRS_UNSPECIFIED, &b1, 1);
        if ((b0 | b1) & 0x40) {
            b0 &= ~0x40u;
            b1 &= ~0x40u;
            address_space_write(&address_space_memory, PVC02V_EEPROM_IMG,
                                MEMTXATTRS_UNSPECIFIED, &b0, 1);
            address_space_write(&address_space_memory, PVC02V_EEPROM_IMG + 1,
                                MEMTXATTRS_UNSPECIFIED, &b1, 1);
        }
        /* 一次性：postboot1 资源 blob 落位（0x17DF0004=="FONT"）后停止。 */
        {
            uint32_t font = 0;
            address_space_read(&address_space_memory, 0x17DF0004ULL,
                               MEMTXATTRS_UNSPECIFIED, &font, 4);
            if (font == 0x544E4F46u) {
                s->res_shim_done = true;
                fprintf(stderr, "RES_SHIM: postboot1 loaded, patching done\n");
                /* pb1 代码第二映射：真机 0x07F00000 段 = 文件 0x0 起
                 * （0x7F5198A ↔ 文件偏移 0x5198A，bl 0x7F5198A 的 GPU 驱动
                 * 初始化目标）。staging 0x047F0000 = 文件 0x0，拷贝
                 * 0x440000 字节到 0x07F00000。 */
                if (getenv("PVC02V_PB1MAP2") &&
                    strcmp(getenv("PVC02V_PB1MAP2"), "0") != 0) {
                    uint8_t *rp = memory_region_get_ram_ptr(&s->ram);
                    memcpy(rp + 0x07F00000, rp + 0x047F0000, 0x440000);
                    fprintf(stderr, "PB1MAP2: staging -> 0x07F00000 拷贝完成\n");
                }
            }
        }
        /* FTL map0 补丁：program 块 spare 恢复 0x59 后，RTOS FTL 会把
         * logical 0 映射到 program 块（48）而非资源块 98（postboot1），
         * 导致按需装载（demand paging）从错块读数据。持续把 map[0]
         * （0x0614FF1C，16 位条目）写回 0x0062（=98）。 */
        {
            uint16_t m0 = 0;
            address_space_read(&address_space_memory, 0x0614FF1CULL,
                               MEMTXATTRS_UNSPECIFIED, &m0, 2);
            if (m0 != 0x0062) {
                m0 = 0x0062;
                address_space_write(&address_space_memory, 0x0614FF1CULL,
                                    MEMTXATTRS_UNSPECIFIED, &m0, 2);
            }
        }
    }
    timer_mod_ns(s->res_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
}

/* GX9 RTOS tick = SGI14 (descriptor 0x0617F750 self-pointer, [+4]=14).  The
 * real generator (0x90121000/0x90122000) lands in the DDR high alias = plain
 * RAM, so the firmware "starts" it but no SGI14 is ever produced -> the
 * scheduler WFI-starves (0x03F6DD12).  GX9 has no reschedule IPI (SGI0-13 are
 * bx lr stubs); cross-core handoff is consumed at IRQ exit when should-run !=
 * current.  Injecting the firmware's own tick (SGI14) drives both. */
static bool pvc02v_rtos_tick_live(void)
{
    uint32_t self = 0, sgi = 0;

    address_space_read(&address_space_memory, PVC02V_TICK_DESC,
                       MEMTXATTRS_UNSPECIFIED, &self, 4);
    address_space_read(&address_space_memory, PVC02V_TICK_DESC + 0x474,
                       MEMTXATTRS_UNSPECIFIED, &sgi, 4);
    return self == PVC02V_TICK_DESC && sgi == PVC02V_TICK_SGI;
}

static void pvc02v_sched_tickle(void *opaque)
{
    PVC02VState *s = opaque;
    /* filter0, CPUTargetList=0b0111 (cores 0/1/2; core 3 powered-off), SGI14 */
    uint32_t sgir = 0x00070000u | PVC02V_TICK_SGI;
    CPUState *saved;

    if (pvc02v_rtos_tick_live() || pvc02v_irq_forward_live()) {
        /* gic_dist_writeb dereferences current_cpu (NULL in main-loop
         * callbacks) for num_cpu>1; borrow cpu0's identity. */
        saved = current_cpu;
        current_cpu = first_cpu;
        address_space_write(&address_space_memory, PVC02V_GIC_DIST + 0xf00,
                            MEMTXATTRS_UNSPECIFIED, &sgir, 4);
        current_cpu = saved;
    }
    timer_mod_ns(s->sched_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
}

static void pvc02v_pc_dump(void *opaque)
{
    PVC02VState *s = opaque;
    CPUARMState *e = &s->cpus[0]->env;
    fprintf(stderr, "PCTRACE pc=%x sp=%x lr=%x r0=%x r1=%x r2=%x r3=%x cpsr=%x\n",
            e->regs[15], e->regs[13], e->regs[14],
            e->regs[0], e->regs[1], e->regs[2], e->regs[3], cpsr_read(e));
    if (getenv("PVC02V_SMP_TRACE")) {
        int n;
        for (n = 1; n < 4 && s->cpus[n]; n++) {
            CPUARMState *e2 = &s->cpus[n]->env;
            fprintf(stderr, "  CPU%d pc=%x sp=%x cpsr=%x halted=%d\n",
                    n, e2->regs[15], e2->regs[13], cpsr_read(e2),
                    CPU(s->cpus[n])->halted);
        }
    }
    timer_mod_ns(s->pc_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
}

static void pvc02v_class_init(ObjectClass *oc, void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    mc->desc = "Panasonic LUMIX DC-GX9 (pvc02v)";
    mc->init = pvc02v_init;
    // mc->reset = pvc02v_reset;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a7");
    mc->max_cpus = PVC02V_MAX_CPUS;
    mc->min_cpus = 1;
    mc->default_cpus = 1;
    mc->default_ram_size = PVC02V_RAM_SIZE;
    mc->no_parallel = 1;
}

static const TypeInfo pvc02v_type = {
    .name = TYPE_PVC02V_MACHINE,
    .parent = TYPE_MACHINE,
    .class_init = pvc02v_class_init,
    .instance_size = sizeof(PVC02VState),
};

static void pvc02v_register_types(void)
{
    type_register_static(&pvc02v_type);
}

type_init(pvc02v_register_types);
