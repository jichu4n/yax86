// On-demand USB OTG mass storage (composite CDC + MSC) for the T-Deck Plus.
//
// During normal boot, launcher and emulation, the ESP32-S3's internal USB PHY
// stays routed to the built-in USB Serial/JTAG controller so esptool flashing
// and debug.ts work with zero USB stack overhead. Only while exporting the SD
// card or a disk image does this switch the internal PHY to USB OTG (TinyUSB
// composite CDC + MSC, keeping the debug console reachable on CDC) and hand it
// back to USB Serial/JTAG when exporting stops.
//
// All calls run on the startup task while the launcher is open, so FatFs,
// sdcard.c's DMA bounce buffer, and TinyUSB remain strictly single-threaded.
#ifndef YAX86_TDECK_USB_STORAGE_H
#define YAX86_TDECK_USB_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/disk/disk_image_fatfs.h"
#include "shared/ui/usb_storage_screen_fatfs.h"

// Switch the internal USB PHY to USB OTG and export the entire SD card (which
// the caller has already unmounted). Returns false if USB OTG could not start.
bool UsbStorageExportCard(void);

// Switch the internal USB PHY to USB OTG and export an open disk image (whose
// size is a whole number of 512-byte sectors). Returns false if USB OTG could
// not start.
bool UsbStorageExportImage(DiskImage* image);

// Stop exporting, tear down TinyUSB, switch the internal USB PHY back to USB
// Serial/JTAG, and restore the USB Serial/JTAG console.
void UsbStorageStopExporting(void);

// Whether USB OTG mass storage is currently active.
bool UsbStorageIsExporting(void);

// Service TinyUSB events for up to max_ms milliseconds while exporting so USB
// block transfers run at full speed while keeping the launcher loop responsive.
void UsbStoragePoll(uint32_t max_ms);

USBStorageStats UsbStorageGetStats(void);

#endif  // YAX86_TDECK_USB_STORAGE_H
