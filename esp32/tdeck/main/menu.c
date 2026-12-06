#include "menu.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "esp_attr.h"
#include "shared/disk/disk_image_fatfs.h"
#include "shared/fs/fs_fatfs.h"
#include "shared/ui/box.h"
#include "shared/ui/file_browser_fatfs.h"
#include "shared/ui/list_box.h"

enum {
  kStatusLabelColumns = 10,
  kStatusRefreshUs = 1000 * 1000,
};

typedef enum MainMenuItem {
  kMainDriveA = 0,
  kMainDriveB,
  kMainSpeed,
  kMainStatus,
  kMainCtrlAltDel,
  kMainReset,
  kNumMainItems,
} MainMenuItem;

typedef enum DriveMenuItem {
  kDriveInsert = 0,
  // Shown only while there is a disk to eject.
  kDriveEject,
  kNumDriveItems,
} DriveMenuItem;

typedef enum ConfirmItem {
  kConfirmCancel = 0,
  kConfirmReset,
  kNumConfirmItems,
} ConfirmItem;

static const MenuConfig* g_config;

// ============================================================================
// File browser screen
// ============================================================================

// Kept in PSRAM so the 64-entry listing costs no internal SRAM.
EXT_RAM_BSS_ATTR static FileBrowser g_browser;
static ListBox g_browser_list;
static char* g_browser_path;
static uint32_t* g_browser_size;
extern const Screen kBrowserScreen;

static ScreenResult BrowserOpen(
    FileBrowserImages images, const char* folder, const char* current,
    const char* const in_drives[kNumFloppyDrives], char path[kFSMaxPath + 1],
    uint32_t* size) {
  g_browser.images = images;
  g_browser.current = current;
  g_browser.ensure_mounted = g_config->is_card_mounted;
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    g_browser.in_drives[drive] = in_drives != NULL ? in_drives[drive] : NULL;
  }
  g_browser_path = path;
  g_browser_size = size;
  g_browser_path[0] = '\0';
  g_browser_list.selected = FileBrowserOpen(&g_browser, folder);
  return ScreenOpen(&kBrowserScreen);
}

static ScreenResult BrowserOpenEntry(void) {
  uint8_t selected = g_browser_list.selected;
  char path[kFSMaxPath + 1];
  uint32_t size = 0;
  switch (FileBrowserSelect(&g_browser, &selected, path, &size)) {
    case kFileBrowserNothing:
      return ScreenStays();
    case kFileBrowserOpenedFolder:
      g_browser_list.selected = selected;
      g_browser_list.is_dirty = true;
      return ScreenStays();
    case kFileBrowserSelectedImage:
      break;
  }
  FSCopyPath(path, g_browser_path);
  *g_browser_size = size;
  return ScreenBack();
}

static ScreenResult BrowserOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(
      &g_browser_list, event.key, FileBrowserNumEntries(&g_browser))) {
    case kListBoxActionMoved:
      FileBrowserScrollTo(&g_browser, g_browser_list.selected);
      return ScreenStays();
    case kListBoxActionSelect:
      return BrowserOpenEntry();
    case kListBoxActionBack:
      // Backspace goes up a folder, until the card's root.
      if (event.key == kUIKeyBackspace && !FileBrowserIsAtRoot(&g_browser)) {
        g_browser_list.selected = FileBrowserUp(&g_browser);
        g_browser_list.is_dirty = true;
        return ScreenStays();
      }
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void BrowserOnDraw(Box* box) {
  FileBrowserDraw(&g_browser, box, g_browser_list.selected);
}

static const char* BrowserHint(void) {
  return "\x18\x19=Move  Enter=Open  Backspace=Up a folder  Esc=Back";
}

static const char* BrowserPageName(void) { return "browse"; }

const Screen kBrowserScreen = {
    .on_key = BrowserOnKey,
    .on_tick = NULL,
    .on_draw = BrowserOnDraw,
    .on_resume = NULL,
    .hint = BrowserHint,
    .page_name = BrowserPageName,
    .is_dirty = &g_browser_list.is_dirty,
};

// ============================================================================
// Floppy drive screen
// ============================================================================

static FloppyDrive g_floppy_drive;
static ListBox g_floppy_list;
static const char* g_floppy_in_drives[kNumFloppyDrives];
static char g_floppy_found_path[kFSMaxPath + 1];
static uint32_t g_floppy_found_size;
extern const Screen kFloppyDriveScreen;

static bool IsFloppyEmpty(FloppyDrive drive) {
  const DiskImage* image = g_config->floppy_image(drive);
  if (image->status == kDiskImageOpen) {
    return false;
  }
  return !(drive == kFloppyDriveA && g_config->is_built_in_floppy());
}

static uint8_t FloppyNumItems(void) {
  return IsFloppyEmpty(g_floppy_drive) ? kDriveEject : kNumDriveItems;
}

static ScreenResult FloppyOpen(FloppyDrive drive) {
  g_floppy_drive = drive;
  g_floppy_list.selected = kDriveInsert;
  return ScreenOpen(&kFloppyDriveScreen);
}

static Y_NOINLINE ScreenResult FloppyBrowse(void) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    const DiskImage* image = g_config->floppy_image((FloppyDrive)drive);
    g_floppy_in_drives[drive] =
        image->status == kDiskImageOpen ? image->path : NULL;
  }
  const DiskImage* image = g_config->floppy_image(g_floppy_drive);
  if (image->status != kDiskImageOpen) {
    image = g_config->floppy_image(
        g_floppy_drive == kFloppyDriveA ? kFloppyDriveB : kFloppyDriveA);
  }
  char folder[kFSMaxPath + 1];
  if (image->status == kDiskImageOpen) {
    FSFolderOf(image->path, folder);
  } else if (g_config->is_card_mounted() && FSExists("yax86")) {
    FSCopyPath("yax86", folder);
  } else {
    folder[0] = '\0';
  }
  return BrowserOpen(
      kFileBrowserFloppies, folder, g_floppy_in_drives[g_floppy_drive],
      g_floppy_in_drives, g_floppy_found_path, &g_floppy_found_size);
}

static ScreenResult FloppyOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_floppy_list, event.key, FloppyNumItems())) {
    case kListBoxActionSelect:
      if (g_floppy_list.selected == kDriveInsert) {
        return FloppyBrowse();
      }
      g_config->eject_floppy(g_floppy_drive);
      g_floppy_list.selected = kDriveInsert;
      g_floppy_list.is_dirty = true;
      return ScreenStays();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult FloppyOnResume(void) {
  if (g_floppy_found_path[0] != '\0') {
    g_config->insert_floppy(g_floppy_drive, g_floppy_found_path);
    return ScreenClose();
  }
  g_floppy_list.selected = kDriveInsert;
  return ScreenStays();
}

static void FloppyOnDraw(Box* box) {
  const DiskImage* image = g_config->floppy_image(g_floppy_drive);
  const bool is_empty = IsFloppyEmpty(g_floppy_drive);
  const char* in_drive = "built-in floppy";
  char name[kDiskImageNameLength + 1];
  if (image->status == kDiskImageOpen) {
    DiskImageName(image->path, name);
    in_drive = name;
  } else if (is_empty) {
    in_drive = "empty";
  }
  char line[kListBoxNarrowColumns];
  snprintf(line, sizeof(line), "In the drive: %s", in_drive);
  const char* const lines[] = {
      line,
      "Change disks only while DOS is",
      "not using the drive.",
  };
  const BoxItem items[kNumDriveItems] = {
      [kDriveInsert] =
          {is_empty ? "Choose disk image" : "Swap disk image", true},
      [kDriveEject] = {"Eject", false},
  };
  ListBoxDrawItems(
      box, kVMDriveNames[kVMDriveFD1 + g_floppy_drive], lines,
      sizeof(lines) / sizeof(lines[0]), items, FloppyNumItems(),
      g_floppy_list.selected, false);
}

static const char* FloppyHint(void) { return kListBoxHint; }

static const char* FloppyPageName(void) {
  return g_floppy_drive == kFloppyDriveA ? "fd1" : "fd2";
}

const Screen kFloppyDriveScreen = {
    .on_key = FloppyOnKey,
    .on_tick = NULL,
    .on_draw = FloppyOnDraw,
    .on_resume = FloppyOnResume,
    .hint = FloppyHint,
    .page_name = FloppyPageName,
    .is_dirty = &g_floppy_list.is_dirty,
};

// ============================================================================
// Speed chooser screen
// ============================================================================

static const VMSpeed kSpeeds[kNumVMSpeeds] = {
    kVMSpeed1x,
    kVMSpeedMax,
};

static ListBox g_speed_list;
static VMSpeed g_speed_choice;
extern const Screen kSpeedScreen;

static ScreenResult SpeedOpen(void) {
  g_speed_choice = *g_config->speed;
  g_speed_list.selected = 0;
  for (uint8_t i = 0; i < kNumVMSpeeds; ++i) {
    if (kSpeeds[i] == g_speed_choice) {
      g_speed_list.selected = i;
      break;
    }
  }
  return ScreenOpen(&kSpeedScreen);
}

static ScreenResult SpeedOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_speed_list, event.key, kNumVMSpeeds)) {
    case kListBoxActionSelect:
      g_speed_choice = kSpeeds[g_speed_list.selected];
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void SpeedOnDraw(Box* box) {
  BoxItem items[kNumVMSpeeds];
  for (uint8_t i = 0; i < kNumVMSpeeds; ++i) {
    items[i] = (BoxItem){VMConfigSpeedLabel(kSpeeds[i]), false};
  }
  ListBoxDrawItems(
      box, "Speed", NULL, 0, items, kNumVMSpeeds, g_speed_list.selected, false);
}

static const char* SpeedHint(void) { return kListBoxHint; }
static const char* SpeedPageName(void) { return "speed"; }

const Screen kSpeedScreen = {
    .on_key = SpeedOnKey,
    .on_tick = NULL,
    .on_draw = SpeedOnDraw,
    .on_resume = NULL,
    .hint = SpeedHint,
    .page_name = SpeedPageName,
    .is_dirty = &g_speed_list.is_dirty,
};

// ============================================================================
// Status screen
// ============================================================================

static ListBox g_status_list;
EXT_RAM_BSS_ATTR static MenuStatusLine g_status_lines[kMenuNumStatusLines];
static uint64_t g_status_refreshed_us;
extern const Screen kStatusScreen;

static ScreenResult StatusOpen(void) {
  g_status_list.selected = 0;
  g_status_refreshed_us = g_config->now_us();
  return ScreenOpen(&kStatusScreen);
}

static ScreenResult StatusOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_status_list, event.key, 0)) {
    case kListBoxActionSelect:
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult StatusOnTick(void) {
  const uint64_t now_us = g_config->now_us();
  if (now_us - g_status_refreshed_us >= kStatusRefreshUs) {
    g_status_refreshed_us = now_us;
    g_status_list.is_dirty = true;
  }
  return ScreenStays();
}

static void StatusOnDraw(Box* box) {
  g_config->describe_status(g_status_lines);
  BoxPlace(box, kListBoxWideColumns, kMenuNumStatusLines + 4);
  uint8_t row = 0;
  BoxEdgeRow(&box->text[row++], box->columns, true, "Status");
  BoxBlankRow(&box->text[row++], box->columns);
  for (uint8_t i = 0; i < kMenuNumStatusLines; ++i) {
    BoxTextRow* text = &box->text[row++];
    BoxBlankRow(text, box->columns);
    BoxPutText(text, box->columns, 2, g_status_lines[i].label, kBoxAttrTitle);
    BoxPutText(
        text, box->columns, 2 + kStatusLabelColumns, g_status_lines[i].value,
        kBoxAttrText);
  }
  BoxBlankRow(&box->text[row++], box->columns);
  BoxEdgeRow(&box->text[row], box->columns, false, NULL);
}

static const char* StatusHint(void) { return "Esc=Back"; }
static const char* StatusPageName(void) { return "status"; }

const Screen kStatusScreen = {
    .on_key = StatusOnKey,
    .on_tick = StatusOnTick,
    .on_draw = StatusOnDraw,
    .on_resume = NULL,
    .hint = StatusHint,
    .page_name = StatusPageName,
    .is_dirty = &g_status_list.is_dirty,
};

// ============================================================================
// Reset confirmation screen
// ============================================================================

static ListBox g_reset_list;
static bool g_is_reset_confirmed;
extern const Screen kResetScreen;

static ScreenResult ResetOpen(void) {
  g_is_reset_confirmed = false;
  g_reset_list.selected = kConfirmCancel;
  return ScreenOpen(&kResetScreen);
}

static ScreenResult ResetOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_reset_list, event.key, kNumConfirmItems)) {
    case kListBoxActionSelect:
      g_is_reset_confirmed = g_reset_list.selected == kConfirmReset;
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void ResetOnDraw(Box* box) {
  static const char* const kQuestion = "Reset the VM?";
  static const BoxItem kItems[kNumConfirmItems] = {
      [kConfirmCancel] = {"Cancel", false},
      [kConfirmReset] = {"Reset", false},
  };
  ListBoxDrawItems(
      box, "Reset", &kQuestion, 1, kItems, kNumConfirmItems,
      g_reset_list.selected, false);
}

static const char* ResetHint(void) { return kListBoxHint; }
static const char* ResetPageName(void) { return "reset"; }

const Screen kResetScreen = {
    .on_key = ResetOnKey,
    .on_tick = NULL,
    .on_draw = ResetOnDraw,
    .on_resume = NULL,
    .hint = ResetHint,
    .page_name = ResetPageName,
    .is_dirty = &g_reset_list.is_dirty,
};

// ============================================================================
// Main menu screen
// ============================================================================

static ListBox g_main_list;
extern const Screen kMainMenuScreen;

static uint8_t MainShownItems(MainMenuItem items[kNumMainItems]) {
  uint8_t num_shown = 0;
  for (uint8_t item = 0; item < kNumMainItems; ++item) {
    if (item == kMainDriveB && g_config->num_floppy_drives < 2) {
      continue;
    }
    items[num_shown++] = (MainMenuItem)item;
  }
  return num_shown;
}

static MainMenuItem MainSelectedItem(void) {
  MainMenuItem items[kNumMainItems];
  const uint8_t num_shown = MainShownItems(items);
  return g_main_list.selected < num_shown ? items[g_main_list.selected]
                                          : kNumMainItems;
}

ScreenResult MenuOpen(const MenuConfig* config) {
  g_config = config;
  *g_config->exit = kMenuExitResume;
  g_is_reset_confirmed = false;
  g_speed_choice = *g_config->speed;
  g_main_list.selected = 0;
  return ScreenOpen(&kMainMenuScreen);
}

static ScreenResult MainOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  MainMenuItem items[kNumMainItems];
  const uint8_t num_shown = MainShownItems(items);
  switch (ListBoxHandleKey(&g_main_list, event.key, num_shown)) {
    case kListBoxActionSelect:
      switch (MainSelectedItem()) {
        case kMainDriveA:
          return FloppyOpen(kFloppyDriveA);
        case kMainDriveB:
          return FloppyOpen(kFloppyDriveB);
        case kMainSpeed:
          return SpeedOpen();
        case kMainStatus:
          return StatusOpen();
        case kMainCtrlAltDel:
          *g_config->exit = kMenuExitCtrlAltDel;
          return ScreenClose();
        case kMainReset:
          return ResetOpen();
        default:
          return ScreenStays();
      }
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult MainOnResume(void) {
  if (g_speed_choice != *g_config->speed) {
    g_config->set_speed(g_speed_choice);
    return ScreenClose();
  }
  if (g_is_reset_confirmed) {
    *g_config->exit = kMenuExitReset;
    return ScreenClose();
  }
  return ScreenStays();
}

static void MainOnDraw(Box* box) {
  char speed_row[24];
  snprintf(
      speed_row, sizeof(speed_row), "Speed: %s",
      VMConfigSpeedLabel(*g_config->speed));
  const BoxItem kAllItems[kNumMainItems] = {
      [kMainDriveA] = {"Floppy disk 1", true},
      [kMainDriveB] = {"Floppy disk 2", true},
      [kMainSpeed] = {speed_row, true},
      [kMainStatus] = {"Status", true},
      [kMainCtrlAltDel] = {"Send Ctrl+Alt+Del", false},
      [kMainReset] = {"Reset", false},
  };
  MainMenuItem shown[kNumMainItems];
  const uint8_t num_shown = MainShownItems(shown);
  BoxItem items[kNumMainItems];
  for (uint8_t i = 0; i < num_shown; ++i) {
    items[i] = kAllItems[shown[i]];
  }
  ListBoxDrawItems(
      box, "Menu", NULL, 0, items, num_shown, g_main_list.selected, false);
}

static const char* MainHint(void) {
  return "\x18\x19=Move  Enter=Select  Esc=Close";
}

static const char* MainPageName(void) { return "main"; }

const Screen kMainMenuScreen = {
    .on_key = MainOnKey,
    .on_tick = NULL,
    .on_draw = MainOnDraw,
    .on_resume = MainOnResume,
    .hint = MainHint,
    .page_name = MainPageName,
    .is_dirty = &g_main_list.is_dirty,
};
