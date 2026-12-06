#include "floppy_drive_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "core/yax86_core.h"
#include "emulator_menu_screen.h"
#include "esp_attr.h"
#include "shared/fs/fs_fatfs.h"
#include "shared/ui/box.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/list_box.h"
#include "shared/vm/vm_config.h"

typedef enum DriveItem {
  kDriveInsert = 0,
  // Shown only while there is a disk to eject.
  kDriveEject,
  kNumDriveItems,
} DriveItem;

static const char kBrowserHint[] =
    "\x18\x19=Move  Click/Enter=Open  Bksp=Up/Back";

extern const Screen kFloppyDriveScreen;

// Kept in PSRAM so the 64-entry listing costs no internal SRAM.
EXT_RAM_BSS_ATTR static FileBrowser g_browser;
static const FloppyDriveScreenConfig* g_config;
static FloppyDrive g_drive;
static ListBox g_list_box;
static const char* g_in_drives[kNumFloppyDrives];
static char g_found_path[kFSMaxPath + 1];
static uint32_t g_found_size;

static bool IsDriveEmpty(FloppyDrive drive) {
  const DiskImage* image = g_config->floppy_image(drive);
  if (image->status == kDiskImageOpen) {
    return false;
  }
  return !(drive == kFloppyDriveA && g_config->is_built_in_floppy());
}

static uint8_t NumItems(void) {
  return IsDriveEmpty(g_drive) ? kDriveEject : kNumDriveItems;
}

ScreenResult FloppyDriveScreenOpen(
    const FloppyDriveScreenConfig* config, FloppyDrive drive) {
  g_config = config;
  g_drive = drive;
  g_list_box.selected = kDriveInsert;
  return ScreenOpen(&kFloppyDriveScreen);
}

// Kept out of line so that ejecting a disk does not carry the folder buffer on
// the emulator task's stack.
static Y_NOINLINE ScreenResult Browse(void) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    const DiskImage* image = g_config->floppy_image((FloppyDrive)drive);
    g_in_drives[drive] = image->status == kDiskImageOpen ? image->path : NULL;
  }
  const DiskImage* image = g_config->floppy_image(g_drive);
  if (image->status != kDiskImageOpen) {
    image = g_config->floppy_image(
        g_drive == kFloppyDriveA ? kFloppyDriveB : kFloppyDriveA);
  }
  char folder[kFSMaxPath + 1];
  if (image->status == kDiskImageOpen) {
    FSFolderOf(image->path, folder);
  } else if (g_config->is_card_mounted() && FSExists("yax86")) {
    FSCopyPath("yax86", folder);
  } else {
    folder[0] = '\0';
  }
  const BrowserScreenConfig config = {
      .browser = &g_browser,
      .images = kFileBrowserFloppies,
      .folder = folder,
      .current = g_in_drives[g_drive],
      .in_drives = g_in_drives,
      .ensure_mounted = g_config->is_card_mounted,
      .hint = kBrowserHint,
      .path = g_found_path,
      .size = &g_found_size,
  };
  return BrowserScreenOpen(&config);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, NumItems())) {
    case kListBoxActionSelect:
      if (g_list_box.selected == kDriveInsert) {
        return Browse();
      }
      g_config->eject_floppy(g_drive);
      g_list_box.selected = kDriveInsert;
      g_list_box.is_dirty = true;
      return ScreenStays();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult OnResume(void) {
  if (g_found_path[0] != '\0') {
    g_config->insert_floppy(g_drive, g_found_path);
    return ScreenClose();
  }
  g_list_box.selected = kDriveInsert;
  return ScreenStays();
}

static void OnDraw(Box* box) {
  const DiskImage* image = g_config->floppy_image(g_drive);
  const bool is_empty = IsDriveEmpty(g_drive);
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
      box, kVMDriveNames[kVMDriveFD1 + g_drive], lines,
      sizeof(lines) / sizeof(lines[0]), items, NumItems(), g_list_box.selected,
      false);
}

static const char* Hint(void) { return kEmulatorMenuSubmenuHint; }

static const char* PageName(void) {
  return g_drive == kFloppyDriveA ? "fd1" : "fd2";
}

const Screen kFloppyDriveScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
