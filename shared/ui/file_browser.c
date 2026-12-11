#include "shared/ui/file_browser.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "core/fdc.h"
#include "core/hdc.h"
#include "shared/ui/list_box.h"
#include "shared/vm/vm_config.h"

enum {
  // Where an entry's note starts on its row: a folder's <DIR>, and which
  // drive an image is in.
  kBrowseNoteColumn = 18,
};

// The file list window must match one screen of the browser.
typedef char FileListWindowMatchesListBoxRows
    [(int)kFileListWindowSize == (int)kListBoxRows ? 1 : -1];

static bool AcceptBrowserImageSize(uint32_t size, void* context) {
  const FileBrowserImages images = *(const FileBrowserImages*)context;
  const bool is_floppy = YFDCFindFormat(size) != NULL;
  const bool is_hard_disk = YHDCIsValidImageSize(size);
  switch (images) {
    case kFileBrowserFloppies:
      return is_floppy;
    case kFileBrowserHardDisks:
      return is_hard_disk;
    case kFileBrowserEither:
      return is_floppy || is_hard_disk;
  }
  return false;
}

static bool IsMounted(const FileBrowser* browser) {
  return browser->ensure_mounted == NULL || browser->ensure_mounted();
}

static void ReadWindow(
    FileBrowser* browser, const char* folder, FileListScanMode mode,
    const FileListAnchor* anchor, bool is_mounted) {
  FileBrowserImages images = browser->images;
  FileListRead(
      &browser->list, folder, mode, anchor, AcceptBrowserImageSize, &images,
      is_mounted);
}

static const char* Basename(const char* path) {
  const char* slash = strrchr(path, '/');
  return slash != NULL ? slash + 1 : path;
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
                         FSIsSamePath(list->entries[0].name, target->name);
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
  if (current != NULL && current[0] != '\0') {
    char current_folder[kFSMaxPath + 1];
    FSFolderOf(current, current_folder);
    if (FSIsSamePath(current_folder, folder)) {
      const FileListAnchor target = {
          .kind = kFileListImage,
          .name = Basename(current),
      };
      return OpenFolderWithTarget(browser, folder, &target);
    }
  }
  return OpenFolderWithTarget(browser, folder, NULL);
}

bool FileBrowserIsAtRoot(const FileBrowser* browser) {
  return browser->list.path[0] == '\0';
}

uint16_t FileBrowserUp(FileBrowser* browser) {
  char left[kFSMaxPath + 1];
  char parent[kFSMaxPath + 1];
  FSCopyPath(browser->list.path, left);
  FSFolderOf(left, parent);
  if (left[0] == '\0') {
    return OpenFolderWithTarget(browser, parent, NULL);
  }
  const FileListAnchor target = {
      .kind = kFileListFolder,
      .name = Basename(left),
  };
  return OpenFolderWithTarget(browser, parent, &target);
}

uint16_t FileBrowserNumEntries(const FileBrowser* browser) {
  return browser->list.num_folder_entries;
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
  if (!FileListEntryPath(list, entry, path)) {
    return kFileBrowserNothing;
  }
  if (entry->kind == kFileListParent) {
    *selected = FileBrowserUp(browser);
    return kFileBrowserOpenedFolder;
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

  uint16_t new_top = old_start;
  ListBoxScrollTo(*selected, &new_top);
  const bool is_mounted = IsMounted(browser);

  if (new_top == 0) {
    ReadWindow(browser, list->path, kFileListScanFirst, NULL, is_mounted);
    ClampSelectionToWindow(list, selected);
    return;
  }

  if (new_top > old_start && new_top <= old_end && old_count > 0) {
    const FileListEntry* entry = &list->entries[new_top - 1 - old_start];
    const FileListAnchor anchor = {.kind = entry->kind, .name = entry->name};
    ReadWindow(browser, list->path, kFileListScanAfter, &anchor, is_mounted);
    if (list->num_entries < kFileListWindowSize && list->window_start > 0) {
      ReadWindow(browser, list->path, kFileListScanLast, NULL, is_mounted);
    } else {
      ShiftSelection(selected, (int32_t)list->window_start - (int32_t)new_top);
    }
    ClampSelectionToWindow(list, selected);
    return;
  }

  const uint32_t before_pos = (uint32_t)new_top + kFileListWindowSize;
  if (new_top < old_start && before_pos >= old_start && before_pos < old_end) {
    const FileListEntry* entry = &list->entries[before_pos - old_start];
    const FileListAnchor anchor = {.kind = entry->kind, .name = entry->name};
    ReadWindow(browser, list->path, kFileListScanBefore, &anchor, is_mounted);
    if (list->window_start == 0 && list->num_entries < kFileListWindowSize &&
        list->num_entries < list->num_folder_entries) {
      ReadWindow(browser, list->path, kFileListScanFirst, NULL, is_mounted);
    } else {
      ShiftSelection(selected, (int32_t)list->window_start - (int32_t)new_top);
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

void FileBrowserDraw(const FileBrowser* browser, Box* box, uint16_t selected) {
  const FileList* list = &browser->list;
  BoxPlace(box, kListBoxNarrowColumns, kListBoxRows + 2);
  // The folder, from the card's root, keeping its end if it is too long.
  char title[kListBoxNarrowColumns - 6 + 1];
  const uint8_t room = sizeof(title) - 1;
  char full[kFSMaxPath + 2];
  snprintf(full, sizeof(full), "/%s", list->path);
  for (char* c = full; *c != '\0'; ++c) {
    *c = (char)toupper((unsigned char)*c);
  }
  const size_t length = strlen(full);
  // Bounded memcpy avoids GCC -Wformat-truncation warnings on snprintf("..%s").
  if (length > room) {
    title[0] = '.';
    title[1] = '.';
    memcpy(&title[2], &full[length - (room - 2)], room - 2);
    title[room] = '\0';
  } else {
    memcpy(title, full, length + 1);
  }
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
    BoxItemTextRow(row, box->columns, entry->name, is_selected);
    const uint8_t attr = is_selected ? kBoxAttrSelected : kBoxAttrText;
    char path[kFSMaxPath + 1];
    if (entry->kind != kFileListImage) {
      BoxPutText(row, box->columns, kBrowseNoteColumn, "<DIR>", attr);
      continue;
    }
    if (browser->images == kFileBrowserEither) {
      BoxPutText(
          row, box->columns, kBrowseNoteColumn,
          YFDCFindFormat(entry->size) != NULL ? "floppy" : "hard disk", attr);
      continue;
    }
    if (!FileListEntryPath(list, entry, path)) {
      continue;
    }
    for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
      const char* in_drive = browser->in_drives[drive];
      if (in_drive != NULL && FSIsSamePath(path, in_drive)) {
        char note[16];
        snprintf(note, sizeof(note), "in %s", kVMDriveLabels[drive]);
        BoxPutText(row, box->columns, kBrowseNoteColumn, note, attr);
      }
    }
  }
  BoxEdgeRow(&box->text[kListBoxRows + 1], box->columns, false, NULL);
  ListBoxDrawScrollArrows(box, list->window_start, list->num_folder_entries);
}
