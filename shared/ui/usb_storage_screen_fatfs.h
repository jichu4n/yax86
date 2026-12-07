// USB mass storage screens: choose to export the entire SD card or a disk
// image found in the file browser, display live export status and transfer
// counts (refreshed every second), and confirm before disconnecting a volume
// the host has not ejected.
#ifndef YAX86_SHARED_UI_USB_STORAGE_SCREEN_FATFS_H
#define YAX86_SHARED_UI_USB_STORAGE_SCREEN_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/platform.h"
#include "shared/disk/disk_image_fatfs.h"
#include "shared/fs/fs_path.h"
#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Live status and transfer counters of the board's USB mass storage backend.
typedef struct USBStorageStats {
  // Whether anything is exported, and the image's path if that is what is
  // exported (NULL for the entire SD card).
  bool is_exporting;
  const char* image_path;
  // Whether a USB host has the device configured.
  bool is_connected;
  // Whether the host has seen the volume since it was exported (answered ready
  // to TEST UNIT READY), which it does when mounting.
  bool was_seen;
  // Whether the host has ejected the volume via START STOP UNIT.
  bool was_ejected;
  uint32_t num_blocks_read;
  uint32_t num_blocks_written;
  // Microseconds spent reading and writing the underlying storage.
  uint64_t read_us;
  uint64_t write_us;
  // Storage I/O or out-of-range errors.
  uint32_t num_errors;
} USBStorageStats;

// Caller-owned storage for the exported disk image and its path, allowing
// boards with scarce internal SRAM to place it in external RAM.
typedef struct USBStorageScreenState {
  DiskImage image;
  char image_path[kFSMaxPath + 1];
} USBStorageScreenState;

typedef struct USBStorageScreenConfig {
  // Caller-owned state kept alive while USB mass storage is open.
  USBStorageScreenState* state;
  // Unmount the FAT volume before exporting the entire SD card so nothing
  // touches the card while the host owns its blocks.
  void (*unmount_card)(void* context);
  // Total 512-byte blocks on the SD card, for the active screen's size label.
  uint32_t (*card_num_blocks)(void* context);
  // Start exporting the entire SD card, or an opened DiskImage. Return false
  // if exporting could not start.
  bool (*export_card)(void* context);
  bool (*export_image)(DiskImage* image, void* context);
  // Stop exporting; called before closing an exported DiskImage.
  void (*stop_exporting)(void* context);
  // Current USB export state and counters.
  USBStorageStats (*get_stats)(void* context);
  // Monotonic microsecond clock, for the 1-second refresh and DiskImage timing.
  uint64_t (*now_us)(void);
  // Optional callback to show a problem message on the status row.
  void (*set_problem)(const char* problem, void* context);
  // Optional logger and module for usb_card_exported, usb_image_exported,
  // usb_image_not_exported, and usb_returned events.
  YLogger* logger;
  const YLogModule* log_module;
  void* context;
  // Set to true once exporting has ended and the screen goes back, telling the
  // launcher to remount/re-read the card. Must outlive the screen.
  bool* did_export;
} USBStorageScreenConfig;

// Open the USB mass storage chooser screen.
ScreenResult USBStorageScreenOpen(const USBStorageScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_USB_STORAGE_SCREEN_FATFS_H
