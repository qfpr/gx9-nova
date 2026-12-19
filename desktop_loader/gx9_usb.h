#ifndef GX9_USB_H
#define GX9_USB_H

#include <stddef.h>
#include <stdint.h>

#define GX9_USB_VID        0x04DAu
#define GX9_USB_PID        0x2370u
#define GX9_USB_EP_OUT     0x01u
#define GX9_USB_EP_IN      0x82u
#define GX9_USB_TIMEOUT_MS 1500u

typedef struct gx9_usb_s gx9_usb_t;

gx9_usb_t *gx9_usb_open(char *err, size_t err_sz);
void       gx9_usb_close(gx9_usb_t *u);
int        gx9_usb_control_out(gx9_usb_t *u, uint16_t wIndex, char *err, size_t err_sz);
int        gx9_usb_bulk_write(gx9_usb_t *u, const uint8_t *buf, size_t len, char *err, size_t err_sz);
int        gx9_usb_bulk_read(gx9_usb_t *u, uint8_t *buf, size_t len, char *err, size_t err_sz);
void       gx9_sleep_ms(unsigned int ms);
void       gx9_console_init(void);
const char *gx9_platform_name(void);
const char *gx9_driver_hint(void);

#endif /* GX9_USB_H */
