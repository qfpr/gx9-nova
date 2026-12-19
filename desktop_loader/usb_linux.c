/* Native Linux usbdevfs backend (zero libusb dependency; compiles statically with musl) */

#define _DEFAULT_SOURCE
#include "gx9_usb.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

struct gx9_usb_s {
    int fd;
    int claimed;
};

void gx9_console_init(void) {
    /* Linux terminals are UTF-8 by default */
}

const char *gx9_platform_name(void) {
#if defined(__aarch64__)
    return "Linux (aarch64 static)";
#elif defined(__x86_64__)
    return "Linux (x86_64 static)";
#else
    return "Linux";
#endif
}

const char *gx9_driver_hint(void) {
    return "提示: Linux 原生通过 /dev/bus/usb 直连相机，无需安装 libusb。\n"
           "若提示权限不足 (Permission denied)，请使用 sudo 运行，或添加 udev 规则：\n"
           "  echo 'SUBSYSTEM==\"usb\", ATTR{idVendor}==\"04da\", ATTR{idProduct}==\"2370\", MODE=\"0666\"' | sudo tee /etc/udev/rules.d/99-lumix-gx9.rules\n"
           "  sudo udevadm control --reload-rules && sudo udevadm trigger";
}

void gx9_sleep_ms(unsigned int ms) {
    usleep(ms * 1000u);
}

static int read_sysfs_str(const char *dir, const char *file, char *out, size_t out_sz) {
    char path[512];
    int n = snprintf(path, sizeof(path), "%s/%s", dir, file);
    if (n <= 0 || (size_t)n >= sizeof(path)) return -1;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(out, (int)out_sz, f)) {
        fclose(f);
        return -1;
    }
    fclose(f);
    size_t len = strlen(out);
    while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r' || out[len - 1] == ' ')) {
        out[--len] = '\0';
    }
    return 0;
}

static int hex_eq(const char *s, unsigned expected) {
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 16);
    return (end != s && *end == '\0' && v == expected);
}

gx9_usb_t *gx9_usb_open(char *err, size_t err_sz) {
    DIR *d = opendir("/sys/bus/usb/devices");
    if (!d) {
        snprintf(err, err_sz, "Cannot open /sys/bus/usb/devices: %s", strerror(errno));
        return NULL;
    }

    char devpath[128] = {0};
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char sysdir[384];
        snprintf(sysdir, sizeof(sysdir), "/sys/bus/usb/devices/%s", de->d_name);
        char vid[32], pid[32], bus[32], dev[32];
        if (read_sysfs_str(sysdir, "idVendor", vid, sizeof(vid)) != 0) continue;
        if (read_sysfs_str(sysdir, "idProduct", pid, sizeof(pid)) != 0) continue;
        if (!hex_eq(vid, GX9_USB_VID) || !hex_eq(pid, GX9_USB_PID)) continue;
        if (read_sysfs_str(sysdir, "busnum", bus, sizeof(bus)) != 0) continue;
        if (read_sysfs_str(sysdir, "devnum", dev, sizeof(dev)) != 0) continue;
        snprintf(devpath, sizeof(devpath), "/dev/bus/usb/%03d/%03d", atoi(bus), atoi(dev));
        break;
    }
    closedir(d);

    if (devpath[0] == '\0') {
        snprintf(err, err_sz, "未发现松下 GX9 工程模式设备 (04DA:2370)");
        return NULL;
    }

    int fd = open(devpath, O_RDWR);
    if (fd < 0) {
        snprintf(err, err_sz, "无法打开 %s: %s", devpath, strerror(errno));
        return NULL;
    }

    struct usbdevfs_ioctl dis;
    memset(&dis, 0, sizeof(dis));
    dis.ifno = 0;
    dis.ioctl_code = USBDEVFS_DISCONNECT;
    dis.data = NULL;
    (void)ioctl(fd, USBDEVFS_IOCTL, &dis);

    unsigned int ifno = 0;
    if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &ifno) < 0) {
        snprintf(err, err_sz, "无法独占 USB 工程接口 0 (%s): %s", devpath, strerror(errno));
        close(fd);
        return NULL;
    }

    gx9_usb_t *u = (gx9_usb_t *)calloc(1, sizeof(*u));
    if (!u) {
        (void)ioctl(fd, USBDEVFS_RELEASEINTERFACE, &ifno);
        close(fd);
        snprintf(err, err_sz, "Out of memory");
        return NULL;
    }
    u->fd = fd;
    u->claimed = 1;
    return u;
}

void gx9_usb_close(gx9_usb_t *u) {
    if (!u) return;
    if (u->fd >= 0) {
        if (u->claimed) {
            unsigned int ifno = 0;
            (void)ioctl(u->fd, USBDEVFS_RELEASEINTERFACE, &ifno);
        }
        close(u->fd);
    }
    free(u);
}

int gx9_usb_control_out(gx9_usb_t *u, uint16_t wIndex, char *err, size_t err_sz) {
    struct usbdevfs_ctrltransfer ctrl;
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.bRequestType = 0x40;
    ctrl.bRequest     = 0;
    ctrl.wValue       = 0;
    ctrl.wIndex       = wIndex;
    ctrl.wLength      = 0;
    ctrl.timeout      = GX9_USB_TIMEOUT_MS;
    ctrl.data         = NULL;

    if (ioctl(u->fd, USBDEVFS_CONTROL, &ctrl) < 0) {
        snprintf(err, err_sz, "USBDEVFS_CONTROL(wIndex=%u) failed: %s", wIndex, strerror(errno));
        return -1;
    }
    return 0;
}

int gx9_usb_bulk_write(gx9_usb_t *u, const uint8_t *buf, size_t len, char *err, size_t err_sz) {
    size_t off = 0;
    while (off < len) {
        struct usbdevfs_bulktransfer bulk;
        memset(&bulk, 0, sizeof(bulk));
        bulk.ep      = GX9_USB_EP_OUT;
        bulk.len     = (unsigned int)(len - off);
        bulk.timeout = GX9_USB_TIMEOUT_MS;
        bulk.data    = (void *)(buf + off);
        int rc = ioctl(u->fd, USBDEVFS_BULK, &bulk);
        if (rc <= 0) {
            snprintf(err, err_sz, "USBDEVFS_BULK write failed: %s", strerror(errno));
            return -1;
        }
        off += (size_t)rc;
    }
    return 0;
}

int gx9_usb_bulk_read(gx9_usb_t *u, uint8_t *buf, size_t len, char *err, size_t err_sz) {
    size_t off = 0;
    while (off < len) {
        struct usbdevfs_bulktransfer bulk;
        memset(&bulk, 0, sizeof(bulk));
        bulk.ep      = GX9_USB_EP_IN;
        bulk.len     = (unsigned int)(len - off);
        bulk.timeout = GX9_USB_TIMEOUT_MS;
        bulk.data    = (void *)(buf + off);
        int rc = ioctl(u->fd, USBDEVFS_BULK, &bulk);
        if (rc <= 0) {
            snprintf(err, err_sz, "USBDEVFS_BULK read failed (%zu/%zu): %s", off, len, strerror(errno));
            return -1;
        }
        off += (size_t)rc;
    }
    return 0;
}
