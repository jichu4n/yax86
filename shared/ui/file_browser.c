#include "shared/ui/file_browser.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "core/fdc.h"
#include "core/hdc.h"
#include "shared/ui/list_box.h"
#include "shared/vm/vm_config.h"

enum {
  // Where an entry's note starts on its row in a 40-column box: "<DIR>",
  // "in FD1", "floppy", or "hard disk" (9 columns, columns 29..37).
  kBrowseNoteColumn = 29,
  // Maximum name characters shown on a row that carries a note (columns 3..27,
  // leaving column 28 blank before the note).
  kBrowseNotedNameWidth = kBrowseNoteColumn - 4,
};

// The file list window must match one screen of the browser.
typedef char FileListWindowMatchesListBoxRows
    [(int)kFileListWindowSize == (int)kListBoxRows ? 1 : -1];

static const char* Basename(const char* path) {
  const char* slash = strrchr(path, '/');
  return slash != NULL ? slash + 1 : path;
}

static bool IsInExactFolder(const char* path, const char* folder) {
  const char* slash = strrchr(path, '/');
  const size_t dir_len = slash != NULL ? (size_t)(slash - path) : 0;
  return strlen(folder) == dir_len && strncasecmp(path, folder, dir_len) == 0;
}

typedef struct ScanContext {
  FileBrowser* browser;
  const char* drive_names[kNumFloppyDrives];
} ScanContext;

static bool AcceptBrowserImageSize(uint32_t size, void* context) {
  const ScanContext* scan = context;
  const bool is_floppy = YFDCFindFormat(size) != NULL;
  const bool is_hard_disk = YHDCIsValidImageSize(size);
  switch (scan->browser->images) {
    case kFileBrowserFloppies:
      return is_floppy;
    case kFileBrowserHardDisks:
      return is_hard_disk;
    case kFileBrowserEither:
      return is_floppy || is_hard_disk;
  }
  return false;
}

static void ObserveBrowserEntry(
    FileListKind kind, const char* full_name, uint16_t dir_index,
    void* context) {
  if (kind != kFileListImage) {
    return;
  }
  ScanContext* scan = context;
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    if (scan->drive_names[drive] != NULL &&
        strcasecmp(full_name, scan->drive_names[drive]) == 0) {
      scan->browser->has_in_drive[drive] = true;
      scan->browser->in_drive_dir_index[drive] = dir_index;
    }
  }
}

static bool IsMounted(const FileBrowser* browser) {
  return browser->ensure_mounted == NULL || browser->ensure_mounted();
}

static void ReadWindow(
    FileBrowser* browser, const char* folder, FileListScanMode mode,
    const FileListAnchor* anchor, bool is_mounted) {
  ScanContext scan = {.browser = browser};
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    browser->has_in_drive[drive] = false;
    browser->in_drive_dir_index[drive] = 0;
    const char* in_drive = browser->in_drives[drive];
    if (in_drive != NULL && in_drive[0] != '\0' &&
        IsInExactFolder(in_drive, folder)) {
      scan.drive_names[drive] = Basename(in_drive);
    }
  }
  const FileListScanOptions options = {
      .mode = mode,
      .anchor = anchor,
      .accept_size = AcceptBrowserImageSize,
      .on_entry = ObserveBrowserEntry,
      .context = &scan,
      .is_volume_mounted = is_mounted,
  };
  FileListRead(&browser->list, folder, &options);
}

static void ClampSelectionToWindow(const FileList* list, uint16_t* selected) {
  if (list->num_entries == 0) {
    *selected = 0;
    return;
  }
  const uint16_t last = (uint16_t)(list->window_start + list->num_entries - 1);
  if (*selected < list->window_start) {
    *selected = list->window_start;
  } else if (*selected > last) {
    *selected = last;
  }
}

static void ShiftSelection(uint16_t* selected, int32_t delta) {
  int32_t adjusted = (int32_t)*selected + delta;
  if (adjusted < 0) {
    adjusted = 0;
  } else if (adjusted > UINT16_MAX) {
    adjusted = UINT16_MAX;
  }
  *selected = (uint16_t)adjusted;
}

static uint16_t OpenFolderWithTarget(
    FileBrowser* browser, const char* folder, const FileListAnchor* target) {
  const bool is_mounted = IsMounted(browser);
  if (target == NULL || !is_mounted) {
    ReadWindow(browser, folder, kFileListScanFirst, NULL, is_mounted);
    return 0;
  }
  ReadWindow(browser, folder, kFileListScanFrom, target, is_mounted);
  const FileList* list = &browser->list;
  const bool was_found = list->num_entries > 0 &&
                         list->entries[0].kind == target->kind &&
                         FSIsSamePath(list->first_name, target->name);
  if (!was_found) {
    if (list->window_start > 0) {
      ReadWindow(browser, folder, kFileListScanFirst, NULL, is_mounted);
    }
    return 0;
  }
  uint16_t selected = list->window_start;
  if (selected > 0 && selected < kFileListWindowSize) {
    ReadWindow(browser, folder, kFileListScanFirst, NULL, is_mounted);
  } else if (
      list->num_entries < kFileListWindowSize && list->window_start > 0) {
    ReadWindow(browser, folder, kFileListScanLast, NULL, is_mounted);
  }
  ClampSelectionToWindow(list, &selected);
  return selected;
}

uint16_t FileBrowserOpen(FileBrowser* browser, const char* folder) {
  // The image to select: the one in the drive, or selected for the new VM's.
  // The drives have no images yet at power on.
  const char* current = browser->current;
  if (current != NULL && current[0] != '\0' &&
      IsInExactFolder(current, folder)) {
    const FileListAnchor target = {
        .kind = kFileListImage,
        .name = Basename(current),
    };
    return OpenFolderWithTarget(browser, folder, &target);
  }
  return OpenFolderWithTarget(browser, folder, NULL);
}

bool FileBrowserIsAtRoot(const FileBrowser* browser) {
  return browser->list.path[0] == '\0';
}

uint16_t FileBrowserUp(FileBrowser* browser) {
  char path[kFSMaxPath + 1];
  FSCopyPath(browser->list.path, path);
  if (path[0] == '\0') {
    return OpenFolderWithTarget(browser, "", NULL);
  }
  char* slash = strrchr(path, '/');
  const char* folder_name = slash != NULL ? slash + 1 : path;
  const char* parent = slash != NULL ? path : "";
  if (slash != NULL) {
    *slash = '\0';
  }
  const FileListAnchor target = {
      .kind = kFileListFolder,
      .name = folder_name,
  };
  return OpenFolderWithTarget(browser, parent, &target);
}

uint16_t FileBrowserNumEntries(const FileBrowser* browser) {
  return browser->list.num_folder_entries;
}

static void RefreshWindow(FileBrowser* browser, uint16_t* selected) {
  FileList* list = &browser->list;
  const bool is_mounted = IsMounted(browser);
  if (list->window_start == 0 || list->num_entries == 0) {
    ReadWindow(browser, list->path, kFileListScanFirst, NULL, is_mounted);
  } else {
    const FileListAnchor anchor = {
        .kind = list->entries[0].kind,
        .name = list->first_name,
    };
    ReadWindow(browser, list->path, kFileListScanFrom, &anchor, is_mounted);
    if (list->num_entries < kFileListWindowSize && list->window_start > 0) {
      ReadWindow(browser, list->path, kFileListScanLast, NULL, is_mounted);
    }
  }
  ClampSelectionToWindow(list, selected);
}

FileBrowserSelection FileBrowserSelect(
    FileBrowser* browser, uint16_t* selected, char path[kFSMaxPath + 1],
    uint32_t* size) {
  const FileList* list = &browser->list;
  if (*selected < list->window_start ||
      *selected >= (uint32_t)list->window_start + list->num_entries) {
    return kFileBrowserNothing;
  }
  const FileListEntry* entry = &list->entries[*selected - list->window_start];
  if (entry->kind == kFileListParent) {
    *selected = FileBrowserUp(browser);
    return kFileBrowserOpenedFolder;
  }
  char full_name[kFSMaxName + 1];
  if (!IsMounted(browser) ||
      !FileListResolveEntryName(list, entry, full_name)) {
    RefreshWindow(browser, selected);
    return kFileBrowserRefreshed;
  }
  if (!FSJoin(list->path, full_name, path)) {
    return kFileBrowserNothing;
  }
  if (entry->kind == kFileListFolder) {
    *selected = FileBrowserOpen(browser, path);
    return kFileBrowserOpenedFolder;
  }
  *size = entry->size;
  return kFileBrowserSelectedImage;
}

void FileBrowserScrollTo(FileBrowser* browser, uint16_t* selected) {
  FileList* list = &browser->list;
  if (list->num_folder_entries == 0) {
    *selected = 0;
    return;
  }
  if (*selected >= list->num_folder_entries) {
    *selected = (uint16_t)(list->num_folder_entries - 1);
  }
  const uint16_t old_start = list->window_start;
  const uint8_t old_count = list->num_entries;
  const uint32_t old_end = (uint32_t)old_start + old_count;
  const uint16_t old_total = list->num_folder_entries;
  if (*selected >= old_start && *selected < old_end) {
    return;
  }

  const bool is_mounted = IsMounted(browser);

  if (*selected == 0) {
    ReadWindow(browser, list->path, kFileListScanFirst, NULL, is_mounted);
    ClampSelectionToWindow(list, selected);
    return;
  }

  // Moving down past the bottom edge: one row anchors on first_name, and a
  // page move anchors on last_name so middle entries never need full names.
  if (*selected >= old_end && *selected < old_end + kFileListWindowSize &&
      old_count > 0) {
    const bool is_single_row = *selected == old_end;
    const FileListAnchor anchor = {
        .kind = is_single_row ? list->entries[0].kind
                              : list->entries[old_count - 1].kind,
        .name = is_single_row ? list->first_name : list->last_name,
    };
    const uint16_t intended_top =
        is_single_row ? (uint16_t)(old_start + 1) : (uint16_t)old_end;
    ReadWindow(browser, list->path, kFileListScanAfter, &anchor, is_mounted);
    if (list->num_entries < kFileListWindowSize && list->window_start > 0) {
      ReadWindow(browser, list->path, kFileListScanLast, NULL, is_mounted);
    } else {
      ShiftSelection(
          selected, (int32_t)list->window_start - (int32_t)intended_top);
    }
    ClampSelectionToWindow(list, selected);
    return;
  }

  // Moving up past the top edge: one row anchors on last_name, and a page move
  // anchors on first_name (or reads from 0 when within the first page).
  if (*selected < old_start &&
      (uint32_t)*selected + kFileListWindowSize >= old_start && old_count > 0) {
    const bool is_single_row = (uint32_t)*selected + 1 == old_start;
    if (!is_single_row && old_start <= kFileListWindowSize) {
      ReadWindow(browser, list->path, kFileListScanFirst, NULL, is_mounted);
      ClampSelectionToWindow(list, selected);
      return;
    }
    const FileListAnchor anchor = {
        .kind = is_single_row ? list->entries[old_count - 1].kind
                              : list->entries[0].kind,
        .name = is_single_row ? list->last_name : list->first_name,
    };
    const uint16_t intended_top =
        is_single_row ? (uint16_t)(old_start - 1)
                      : (uint16_t)(old_start - kFileListWindowSize);
    ReadWindow(browser, list->path, kFileListScanBefore, &anchor, is_mounted);
    if (list->window_start == 0 && list->num_entries < kFileListWindowSize &&
        list->num_entries < list->num_folder_entries) {
      ReadWindow(browser, list->path, kFileListScanFirst, NULL, is_mounted);
    } else {
      ShiftSelection(
          selected, (int32_t)list->window_start - (int32_t)intended_top);
    }
    ClampSelectionToWindow(list, selected);
    return;
  }

  ReadWindow(browser, list->path, kFileListScanLast, NULL, is_mounted);
  if ((uint32_t)*selected + 1 == old_total && list->num_folder_entries > 0) {
    *selected = (uint16_t)(list->num_folder_entries - 1);
  }
  ClampSelectionToWindow(list, selected);
}

// What the browser says of a folder with nothing to select in it.
static const char* BrowseEmpty(const FileBrowser* browser) {
  if (browser->images == kFileBrowserEither) {
    return "No folders or disk images";
  }
  if (browser->images == kFileBrowserHardDisks) {
    return "No folders or hard disk images";
  }
  return "No folders or floppy images";
}

// Format "/path" into title keeping its end with ".." when longer than room,
// preserving case and using no full-path stack buffer.
static void FormatTitle(const char* path, char* title, uint8_t room) {
  const size_t path_length = strlen(path);
  if (1 + path_length <= room) {
    title[0] = '/';
    memcpy(&title[1], path, path_length + 1);
    return;
  }
  title[0] = '.';
  title[1] = '.';
  memcpy(&title[2], &path[path_length - (room - 2)], room - 2);
  title[room] = '\0';
}

void FileBrowserDraw(const FileBrowser* browser, Box* box, uint16_t selected) {
  const FileList* list = &browser->list;
  BoxPlace(box, kListBoxNarrowColumns, kListBoxRows + 2);
  char title[kListBoxNarrowColumns - 6 + 1];
  FormatTitle(list->path, title, (uint8_t)(sizeof(title) - 1));
  BoxEdgeRow(&box->text[0], box->columns, true, title);
  for (uint8_t i = 0; i < kListBoxRows; ++i) {
    BoxTextRow* row = &box->text[1 + i];
    if (i >= list->num_entries) {
      BoxBlankRow(row, box->columns);
      if (i == 0 && !list->is_readable) {
        BoxPutText(
            row, box->columns, 3, "The card cannot be read", kBoxAttrText);
      } else if (i == 1 && list->num_folder_entries <= 1) {
        BoxPutText(row, box->columns, 3, BrowseEmpty(browser), kBoxAttrText);
      }
      continue;
    }
    const FileListEntry* entry = &list->entries[i];
    const uint16_t index = (uint16_t)(list->window_start + i);
    const bool is_selected = index == selected;
    const uint8_t attr = is_selected ? kBoxAttrSelected : kBoxAttrText;
    const char* note = NULL;
    char drive_note[16];
    if (entry->kind != kFileListImage) {
      note = "<DIR>";
    } else if (browser->images == kFileBrowserEither) {
      note = YFDCFindFormat(entry->size) != NULL ? "floppy" : "hard disk";
    } else {
      for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
        if (browser->has_in_drive[drive] &&
            browser->in_drive_dir_index[drive] == entry->dir_index) {
          snprintf(
              drive_note, sizeof(drive_note), "in %s", kVMDriveLabels[drive]);
          note = drive_note;
          break;
        }
      }
    }
    if (note != NULL) {
      char shown[kBrowseNotedNameWidth + 1];
      FSShortenName(entry->name, shown, kBrowseNotedNameWidth);
      BoxItemTextRow(row, box->columns, shown, is_selected);
      BoxPutText(row, box->columns, kBrowseNoteColumn, note, attr);
    } else {
      BoxItemTextRow(row, box->columns, entry->name, is_selected);
    }
  }
  BoxEdgeRow(&box->text[kListBoxRows + 1], box->columns, false, NULL);
  ListBoxDrawScrollArrows(box, list->window_start, list->num_folder_entries);
}
