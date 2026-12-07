#include "shared/ui/usb_storage_screen_fatfs.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "shared/ui/box.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"

enum {
  kStatusRefreshUs = 1000 * 1000,
  kBytesPerBlock = 512,
  kBytesPerKB = 1024,
  kBytesPerMB = 1024 * 1024,
  kBytesPerGB = 1024 * 1024 * 1024,
  kProblemMessageLength = 80,
};

typedef enum USBMenuItem {
  kUSBItemCard = 0,
  kUSBItemImage,
  kNumUSBMenuItems,
} USBMenuItem;

static const BoxItem kUSBMenuItems[kNumUSBMenuItems] = {
    [kUSBItemCard] = {"Entire SD card", false},
    [kUSBItemImage] = {"Disk image", true},
};

static const BoxItem kActiveItems[] = {{"Disconnect", false}};

typedef enum DisconnectItem {
  kDisconnectCancel = 0,
  kDisconnectConfirm,
  kNumDisconnectItems,
} DisconnectItem;

static const BoxItem kDisconnectItems[kNumDisconnectItems] = {
    [kDisconnectCancel] = {"Cancel", false},
    [kDisconnectConfirm] = {"Disconnect anyway", false},
};

extern const Screen kUSBStorageScreen;
extern const Screen kUSBStorageActiveScreen;
extern const Screen kUSBStorageDisconnectScreen;

static USBStorageScreenConfig g_config;
static ListBox g_menu_list_box;
static ListBox g_active_list_box;
static ListBox g_disconnect_list_box;
static uint64_t g_refreshed_us;
static uint32_t g_found_size;
static bool g_is_exporting_image;
static bool g_did_stop;
static bool g_is_disconnect_confirmed;

#define USB_UI_INFO(...)                                          \
  do {                                                            \
    if (g_config.logger != NULL && g_config.log_module != NULL) { \
      Y_LOG(                                                      \
          g_config.logger, g_config.log_module, Y_LOG_LEVEL_INFO, \
          __VA_ARGS__);                                           \
    }                                                             \
  } while (0)

#define USB_UI_WARN(...)                                          \
  do {                                                            \
    if (g_config.logger != NULL && g_config.log_module != NULL) { \
      Y_LOG(                                                      \
          g_config.logger, g_config.log_module, Y_LOG_LEVEL_WARN, \
          __VA_ARGS__);                                           \
    }                                                             \
  } while (0)

static void ReportProblem(const char* message) {
  if (g_config.set_problem != NULL) {
    g_config.set_problem(message, g_config.context);
  }
}

static bool HostHasVolume(void) {
  const USBStorageStats stats = g_config.get_stats(g_config.context);
  return stats.is_connected && stats.was_seen && !stats.was_ejected;
}

static void FormatSize(uint64_t size, char* text, size_t length) {
  if (size >= kBytesPerGB) {
    snprintf(
        text, length, "%lu.%lu GB", (unsigned long)(size / kBytesPerGB),
        (unsigned long)(size % kBytesPerGB * 10 / kBytesPerGB));
  } else if (size >= kBytesPerMB) {
    snprintf(text, length, "%lu MB", (unsigned long)(size / kBytesPerMB));
  } else {
    snprintf(text, length, "%lu KB", (unsigned long)(size / kBytesPerKB));
  }
}

// ============================================================================
// Unsafe disconnect confirmation screen
// ============================================================================

static ScreenResult DisconnectOnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(
      &g_disconnect_list_box, event, kNumDisconnectItems)) {
    case kListBoxActionSelect:
      if (g_disconnect_list_box.selected == kDisconnectConfirm) {
        g_is_disconnect_confirmed = true;
      }
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void DisconnectOnDraw(Box* box) {
  ListBoxDrawItems(
      box, "Unsafe disconnect",
      (const char* const[]){
          "Not ejected by the host.",
          "Writes may still be pending.",
      },
      2, kDisconnectItems, kNumDisconnectItems, g_disconnect_list_box.selected,
      true);
}

static const char* ListHint(void) { return UIHintText(kUIHintList); }

static const char* DisconnectPageName(void) { return "usb_storage_disconnect"; }

const Screen kUSBStorageDisconnectScreen = {
    .on_key = DisconnectOnKey,
    .on_tick = NULL,
    .on_draw = DisconnectOnDraw,
    .on_resume = NULL,
    .hint = ListHint,
    .page_name = DisconnectPageName,
    .is_dirty = &g_disconnect_list_box.is_dirty,
};

// ============================================================================
// Active export screen
// ============================================================================

static ScreenResult StopSharing(void) {
  const USBStorageStats stats = g_config.get_stats(g_config.context);
  g_config.stop_exporting(g_config.context);
  if (g_is_exporting_image) {
    DiskImageClose(&g_config.state->image);
    g_is_exporting_image = false;
  }
  USB_UI_INFO(
      "usb_returned",
      Y_LOG_STRING("image", stats.image_path != NULL ? stats.image_path : ""),
      Y_LOG_BOOL("ejected", stats.was_ejected),
      Y_LOG_UINT("blocks_read", stats.num_blocks_read),
      Y_LOG_UINT("blocks_written", stats.num_blocks_written),
      Y_LOG_UINT("errors", stats.num_errors));
  g_did_stop = true;
  return ScreenBack();
}

static ScreenResult RequestDisconnect(void) {
  if (HostHasVolume()) {
    g_is_disconnect_confirmed = false;
    g_disconnect_list_box.selected = kDisconnectCancel;
    return ScreenOpen(&kUSBStorageDisconnectScreen);
  }
  return StopSharing();
}

static ScreenResult ActiveOnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_active_list_box, event, 1)) {
    case kListBoxActionSelect:
    case kListBoxActionBack:
      return RequestDisconnect();
    default:
      return ScreenStays();
  }
}

static ScreenResult ActiveOnResume(void) {
  if (g_is_disconnect_confirmed) {
    g_is_disconnect_confirmed = false;
    return StopSharing();
  }
  return ScreenStays();
}

static ScreenResult ActiveOnTick(void) {
  const uint64_t now_us = g_config.now_us();
  if (now_us - g_refreshed_us >= kStatusRefreshUs) {
    g_refreshed_us = now_us;
    g_active_list_box.is_dirty = true;
  }
  return ScreenStays();
}

static void ActiveOnDraw(Box* box) {
  const USBStorageStats stats = g_config.get_stats(g_config.context);
  const char* state = "Waiting for the host...";
  if (!stats.is_connected) {
    state = "No host connected.";
  } else if (stats.was_ejected) {
    state = "Ejected by the host.";
  } else if (stats.was_seen) {
    state = "Mounted by the host.";
  }
  char moved[64];
  snprintf(
      moved, sizeof(moved), "Read %lu KB, written %lu KB",
      (unsigned long)(stats.num_blocks_read / 2),
      (unsigned long)(stats.num_blocks_written / 2));
  char what[64];
  char size[16];
  if (g_is_exporting_image) {
    char name[kDiskImageNameLength + 1];
    DiskImageName(g_config.state->image_path, name);
    FormatSize(g_config.state->image.size, size, sizeof(size));
    snprintf(what, sizeof(what), "Exporting %s (%s).", name, size);
  } else {
    FormatSize(
        (uint64_t)g_config.card_num_blocks(g_config.context) * kBytesPerBlock,
        size, sizeof(size));
    snprintf(what, sizeof(what), "Exporting the SD card (%s).", size);
  }
  const char* const lines[] = {
      what,
      state,
      moved,
      HostHasVolume() ? "Eject it on the host first." : "",
  };
  ListBoxDrawItems(
      box, "USB mass storage", lines, sizeof(lines) / sizeof(lines[0]),
      kActiveItems, 1, g_active_list_box.selected, true);
}

static const char* ActiveHint(void) { return UIHintText(kUIHintDisconnect); }

static const char* ActivePageName(void) { return "usb_storage_active"; }

const Screen kUSBStorageActiveScreen = {
    .on_key = ActiveOnKey,
    .on_tick = ActiveOnTick,
    .on_draw = ActiveOnDraw,
    .on_resume = ActiveOnResume,
    .hint = ActiveHint,
    .page_name = ActivePageName,
    .is_dirty = &g_active_list_box.is_dirty,
};

// ============================================================================
// USB mass storage chooser screen
// ============================================================================

ScreenResult USBStorageScreenOpen(const USBStorageScreenConfig* config) {
  g_config = *config;
  g_menu_list_box.selected = kUSBItemCard;
  g_did_stop = false;
  g_is_exporting_image = false;
  g_config.state->image_path[0] = '\0';
  g_found_size = 0;
  return ScreenOpen(&kUSBStorageScreen);
}

static ScreenResult ShareCard(void) {
  g_config.unmount_card(g_config.context);
  if (!g_config.export_card(g_config.context)) {
    ReportProblem("Could not start USB mass storage.");
    USB_UI_WARN("usb_card_not_exported");
    return ScreenStays();
  }
  g_is_exporting_image = false;
  g_did_stop = false;
  g_active_list_box.selected = 0;
  g_refreshed_us = g_config.now_us();
  USB_UI_INFO("usb_card_exported");
  return ScreenOpen(&kUSBStorageActiveScreen);
}

static Y_NOINLINE ScreenResult ShareImage(void) {
  const DiskImageStatus status = DiskImageFatFsOpen(
      &g_config.state->image, g_config.state->image_path, g_found_size,
      g_config.now_us);
  if (status != kDiskImageOpen) {
    char name[kDiskImageNameLength + 1];
    DiskImageName(g_config.state->image_path, name);
    char message[kProblemMessageLength + 1];
    snprintf(
        message, sizeof(message), "Could not open %s: %s", name,
        DiskImageDescribeStatus(status));
    ReportProblem(message);
    USB_UI_WARN(
        "usb_image_not_exported",
        Y_LOG_STRING("path", g_config.state->image_path),
        Y_LOG_STRING("error", DiskImageDescribeStatus(status)));
    g_config.state->image_path[0] = '\0';
    return BrowserScreenReopen();
  }
  if (!g_config.export_image(&g_config.state->image, g_config.context)) {
    DiskImageClose(&g_config.state->image);
    ReportProblem("Could not start USB mass storage.");
    USB_UI_WARN(
        "usb_image_not_exported",
        Y_LOG_STRING("path", g_config.state->image_path),
        Y_LOG_STRING("error", "usb_start_failed"));
    g_config.state->image_path[0] = '\0';
    return BrowserScreenReopen();
  }
  g_is_exporting_image = true;
  g_did_stop = false;
  g_active_list_box.selected = 0;
  g_refreshed_us = g_config.now_us();
  USB_UI_INFO(
      "usb_image_exported", Y_LOG_STRING("path", g_config.state->image_path));
  return ScreenOpen(&kUSBStorageActiveScreen);
}

static ScreenResult MenuOnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_menu_list_box, event, kNumUSBMenuItems)) {
    case kListBoxActionSelect:
      if (g_menu_list_box.selected == kUSBItemImage) {
        g_config.state->image_path[0] = '\0';
        const BrowserScreenConfig config = {
            .images = kFileBrowserEither,
            .folder = "yax86",
            .current = NULL,
            .in_drives = NULL,
            .path = g_config.state->image_path,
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

static ScreenResult MenuOnResume(void) {
  if (g_did_stop) {
    g_did_stop = false;
    g_config.state->image_path[0] = '\0';
    *g_config.did_export = true;
    return ScreenBack();
  }
  if (g_config.state->image_path[0] != '\0') {
    return ShareImage();
  }
  return ScreenStays();
}

static void MenuOnDraw(Box* box) {
  ListBoxDrawItems(
      box, "USB mass storage", (const char* const[]){"Export to the host:"}, 1,
      kUSBMenuItems, kNumUSBMenuItems, g_menu_list_box.selected, true);
}

static const char* MenuPageName(void) { return "usb_storage"; }

const Screen kUSBStorageScreen = {
    .on_key = MenuOnKey,
    .on_tick = NULL,
    .on_draw = MenuOnDraw,
    .on_resume = MenuOnResume,
    .hint = ListHint,
    .page_name = MenuPageName,
    .is_dirty = &g_menu_list_box.is_dirty,
};
