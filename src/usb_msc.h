#pragma once

#include <stdint.h>

typedef enum {
    BOOT_EXPORT_OK,
    BOOT_EXPORT_BUSY,
    BOOT_EXPORT_PROTECTED,
    BOOT_EXPORT_INVALID,
    BOOT_EXPORT_STORAGE_ERROR,
    BOOT_EXPORT_NO_SPACE,
    BOOT_EXPORT_VERIFY_ERROR,
} boot_export_result_t;

typedef void (*boot_export_progress_fn_t)(uint8_t percent);

void usb_msc_init(void);
void usb_msc_set_enabled(uint8_t enabled);
void usb_msc_poll(void);
uint8_t usb_msc_store_screenshot(void);
// Renders `len` bytes of a file starting at `offset`; returns 0 on failure.
typedef uint8_t (*usb_msc_render_fn_t)(uint32_t offset, uint8_t *dst, uint16_t len);
// Store a numbered file PPPPnn.EXT (e.g. "WAV_", "CSV") on the internal drive.
uint8_t usb_msc_store_file(const char prefix[4], const char ext[3], uint32_t size, usb_msc_render_fn_t render);
// nn of the XXX_nn file the last successful usb_msc_store_file() wrote.
uint8_t usb_msc_saved_index(void);
boot_export_result_t usb_msc_export_bootloader(const char *version,
                                               boot_export_progress_fn_t progress);
// ---- CDC ACM virtual serial port (composite with the mass-storage drive) ----
uint8_t usb_cdc_connected(void);
// Non-blocking: copies up to `max` received bytes.
uint16_t usb_cdc_read(uint8_t *dst, uint16_t max);
// Blocking with timeout: queues `len` bytes for the host. Returns 0 if the host
// is gone or stopped reading.
uint8_t usb_cdc_write(const uint8_t *src, uint16_t len);
// Waits until everything queued has been sent.
uint8_t usb_cdc_flush(void);
void USB_LP_CAN1_RX0_IRQHandler(void);
