#include "shared/fs/file_list.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

enum {
  // Number of leading characters FSShortenName() keeps verbatim before '~' when
  // shortening a name longer than kFileListDisplayNameLength.
  kDisplayHeadLength = (kFileListDisplayNameLength - 1) / 2,
};

// Compare two full names by kind ("..", then folders, then images), then by
// name ignoring ASCII case.
static int CompareKindAndName(
    FileListKind kind_a, const char* name_a, FileListKind kind_b,
    const char* name_b) {
  if (kind_a != kind_b) {
    return kind_a < kind_b ? -1 : 1;
  }
  return strcasecmp(name_a, name_b);
}

// Compare an incoming entry (with its full name) against a compact window slot.
// When the slot holds a full name, compares directly; when the slot is
// shortened, compares the exact leading prefix first and only reads the slot's
// full name from the folder on a prefix collision.
static int CompareIncomingToSlot(
    const FileList* list, FileListKind kind, const char* full_name,
    const FileListEntry* slot) {
  if (kind != slot->kind) {
    return kind < slot->kind ? -1 : 1;
  }
  if (!slot->is_truncated) {
    return strcasecmp(full_name, slot->name);
  }
  const int prefix_cmp = strncasecmp(full_name, slot->name, kDisplayHeadLength);
  if (prefix_cmp != 0) {
    return prefix_cmp;
  }
  DIR dir;
  if (f_opendir(&dir, list->path) != FR_OK) {
    return strcasecmp(full_name, slot->name);
  }
  FILINFO info;
  int cmp = strcasecmp(full_name, slot->name);
  uint16_t index = 0;
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
    if (strcmp(info.fname, ".") == 0 || strcmp(info.fname, "..") == 0) {
      continue;
    }
    if (index == slot->dir_index) {
      cmp = strcasecmp(full_name, info.fname);
      break;
    }
    if (index == UINT16_MAX) {
      break;
    }
    ++index;
  }
  f_closedir(&dir);
  return cmp;
}

// Keep the kFileListWindowSize smallest entries in ascending order.
static void KeepSmallest(
    FileList* list, const FileListEntry* entry, const char* full_name) {
  if (list->num_entries == kFileListWindowSize &&
      CompareIncomingToSlot(
          list, entry->kind, full_name,
          &list->entries[kFileListWindowSize - 1]) >= 0) {
    return;
  }
  uint8_t i = list->num_entries < kFileListWindowSize
                  ? list->num_entries
                  : (uint8_t)(kFileListWindowSize - 1);
  if (list->num_entries < kFileListWindowSize) {
    ++list->num_entries;
  }
  while (i > 0 &&
         CompareIncomingToSlot(
             list, entry->kind, full_name, &list->entries[i - 1]) < 0) {
    list->entries[i] = list->entries[i - 1];
    --i;
  }
  list->entries[i] = *entry;
}

// Keep the kFileListWindowSize largest entries in ascending order, counting
// every entry that falls before entries[0] in *num_before.
static void KeepLargest(
    FileList* list, const FileListEntry* entry, const char* full_name,
    uint16_t* num_before) {
  if (list->num_entries == kFileListWindowSize) {
    if (*num_before < UINT16_MAX) {
      ++*num_before;
    }
    if (CompareIncomingToSlot(
            list, entry->kind, full_name, &list->entries[0]) <= 0) {
      return;
    }
    uint8_t i = 0;
    while (i + 1 < kFileListWindowSize &&
           CompareIncomingToSlot(
               list, entry->kind, full_name, &list->entries[i + 1]) > 0) {
      list->entries[i] = list->entries[i + 1];
      ++i;
    }
    list->entries[i] = *entry;
    return;
  }
  uint8_t i = list->num_entries;
  while (i > 0 &&
         CompareIncomingToSlot(
             list, entry->kind, full_name, &list->entries[i - 1]) < 0) {
    list->entries[i] = list->entries[i - 1];
    --i;
  }
  list->entries[i] = *entry;
  ++list->num_entries;
}

// A listing under way: the window, scan mode, boundary anchor, and callbacks.
typedef struct Reading {
  FileList* list;
  FileListScanMode mode;
  FileListKind anchor_kind;
  const char* anchor_name;
  FileListAcceptSize accept_size;
  FileListOnEntry on_entry;
  void* context;
  uint16_t dir_index;
} Reading;

static void ConsiderEntry(
    Reading* reading, const FileListEntry* entry, const char* full_name) {
  FileList* list = reading->list;
  if (list->num_folder_entries < UINT16_MAX) {
    ++list->num_folder_entries;
  }
  switch (reading->mode) {
    case kFileListScanFirst:
      KeepSmallest(list, entry, full_name);
      break;
    case kFileListScanLast:
      KeepLargest(list, entry, full_name, &list->window_start);
      break;
    case kFileListScanAfter: {
      const int cmp = CompareKindAndName(
          entry->kind, full_name, reading->anchor_kind, reading->anchor_name);
      if (cmp <= 0) {
        if (list->window_start < UINT16_MAX) {
          ++list->window_start;
        }
      } else {
        KeepSmallest(list, entry, full_name);
      }
      break;
    }
    case kFileListScanBefore: {
      const int cmp = CompareKindAndName(
          entry->kind, full_name, reading->anchor_kind, reading->anchor_name);
      if (cmp < 0) {
        KeepLargest(list, entry, full_name, &list->window_start);
      }
      break;
    }
    case kFileListScanFrom: {
      const int cmp = CompareKindAndName(
          entry->kind, full_name, reading->anchor_kind, reading->anchor_name);
      if (cmp < 0) {
        if (list->window_start < UINT16_MAX) {
          ++list->window_start;
        }
      } else {
        KeepSmallest(list, entry, full_name);
      }
      break;
    }
  }
}

static bool IsEntrySkipped(const FILINFO* info) {
  return (info->fattrib & (AM_HID | AM_SYS)) != 0 ||
         (info->fname[0] == '?' && info->fname[1] == '\0');
}

static bool TakeEntry(const FILINFO* info, void* context) {
  Reading* reading = context;
  const uint16_t dir_index = reading->dir_index;
  if (reading->dir_index < UINT16_MAX) {
    ++reading->dir_index;
  }
  if (IsEntrySkipped(info)) {
    return true;
  }
  FileListEntry entry = {
      .size = 0,
      .dir_index = dir_index,
      .kind = kFileListFolder,
      .is_truncated = false,
  };
  if (!(info->fattrib & AM_DIR)) {
    if (reading->accept_size == NULL ||
        !reading->accept_size((uint32_t)info->fsize, reading->context)) {
      return true;
    }
    entry.kind = kFileListImage;
    entry.size = (uint32_t)info->fsize;
  }
  const size_t full_length = strlen(info->fname);
  entry.is_truncated = full_length > kFileListDisplayNameLength;
  FSShortenName(info->fname, entry.name, kFileListDisplayNameLength);
  if (reading->on_entry != NULL) {
    reading->on_entry(entry.kind, info->fname, dir_index, reading->context);
  }
  ConsiderEntry(reading, &entry, info->fname);
  return true;
}

// Fill list->first_name and/or list->last_name from the folder when either edge
// entry was shortened, using a single directory pass.
static void ResolveEdgeNames(FileList* list, bool need_first, bool need_last) {
  DIR dir;
  if (f_opendir(&dir, list->path) != FR_OK) {
    return;
  }
  const uint16_t first_dir = list->entries[0].dir_index;
  const uint16_t last_dir = list->entries[list->num_entries - 1].dir_index;
  FILINFO info;
  uint16_t index = 0;
  while ((need_first || need_last) && f_readdir(&dir, &info) == FR_OK &&
         info.fname[0] != '\0') {
    if (strcmp(info.fname, ".") == 0 || strcmp(info.fname, "..") == 0) {
      continue;
    }
    if (need_first && index == first_dir) {
      snprintf(list->first_name, sizeof(list->first_name), "%s", info.fname);
      need_first = false;
    }
    if (need_last && index == last_dir) {
      snprintf(list->last_name, sizeof(list->last_name), "%s", info.fname);
      need_last = false;
    }
    if (index == UINT16_MAX) {
      break;
    }
    ++index;
  }
  f_closedir(&dir);
}

void FileListRead(
    FileList* list, const char* path, const FileListScanOptions* options) {
  FileListScanMode mode = options->mode;
  FileListKind anchor_kind = kFileListParent;
  char anchor_name[kFSMaxName + 1] = "";
  if (options->anchor != NULL && options->anchor->name != NULL) {
    anchor_kind = options->anchor->kind;
    snprintf(anchor_name, sizeof(anchor_name), "%s", options->anchor->name);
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
  list->num_folder_entries = 0;
  list->is_readable = false;
  list->first_name[0] = '\0';
  list->last_name[0] = '\0';
  Reading reading = {
      .list = list,
      .mode = mode,
      .anchor_kind = anchor_kind,
      .anchor_name = anchor_name,
      .accept_size = options->accept_size,
      .on_entry = options->on_entry,
      .context = options->context,
      .dir_index = 0,
  };
  if (list->path[0] != '\0') {
    const FileListEntry parent = {
        .size = 0,
        .dir_index = 0,
        .kind = kFileListParent,
        .is_truncated = false,
        .name = "..",
    };
    ConsiderEntry(&reading, &parent, "..");
  }
  if (options->is_volume_mounted) {
    list->is_readable = FSListFolder(list->path, TakeEntry, &reading) == FR_OK;
  }
  if (list->num_entries > 0) {
    const FileListEntry* first = &list->entries[0];
    const FileListEntry* last = &list->entries[list->num_entries - 1];
    const bool need_first = first->is_truncated;
    const bool need_last = last->is_truncated;
    if (!need_first) {
      snprintf(list->first_name, sizeof(list->first_name), "%s", first->name);
    }
    if (!need_last) {
      snprintf(list->last_name, sizeof(list->last_name), "%s", last->name);
    }
    if (need_first || need_last) {
      ResolveEdgeNames(list, need_first, need_last);
    }
  }
}

bool FileListResolveEntryName(
    const FileList* list, const FileListEntry* entry,
    char name[kFSMaxName + 1]) {
  if (entry->kind == kFileListParent) {
    snprintf(name, kFSMaxName + 1, "..");
    return true;
  }
  DIR dir;
  if (f_opendir(&dir, list->path) != FR_OK) {
    return false;
  }
  FILINFO info;
  uint16_t index = 0;
  bool did_match = false;
  while (f_readdir(&dir, &info) == FR_OK && info.fname[0] != '\0') {
    if (strcmp(info.fname, ".") == 0 || strcmp(info.fname, "..") == 0) {
      continue;
    }
    if (index == entry->dir_index) {
      if (!IsEntrySkipped(&info)) {
        const FileListKind kind =
            (info.fattrib & AM_DIR) ? kFileListFolder : kFileListImage;
        const uint32_t size = kind == kFileListImage ? (uint32_t)info.fsize : 0;
        char shown[kFileListDisplayNameLength + 1];
        FSShortenName(info.fname, shown, kFileListDisplayNameLength);
        if (kind == entry->kind && size == entry->size &&
            strcmp(shown, entry->name) == 0) {
          snprintf(name, kFSMaxName + 1, "%s", info.fname);
          did_match = true;
        }
      }
      break;
    }
    if (index == UINT16_MAX) {
      break;
    }
    ++index;
  }
  f_closedir(&dir);
  return did_match;
}
