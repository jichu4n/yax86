#include "shared/fs/file_list.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

// Compare two entries by kind ("..", then folders, then images), then by name
// ignoring ASCII case.
static int CompareKindAndName(
    FileListKind kind_a, const char* name_a, FileListKind kind_b,
    const char* name_b) {
  if (kind_a != kind_b) {
    return kind_a < kind_b ? -1 : 1;
  }
  return strcasecmp(name_a, name_b);
}

static int CompareEntries(const FileListEntry* a, const FileListEntry* b) {
  return CompareKindAndName(a->kind, a->name, b->kind, b->name);
}

// Keep the kFileListWindowSize smallest entries in ascending order.
static void KeepSmallest(FileList* list, const FileListEntry* entry) {
  if (list->num_entries == kFileListWindowSize &&
      CompareEntries(entry, &list->entries[kFileListWindowSize - 1]) >= 0) {
    return;
  }
  uint8_t i = list->num_entries < kFileListWindowSize
                  ? list->num_entries
                  : (uint8_t)(kFileListWindowSize - 1);
  if (list->num_entries < kFileListWindowSize) {
    ++list->num_entries;
  }
  while (i > 0 && CompareEntries(&list->entries[i - 1], entry) > 0) {
    list->entries[i] = list->entries[i - 1];
    --i;
  }
  list->entries[i] = *entry;
}

// Keep the kFileListWindowSize largest entries in ascending order, counting
// every entry that falls before entries[0] in *num_before.
static void KeepLargest(
    FileList* list, const FileListEntry* entry, uint16_t* num_before) {
  if (list->num_entries == kFileListWindowSize) {
    if (CompareEntries(entry, &list->entries[0]) <= 0) {
      if (*num_before < UINT16_MAX) {
        ++*num_before;
      }
      return;
    }
    if (*num_before < UINT16_MAX) {
      ++*num_before;
    }
    uint8_t i = 0;
    while (i + 1 < kFileListWindowSize &&
           CompareEntries(&list->entries[i + 1], entry) < 0) {
      list->entries[i] = list->entries[i + 1];
      ++i;
    }
    list->entries[i] = *entry;
    return;
  }
  uint8_t i = list->num_entries;
  while (i > 0 && CompareEntries(&list->entries[i - 1], entry) > 0) {
    list->entries[i] = list->entries[i - 1];
    --i;
  }
  list->entries[i] = *entry;
  ++list->num_entries;
}

// A listing under way: the window, scan mode, boundary anchor, and size filter.
typedef struct Reading {
  FileList* list;
  FileListScanMode mode;
  FileListKind anchor_kind;
  const char* anchor_name;
  FileListAcceptSize accept_size;
  void* context;
} Reading;

static void ConsiderEntry(Reading* reading, const FileListEntry* entry) {
  FileList* list = reading->list;
  if (list->total_entries < UINT16_MAX) {
    ++list->total_entries;
  }
  switch (reading->mode) {
    case kFileListScanFirst:
      KeepSmallest(list, entry);
      break;
    case kFileListScanLast:
      KeepLargest(list, entry, &list->window_start);
      break;
    case kFileListScanAfter: {
      const int cmp = CompareKindAndName(
          entry->kind, entry->name, reading->anchor_kind, reading->anchor_name);
      if (cmp <= 0) {
        if (list->window_start < UINT16_MAX) {
          ++list->window_start;
        }
      } else {
        KeepSmallest(list, entry);
      }
      break;
    }
    case kFileListScanBefore: {
      const int cmp = CompareKindAndName(
          entry->kind, entry->name, reading->anchor_kind, reading->anchor_name);
      if (cmp < 0) {
        KeepLargest(list, entry, &list->window_start);
      }
      break;
    }
    case kFileListScanFrom: {
      const int cmp = CompareKindAndName(
          entry->kind, entry->name, reading->anchor_kind, reading->anchor_name);
      if (cmp < 0) {
        if (list->window_start < UINT16_MAX) {
          ++list->window_start;
        }
      } else {
        KeepSmallest(list, entry);
      }
      break;
    }
  }
}

static bool TakeEntry(const FILINFO* info, void* context) {
  Reading* reading = context;
  if (info->fattrib & (AM_HID | AM_SYS)) {
    return true;
  }
  FileListEntry entry = {.kind = kFileListFolder, .size = 0};
  if (!(info->fattrib & AM_DIR)) {
    if (reading->accept_size == NULL ||
        !reading->accept_size((uint32_t)info->fsize, reading->context)) {
      return true;
    }
    entry.kind = kFileListImage;
    entry.size = (uint32_t)info->fsize;
  }
  snprintf(entry.name, sizeof(entry.name), "%s", info->fname);
  ConsiderEntry(reading, &entry);
  return true;
}

void FileListRead(
    FileList* list, const char* path, FileListScanMode mode,
    const FileListAnchor* anchor, FileListAcceptSize accept_size, void* context,
    bool is_volume_mounted) {
  FileListKind anchor_kind = kFileListParent;
  char anchor_name[kFSMaxName + 1] = "";
  if (anchor != NULL && anchor->name != NULL) {
    anchor_kind = anchor->kind;
    snprintf(anchor_name, sizeof(anchor_name), "%s", anchor->name);
  } else if (
      mode == kFileListScanAfter || mode == kFileListScanBefore ||
      mode == kFileListScanFrom) {
    mode = kFileListScanFirst;
  }
  if (path != list->path) {
    FSCopyPath(path, list->path);
  }
  list->num_entries = 0;
  list->window_start = 0;
  list->total_entries = 0;
  list->is_readable = false;
  Reading reading = {
      .list = list,
      .mode = mode,
      .anchor_kind = anchor_kind,
      .anchor_name = anchor_name,
      .accept_size = accept_size,
      .context = context,
  };
  if (list->path[0] != '\0') {
    const FileListEntry parent = {
        .kind = kFileListParent, .name = "..", .size = 0};
    ConsiderEntry(&reading, &parent);
  }
  if (!is_volume_mounted) {
    return;
  }
  list->is_readable = FSListFolder(list->path, TakeEntry, &reading) == FR_OK;
}

bool FileListEntryPath(
    const FileList* list, const FileListEntry* entry,
    char path[kFSMaxPath + 1]) {
  if (entry->kind == kFileListParent) {
    FSFolderOf(list->path, path);
    return true;
  }
  return FSJoin(list->path, entry->name, path);
}
