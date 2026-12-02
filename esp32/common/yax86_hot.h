// Places the emulator's per-instruction hot path in IRAM.
//
// Force-included into the firmware's translation units so that it applies to
// the core without the core knowing anything about this target, as
// pico/common/yax86_hot.h does for the Pico. Code otherwise runs from flash
// through the ESP32-S3's instruction cache, which it shares the MSPI bus with
// PSRAM to fill.
//
// YAX86_ESP32_HOT_IN_IRAM is 0 to leave Y_HOT empty and run the whole core
// from flash, for measuring what the placement is worth.
#ifndef YAX86_ESP32_HOT_H
#define YAX86_ESP32_HOT_H

#include "esp_attr.h"

#ifndef YAX86_ESP32_HOT_IN_IRAM
#define YAX86_ESP32_HOT_IN_IRAM 1
#endif

#if YAX86_ESP32_HOT_IN_IRAM
#define Y_HOT IRAM_ATTR
#endif
// Internal SRAM on the data bus, not IRAM: data read a byte at a time does not
// belong on the instruction bus.
#define Y_HOT_DATA DRAM_ATTR

#endif  // YAX86_ESP32_HOT_H
