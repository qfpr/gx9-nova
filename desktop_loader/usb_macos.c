/* Native macOS IOKit USB backend (zero libusb dependency; supports arm64 + x86_64 Universal 2) */

#include "gx9_usb.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct gx9_usb_s {
    IOUSBDeviceInterface182   **dev;
    IOUSBInterfaceInterface300 **intf;
    UInt8                       pipe_out;
    UInt8                       pipe_in;
};

void gx9_console_init(void) {
    /* macOS Terminal is UTF-8 by default */
}

const char *gx9_platform_name(void) {
#if defined(__aarch64__) || defined(__arm64__)
    return "macOS Universal (arm64)";
#elif defined(__x86_64__)
    return "macOS Universal (x86_64)";
#else
    return "macOS";
#endif
}

const char *gx9_driver_hint(void) {
    return "提示: macOS 原生通过 IOKit 直连相机，无需安装 libusb 或任何驱动。\n"
           "若无法打开设备，请确认没有打开「照片 / 图像捕捉 / Lightroom」等占用相机的软件。";
}

void gx9_sleep_ms(unsigned int ms) {
    usleep(ms * 1000u);
}

static void close_partial(gx9_usb_t *u) {
    if (!u) return;
    if (u->intf) {
        (*u->intf)->USBInterfaceClose(u->intf);
        (*u->intf)->Release(u->intf);
        u->intf = NULL;
    }
    if (u->dev) {
        (*u->dev)->USBDeviceClose(u->dev);
        (*u->dev)->Release(u->dev);
        u->dev = NULL;
    }
    free(u);
}

gx9_usb_t *gx9_usb_open(char *err, size_t err_sz) {
    CFMutableDictionaryRef matching = IOServiceMatching(kIOUSBDeviceClassName);
    if (!matching) {
        snprintf(err, err_sz, "IOServiceMatching failed");
        return NULL;
    }

    SInt32 vid = (SInt32)GX9_USB_VID;
    SInt32 pid = (SInt32)GX9_USB_PID;
    CFNumberRef cfVid = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &vid);
    CFNumberRef cfPid = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &pid);
    CFDictionarySetValue(matching, CFSTR(kUSBVendorID), cfVid);
    CFDictionarySetValue(matching, CFSTR(kUSBProductID), cfPid);
    CFRelease(cfVid);
    CFRelease(cfPid);

    io_iterator_t iter = 0;
    kern_return_t kr = IOServiceGetMatchingServices(0, matching, &iter);
    if (kr != KERN_SUCCESS) {
        snprintf(err, err_sz, "IOServiceGetMatchingServices failed (0x%08x)", (unsigned)kr);
        return NULL;
    }

    io_service_t usbDev = IOIteratorNext(iter);
    IOObjectRelease(iter);
    if (!usbDev) {
        snprintf(err, err_sz, "未发现松下 GX9 工程模式设备 (04DA:2370)");
        return NULL;
    }

    IOCFPlugInInterface **plugIn = NULL;
    SInt32 score = 0;
    kr = IOCreatePlugInInterfaceForService(usbDev, kIOUSBDeviceUserClientTypeID,
                                           kIOCFPlugInInterfaceID, &plugIn, &score);
    IOObjectRelease(usbDev);
    if (kr != KERN_SUCCESS || !plugIn) {
        snprintf(err, err_sz, "IOCreatePlugInInterfaceForService(device) failed (0x%08x)", (unsigned)kr);
        return NULL;
    }

    gx9_usb_t *u = (gx9_usb_t *)calloc(1, sizeof(*u));
    if (!u) {
        (*plugIn)->Release(plugIn);
        snprintf(err, err_sz, "Out of memory");
        return NULL;
    }

    HRESULT hr = (*plugIn)->QueryInterface(plugIn,
                                           CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID182),
                                           (LPVOID *)&u->dev);
    (*plugIn)->Release(plugIn);
    if (hr != 0 || !u->dev) {
        snprintf(err, err_sz, "QueryInterface(IOUSBDeviceInterface) failed");
        close_partial(u);
        return NULL;
    }

    kr = (*u->dev)->USBDeviceOpen(u->dev);
    if (kr != KERN_SUCCESS) {
        snprintf(err, err_sz, "USBDeviceOpen failed (0x%08x) — 请关闭占用相机的程序", (unsigned)kr);
        close_partial(u);
        return NULL;
    }

    UInt8 curCfg = 0;
    if ((*u->dev)->GetConfiguration(u->dev, &curCfg) == KERN_SUCCESS && curCfg == 0) {
        IOUSBConfigurationDescriptorPtr cfgDesc = NULL;
        if ((*u->dev)->GetConfigurationDescriptorPtr(u->dev, 0, &cfgDesc) == KERN_SUCCESS && cfgDesc) {
            (*u->dev)->SetConfiguration(u->dev, cfgDesc->bConfigurationValue);
        }
    }

    IOUSBFindInterfaceRequest ifReq;
    ifReq.bInterfaceClass    = kIOUSBFindInterfaceDontCare;
    ifReq.bInterfaceSubClass = kIOUSBFindInterfaceDontCare;
    ifReq.bInterfaceProtocol = kIOUSBFindInterfaceDontCare;
    ifReq.bAlternateSetting  = kIOUSBFindInterfaceDontCare;

    io_iterator_t ifIter = 0;
    kr = (*u->dev)->CreateInterfaceIterator(u->dev, &ifReq, &ifIter);
    if (kr != KERN_SUCCESS) {
        snprintf(err, err_sz, "CreateInterfaceIterator failed (0x%08x)", (unsigned)kr);
        close_partial(u);
        return NULL;
    }

    io_service_t usbIntf = IOIteratorNext(ifIter);
    IOObjectRelease(ifIter);
    if (!usbIntf) {
        snprintf(err, err_sz, "未找到 USB 工程接口 0");
        close_partial(u);
        return NULL;
    }

    plugIn = NULL;
    kr = IOCreatePlugInInterfaceForService(usbIntf, kIOUSBInterfaceUserClientTypeID,
                                           kIOCFPlugInInterfaceID, &plugIn, &score);
    IOObjectRelease(usbIntf);
    if (kr != KERN_SUCCESS || !plugIn) {
        snprintf(err, err_sz, "IOCreatePlugInInterfaceForService(interface) failed (0x%08x)", (unsigned)kr);
        close_partial(u);
        return NULL;
    }

    hr = (*plugIn)->QueryInterface(plugIn,
                                   CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID300),
                                   (LPVOID *)&u->intf);
    (*plugIn)->Release(plugIn);
    if (hr != 0 || !u->intf) {
        snprintf(err, err_sz, "QueryInterface(IOUSBInterfaceInterface300) failed");
        close_partial(u);
        return NULL;
    }

    kr = (*u->intf)->USBInterfaceOpen(u->intf);
    if (kr != KERN_SUCCESS) {
        snprintf(err, err_sz, "USBInterfaceOpen failed (0x%08x)", (unsigned)kr);
        close_partial(u);
        return NULL;
    }

    UInt8 numEps = 0;
    kr = (*u->intf)->GetNumEndpoints(u->intf, &numEps);
    if (kr != KERN_SUCCESS) {
        snprintf(err, err_sz, "GetNumEndpoints failed (0x%08x)", (unsigned)kr);
        close_partial(u);
        return NULL;
    }

    for (UInt8 pipeRef = 1; pipeRef <= numEps; pipeRef++) {
        UInt8 dir = 0, num = 0, xferType = 0, interval = 0;
        UInt16 maxPkt = 0;
        if ((*u->intf)->GetPipeProperties(u->intf, pipeRef, &dir, &num, &xferType, &maxPkt, &interval) == KERN_SUCCESS) {
            if (xferType == kUSBBulk) {
                if (dir == kUSBOut && num == (GX9_USB_EP_OUT & 0x0Fu)) {
                    u->pipe_out = pipeRef;
                } else if (dir == kUSBIn && num == (GX9_USB_EP_IN & 0x0Fu)) {
                    u->pipe_in = pipeRef;
                }
            }
        }
    }

    if (u->pipe_out == 0 || u->pipe_in == 0) {
        snprintf(err, err_sz, "未找到 0x01/0x82 Bulk 端点 (out=%u, in=%u)", u->pipe_out, u->pipe_in);
        close_partial(u);
        return NULL;
    }

    return u;
}

void gx9_usb_close(gx9_usb_t *u) {
    close_partial(u);
}

int gx9_usb_control_out(gx9_usb_t *u, uint16_t wIndex, char *err, size_t err_sz) {
    IOUSBDevRequestTO req;
    memset(&req, 0, sizeof(req));
    req.bmRequestType     = 0x40;
    req.bRequest          = 0;
    req.wValue            = 0;
    req.wIndex            = wIndex;
    req.wLength           = 0;
    req.pData             = NULL;
    req.noDataTimeout     = GX9_USB_TIMEOUT_MS;
    req.completionTimeout = GX9_USB_TIMEOUT_MS;

    IOReturn kr = (*u->dev)->DeviceRequestTO(u->dev, &req);
    if (kr != kIOReturnSuccess) {
        kr = (*u->intf)->ControlRequestTO(u->intf, 0, &req);
    }
    if (kr != kIOReturnSuccess) {
        snprintf(err, err_sz, "DeviceRequestTO(wIndex=%u) failed (0x%08x)", wIndex, (unsigned)kr);
        return -1;
    }
    return 0;
}

int gx9_usb_bulk_write(gx9_usb_t *u, const uint8_t *buf, size_t len, char *err, size_t err_sz) {
    IOReturn kr = (*u->intf)->WritePipeTO(u->intf, u->pipe_out, (void *)buf,
                                          (UInt32)len, GX9_USB_TIMEOUT_MS, GX9_USB_TIMEOUT_MS);
    if (kr != kIOReturnSuccess) {
        snprintf(err, err_sz, "WritePipeTO failed (0x%08x)", (unsigned)kr);
        return -1;
    }
    return 0;
}

int gx9_usb_bulk_read(gx9_usb_t *u, uint8_t *buf, size_t len, char *err, size_t err_sz) {
    size_t off = 0;
    while (off < len) {
        UInt32 n = (UInt32)(len - off);
        IOReturn kr = (*u->intf)->ReadPipeTO(u->intf, u->pipe_in, buf + off,
                                             &n, GX9_USB_TIMEOUT_MS, GX9_USB_TIMEOUT_MS);
        if (kr != kIOReturnSuccess || n == 0) {
            snprintf(err, err_sz, "ReadPipeTO failed (0x%08x, %zu/%zu)", (unsigned)kr, off, len);
            return -1;
        }
        off += (size_t)n;
    }
    return 0;
}
