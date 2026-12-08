// TinyUSB configuration for T-Deck on-demand USB OTG composite CDC + MSC
// (active only while exporting USB mass storage from the launcher).
#ifndef YAX86_TDECK_TUSB_CONFIG_H
#define YAX86_TDECK_TUSB_CONFIG_H

#include "esp_attr.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CFG_TUSB_MCU
#define CFG_TUSB_MCU OPT_MCU_ESP32S3
#endif

#define CFG_TUSB_OS OPT_OS_FREERTOS
#define CFG_TUSB_RHPORT0_MODE (OPT_MODE_DEVICE | OPT_MODE_FULL_SPEED)

#define CFG_TUD_ENABLED 1
#define CFG_TUD_MAX_SPEED OPT_MODE_FULL_SPEED

// Use DWC2 slave (FIFO) mode instead of DMA so TinyUSB endpoint buffers can
// live in PSRAM without taking scarce internal DIRAM.
#define CFG_TUD_DWC2_SLAVE_ENABLE 1
#define CFG_TUD_DWC2_DMA_ENABLE 0

#define CFG_TUSB_MEM_SECTION EXT_RAM_BSS_ATTR
#define CFG_TUSB_MEM_ALIGN __attribute__((aligned(4)))

#define CFG_TUD_ENDPOINT0_SIZE 64

#define CFG_TUD_CDC 1
#define CFG_TUD_MSC 1
#define CFG_TUD_HID 0
#define CFG_TUD_MIDI 0
#define CFG_TUD_VENDOR 0

#define CFG_TUD_CDC_RX_BUFSIZE 256
#define CFG_TUD_CDC_TX_BUFSIZE 512
#define CFG_TUD_CDC_EP_BUFSIZE 64

// 4 KB bulk buffer matches sdcard.c's 4 KB DMA bounce buffer (8 sectors) so
// each MSC read/write bounces in one SPI transfer while living in PSRAM.
#define CFG_TUD_MSC_EP_BUFSIZE 4096

#ifdef __cplusplus
}
#endif

#endif  // YAX86_TDECK_TUSB_CONFIG_H
