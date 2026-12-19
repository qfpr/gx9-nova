/* Native Windows SetupAPI + WinUSB backend (zero external DLLs) */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <setupapi.h>
#include <winusb.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gx9_usb.h"

/* GUID_DEVINTERFACE_USB_DEVICE = {A5DCBF10-6530-11D2-901F-00C04FB951ED} */
static const GUID GX9_GUID_USB_DEVICE = {
    0xA5DCBF10u, 0x6530u, 0x11D2u,
    { 0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED }
};

struct gx9_usb_s {
    HANDLE                   hDev;
    WINUSB_INTERFACE_HANDLE  hUsb;
};

void gx9_console_init(void) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
}

const char *gx9_platform_name(void) {
#if defined(_M_ARM64) || defined(__aarch64__)
    return "Windows (ARM64)";
#else
    return "Windows (x64)";
#endif
}

const char *gx9_driver_hint(void) {
    return "Windows 首次使用驱动提示 (仅需设置一次):\n"
           "  1. 下载免费开源工具 Zadig (https://zadig.akeo.ie/)\n"
           "  2. 相机进入工程模式插上电脑后，打开 Zadig -> Options -> List All Devices\n"
           "  3. 选择 VID 04DA / PID 2370 (LUMIX / DMC-GX9)，将驱动替换为 WinUSB 后点击 Install Driver\n"
           "  4. 完成后双击本程序即可一键纯内存引导！";
}

void gx9_sleep_ms(unsigned int ms) {
    Sleep(ms);
}

static int contains_ci(const char *hay, const char *needle) {
    size_t nlen = strlen(needle);
    if (nlen == 0) return 1;
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return 1;
    }
    return 0;
}

static int find_gx9_device_path(char *out_path, size_t out_sz) {
    HDEVINFO info = SetupDiGetClassDevsA(&GX9_GUID_USB_DEVICE, NULL, NULL,
                                         DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (info == INVALID_HANDLE_VALUE) return -1;

    int found = 0;
    SP_DEVICE_INTERFACE_DATA ifData;
    ifData.cbSize = sizeof(ifData);

    for (DWORD idx = 0; SetupDiEnumDeviceInterfaces(info, NULL, &GX9_GUID_USB_DEVICE, idx, &ifData); idx++) {
        DWORD reqSize = 0;
        SetupDiGetDeviceInterfaceDetailA(info, &ifData, NULL, 0, &reqSize, NULL);
        if (reqSize == 0) continue;

        PSP_DEVICE_INTERFACE_DETAIL_DATA_A detail = (PSP_DEVICE_INTERFACE_DETAIL_DATA_A)malloc(reqSize);
        if (!detail) continue;
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);

        if (SetupDiGetDeviceInterfaceDetailA(info, &ifData, detail, reqSize, NULL, NULL)) {
            if (contains_ci(detail->DevicePath, "vid_04da&pid_2370")) {
                snprintf(out_path, out_sz, "%s", detail->DevicePath);
                found = 1;
                free(detail);
                break;
            }
        }
        free(detail);
    }

    SetupDiDestroyDeviceInfoList(info);
    return found ? 0 : -1;
}

gx9_usb_t *gx9_usb_open(char *err, size_t err_sz) {
    char path[512] = {0};
    if (find_gx9_device_path(path, sizeof(path)) != 0) {
        snprintf(err, err_sz, "未发现松下 GX9 工程模式设备 (04DA:2370)");
        return NULL;
    }

    HANDLE hDev = CreateFileA(path,
                              GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED,
                              NULL);
    if (hDev == INVALID_HANDLE_VALUE) {
        DWORD le = GetLastError();
        snprintf(err, err_sz, "无法打开 USB 设备句柄 (Win32 err=%lu) — 请确认已用 Zadig 绑定 WinUSB 驱动", (unsigned long)le);
        return NULL;
    }

    WINUSB_INTERFACE_HANDLE hUsb = NULL;
    if (!WinUsb_Initialize(hDev, &hUsb)) {
        DWORD le = GetLastError();
        CloseHandle(hDev);
        snprintf(err, err_sz, "WinUsb_Initialize 失败 (Win32 err=%lu) — 请用 Zadig 将 04DA:2370 驱动替换为 WinUSB", (unsigned long)le);
        return NULL;
    }

    ULONG timeout = GX9_USB_TIMEOUT_MS;
    WinUsb_SetPipePolicy(hUsb, GX9_USB_EP_OUT, PIPE_TRANSFER_TIMEOUT, sizeof(timeout), &timeout);
    WinUsb_SetPipePolicy(hUsb, GX9_USB_EP_IN,  PIPE_TRANSFER_TIMEOUT, sizeof(timeout), &timeout);

    gx9_usb_t *u = (gx9_usb_t *)calloc(1, sizeof(*u));
    if (!u) {
        WinUsb_Free(hUsb);
        CloseHandle(hDev);
        snprintf(err, err_sz, "Out of memory");
        return NULL;
    }
    u->hDev = hDev;
    u->hUsb = hUsb;
    return u;
}

void gx9_usb_close(gx9_usb_t *u) {
    if (!u) return;
    if (u->hUsb) WinUsb_Free(u->hUsb);
    if (u->hDev && u->hDev != INVALID_HANDLE_VALUE) CloseHandle(u->hDev);
    free(u);
}

int gx9_usb_control_out(gx9_usb_t *u, uint16_t wIndex, char *err, size_t err_sz) {
    WINUSB_SETUP_PACKET pkt;
    pkt.RequestType = 0x40;
    pkt.Request     = 0;
    pkt.Value       = 0;
    pkt.Index       = wIndex;
    pkt.Length      = 0;

    ULONG xfer = 0;
    if (!WinUsb_ControlTransfer(u->hUsb, pkt, NULL, 0, &xfer, NULL)) {
        snprintf(err, err_sz, "WinUsb_ControlTransfer(wIndex=%u) failed (err=%lu)",
                 wIndex, (unsigned long)GetLastError());
        return -1;
    }
    return 0;
}

int gx9_usb_bulk_write(gx9_usb_t *u, const uint8_t *buf, size_t len, char *err, size_t err_sz) {
    size_t off = 0;
    while (off < len) {
        ULONG xfer = 0;
        if (!WinUsb_WritePipe(u->hUsb, GX9_USB_EP_OUT, (PUCHAR)(buf + off),
                              (ULONG)(len - off), &xfer, NULL) || xfer == 0) {
            snprintf(err, err_sz, "WinUsb_WritePipe failed (err=%lu)", (unsigned long)GetLastError());
            return -1;
        }
        off += (size_t)xfer;
    }
    return 0;
}

int gx9_usb_bulk_read(gx9_usb_t *u, uint8_t *buf, size_t len, char *err, size_t err_sz) {
    size_t off = 0;
    while (off < len) {
        ULONG xfer = 0;
        if (!WinUsb_ReadPipe(u->hUsb, GX9_USB_EP_IN, (PUCHAR)(buf + off),
                             (ULONG)(len - off), &xfer, NULL) || xfer == 0) {
            snprintf(err, err_sz, "WinUsb_ReadPipe failed (%zu/%zu, err=%lu)",
                     off, len, (unsigned long)GetLastError());
            return -1;
        }
        off += (size_t)xfer;
    }
    return 0;
}
