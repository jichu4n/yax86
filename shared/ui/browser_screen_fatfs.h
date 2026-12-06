// The file browser as a modal screen: finding a disk image on a FatFs volume,
// for whichever screen opened it. It goes into folders and up out of them.
// When an image is selected, it writes the image's path and size where its
// parent said, and goes back. What to do with the image is the parent's.
#ifndef YAX86_SHARED_UI_BROWSER_SCREEN_FATFS_H
#define YAX86_SHARED_UI_BROWSER_SCREEN_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/disk/floppy_fatfs.h"
#include "shared/fs/fs_path.h"
#include "shared/ui/file_browser_fatfs.h"
#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Default status-row key hint when BrowserScreenConfig.hint is NULL.
extern const char kBrowserScreenDefaultHint[];

typedef struct BrowserScreenConfig {
  // Caller-owned FileBrowser state (e.g. static SRAM or PSRAM). Must outlive
  // the screen.
  FileBrowser* browser;
  // Which images to list beside folders.
  FileBrowserImages images;
  // Folder to open in, relative to the volume root (empty or NULL for root).
  const char* folder;
  // Image selected if present in the folder, or NULL/empty for none. Must
  // outlive the screen.
  const char* current;
  // Images in the floppy drives, which their rows mark, or NULL when not
  // finding a floppy for a drive. An entry is NULL for an empty drive. Array
  // entries' strings must outlive the screen.
  const char* const* in_drives;
  // Optional callback called before each folder read to ensure FatFs is
  // mounted and ready. NULL means the volume is already mounted.
  bool (*ensure_mounted)(void);
  // Status-row key hint, or NULL for kBrowserScreenDefaultHint. Must outlive
  // the screen if non-NULL.
  const char* hint;
  // Output path buffer (at least kFSMaxPath + 1 bytes), cleared on open and
  // reopen and written when an image is selected. Must outlive the screen.
  char* path;
  // Optional output for the selected image's byte length. Must outlive the
  // screen if non-NULL.
  uint32_t* size;
} BrowserScreenConfig;

// Open the browser screen configured by config (which may live on the stack;
// its pointed-to buffers and strings must outlive the screen).
ScreenResult BrowserScreenOpen(const BrowserScreenConfig* config);

// Show the browser again as it was left, with its folder and entry selected:
// for a parent that could not use the image selected, so that another can be
// selected. Clears the output path buffer before reopening.
ScreenResult BrowserScreenReopen(void);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_BROWSER_SCREEN_FATFS_H
