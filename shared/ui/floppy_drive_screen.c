#include "shared/ui/floppy_drive_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "core/yax86_core.h"
#include "shared/fs/fs.h"
#include "shared/ui/box.h"
#include "shared/ui/browser_screen.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"
#include "shared/vm/vm_config.h"

typedef enum DriveItem {
  kDriveInsert = 0,
  // Shown only while there is a disk to eject.
  kDriveEject,
  kNumDriveItems,
} DriveItem;

extern const Screen kFloppyDriveScreen;

// The caller's callbacks and hints, copied on open, and the drive whose page
// this is.
static FloppyDriveScreenConfig g_config;
static FloppyDrive g_drive;
// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;
// The images in the drives, which the browser marks, and where it writes the
// image selected and its length.
static const char* g_in_drives[kNumFloppyDrives];
static char g_found_path[kFSMaxPath + 1];
static uint32_t g_found_size;

ScreenResult FloppyDriveScreenOpen(
    const FloppyDriveScreenConfig* config, FloppyDrive drive) {
  g_config = *config;
  g_drive = drive;
  g_list_box.selected = kDriveInsert;
  return ScreenOpen(&kFloppyDriveScreen);
}

static bool IsDriveEmpty(void) {
  return g_config.floppy_image(g_config.context, g_drive)->status ==
         kDiskImageEjected;
}

static uint8_t NumItems(void) {
  return IsDriveEmpty() ? kDriveEject : kNumDriveItems;
}

// Open the browser to find an image for the drive. It starts in the folder
// of the image in the drive, or else of the one in the other drive, since
// the next disk of a set is likely beside it, or else in yax86 (falling back
// to the card's root if yax86 does not exist). The images in the drives are
// marked, and the one in this drive selected. Kept out of line, so that
// ejecting a disk does not carry its folder on the stack.
static Y_NOINLINE ScreenResult Browse(void) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    const DiskImage* image =
        g_config.floppy_image(g_config.context, (FloppyDrive)drive);
    g_in_drives[drive] = image->status == kDiskImageOpen ? image->path : NULL;
  }
  const DiskImage* image = g_config.floppy_image(g_config.context, g_drive);
  if (image->status != kDiskImageOpen) {
    image = g_config.floppy_image(
        g_config.context,
        g_drive == kFloppyDriveA ? kFloppyDriveB : kFloppyDriveA);
  }
  char folder[kFSMaxPath + 1];
  if (image->status == kDiskImageOpen) {
    FSFolderOf(image->path, folder);
  } else if (BrowserScreenEnsureMounted() && FSExists("yax86")) {
    FSCopyPath("yax86", folder);
  } else {
    folder[0] = '\0';
  }
  const BrowserScreenConfig config = {
      .images = kFileBrowserFloppies,
      .folder = folder,
      .current = g_in_drives[g_drive],
      .in_drives = g_in_drives,
      .path = g_found_path,
      .size = &g_found_size,
  };
  return BrowserScreenOpen(&config);
}

// Carry out the item selected: open the browser, or eject the disk, which
// leaves Eject gone and the first item selected.
static ScreenResult OnSelect(void) {
  if (g_list_box.selected == kDriveInsert) {
    return Browse();
  }
  g_config.eject_floppy(g_config.context, g_drive);
  g_list_box.selected = kDriveInsert;
  g_list_box.is_dirty = true;
  return ScreenStays();
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, NumItems())) {
    case kListBoxActionSelect:
      return OnSelect();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

// Back from the browser: an image selected goes in the drive, and closes the
// menu. Without one, the page shows again with the first item selected.
static ScreenResult OnResume(void) {
  if (g_found_path[0] != '\0') {
    g_config.insert_floppy(g_config.context, g_drive, g_found_path);
    return ScreenClose();
  }
  g_list_box.selected = kDriveInsert;
  return ScreenStays();
}

// What the drive holds, over its items.
static void OnDraw(Box* box) {
  const DiskImage* image = g_config.floppy_image(g_config.context, g_drive);
  const bool is_empty = IsDriveEmpty();
  enum {
    // Room after "In the drive: " (14 cols) in a 40-column box (35 cols).
    kDriveNameWidth = 21,
  };
  const char* in_drive = "built-in floppy";
  char name[kDriveNameWidth + 1];
  if (image->status == kDiskImageOpen) {
    DiskImageName(image->path, name, kDriveNameWidth);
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

static const char* Hint(void) { return UIHintText(kUIHintList); }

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
