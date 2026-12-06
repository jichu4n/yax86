#include "usb_storage_screen.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "disk_image.h"
#include "display.h"
#include "runtime_log.h"
#include "shared/fs/fs_fatfs.h"
#include "shared/ui/box.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/list_box.h"
#include "status_bar.h"
#include "text.h"
#include "usb_storage.h"
#include "usb_storage_active_screen.h"

typedef enum USBItem {
  kUSBCard = 0,
  kUSBImage,
  kNumUSBItems,
} USBItem;

static const BoxItem kUSBItems[kNumUSBItems] = {
    [kUSBCard] = {"Entire SD card", false},
    [kUSBImage] = {"Disk image", true},
};

extern const Screen kUSBStorageScreen;

// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;
// The parent's: shared file browser state and flag set once exporting has
// ended.
static FileBrowser* g_browser;
static bool* g_did_export;
// Whether exporting has ended, which the active screen sets.
static bool g_did_stop;
// The image found in the browser, empty for none, and its size.
static char g_found_path[kFSMaxPath + 1];
static uint32_t g_found_size;
// The disk image on USB, while one is, and its path.
static DiskImage g_image;
static char g_image_path[kFSMaxPath + 1];

ScreenResult USBStorageScreenOpen(FileBrowser* browser, bool* did_export) {
  g_browser = browser;
  g_did_export = did_export;
  g_list_box.selected = kUSBCard;
  return ScreenOpen(&kUSBStorageScreen);
}

// Export the entire SD card: the card is unmounted first, as nothing here
// may touch it while the host has it.
static ScreenResult ShareCard(void) {
  DiskImageUnmountCard();
  UsbStorageExportCard();
  g_did_stop = false;
  SYSTEM_INFO("usb_card_exported");
  return USBStorageActiveScreenOpen(NULL, &g_did_stop);
}

// Export the disk image found in the browser, the card staying mounted to
// read it through; or say why it could not be, back in the browser.
// Kept out of line, so that its message is on core 0's stack only while it
// runs.
static __noinline ScreenResult ShareImage(void) {
  FSCopyPath(g_found_path, g_image_path);
  const DiskImageStatus status =
      DiskImageOpen(&g_image, g_image_path, g_found_size);
  if (status != kDiskImageOpen) {
    char name[kDiskImageNameLength + 1];
    DiskImageName(g_image_path, name);
    char message[kTextColumns + 1];
    snprintf(
        message, sizeof(message), "Could not open %s: %s", name,
        DiskImageDescribeStatus(status));
    StatusBarSetProblem(message);
    SYSTEM_WARN(
        "usb_image_not_exported", Y_LOG_STRING("path", g_image_path),
        Y_LOG_STRING("error", DiskImageDescribeStatus(status)));
    return BrowserScreenReopen();
  }
  UsbStorageExportImage(&g_image);
  g_did_stop = false;
  SYSTEM_INFO("usb_image_exported", Y_LOG_STRING("path", g_image_path));
  return USBStorageActiveScreenOpen(&g_image, &g_did_stop);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumUSBItems)) {
    case kListBoxActionSelect:
      if (g_list_box.selected == kUSBImage) {
        const BrowserScreenConfig config = {
            .browser = g_browser,
            .images = kFileBrowserEither,
            .folder = "yax86",
            .current = NULL,
            .in_drives = NULL,
            .ensure_mounted = DiskImageEnsureCardMounted,
            .hint = NULL,
            .path = g_found_path,
            .size = &g_found_size,
        };
        return BrowserScreenOpen(&config);
      }
      return ShareCard();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

// Back from exporting, which has ended, or from the browser, with an image
// found or none.
static ScreenResult OnResume(void) {
  if (g_did_stop) {
    g_did_stop = false;
    *g_did_export = true;
    return ScreenBack();
  }
  if (g_found_path[0] != '\0') {
    return ShareImage();
  }
  return ScreenStays();
}

static void OnDraw(DisplayBox* box) {
  ListBoxDrawItems(
      box, "USB mass storage", (const char* const[]){"Export to the host:"}, 1,
      kUSBItems, kNumUSBItems, g_list_box.selected, true);
}

static const char* Hint(void) { return kListBoxHint; }

static const char* PageName(void) { return "usb_storage"; }

const Screen kUSBStorageScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
