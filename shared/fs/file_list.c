#include "shared/fs/file_list.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

// Compare two entries by kind ("..", then folders, then images), then by
// sort_key ignoring ASCII case, then by dir_index for a strict total order
// using only data in RAM.
static int CompareKeys(
    FileListKind kind_a, const char* key_a, uint16_t dir_a, FileListKind kind_b,
    const char* key_b, uint16_t dir_b, bool use_dir_index) {
  if (kind_a != kind_b) {
    return kind_a < kind_b ? -1 : 1;
  }
  const int cmp = strcasecmp(key_a, key_b);
  if (cmp != 0) {
    return cmp;
  }
  if (use_dir_index && dir_a != dir_b) {
    return dir_a < dir_b ? -1 : 1;
  }
  return 0;
}

static int CompareEntries(const FileListEntry* a, const FileListEntry* b) {
  return CompareKeys(
      a->kind, a->sort_key, a->dir_index, b->kind, b->sort_key, b->dir_index,
      true);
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
  while (i > 0 && CompareEntries(entry, &list->entries[i - 1]) < 0) {
    list->entries[i] = list->entries[i - 1];
    --i;
  }
  list->entries[i] = *entry;
}

// Keep the kFileListWindowSize largest entries in ascending order, counting
// how many smaller entries were displaced (which equals window_start).
static void KeepLargest(
    FileList* list, const FileListEntry* entry, uint16_t* displaced) {
  if (list->num_entries == kFileListWindowSize) {
    if (CompareEntries(entry, &list->entries[0]) <= 0) {
      if (*displaced < UINT16_MAX) {
        ++(*displaced);
      }
      return;
    }
    if (*displaced < UINT16_MAX) {
      ++(*displaced);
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
  ++list->num_entries;
  while (i > 0 && CompareEntries(entry, &list->entries[i - 1]) < 0) {
    list->entries[i] = list->entries[i - 1];
    --i;
  }
  list->entries[i] = *entry;
}

typedef struct Reading {
  FileList* list;
  FileListScanMode mode;
  FileListKind anchor_kind;
  const char* anchor_key;
  bool has_anchor_dir_index;
  uint16_t anchor_dir_index;
  FileListAcceptSize accept_size;
  FileListOnEntry on_entry;
  void* context;
  uint16_t dir_index;
} Reading;

static void ConsiderEntry(Reading* reading, const FileListEntry* entry) {
  FileList* list = reading->list;
  if (list->num_folder_entries < UINT16_MAX) {
    ++list->num_folder_entries;
  }
  switch (reading->mode) {
    case kFileListScanFirst:
      KeepSmallest(list, entry);
      break;
    case kFileListScanLast:
      KeepLargest(list, entry, &list->window_start);
      break;
    case kFileListScanAfter: {
      const int cmp = CompareKeys(
          entry->kind, entry->sort_key, entry->dir_index, reading->anchor_kind,
          reading->anchor_key, reading->anchor_dir_index,
          reading->has_anchor_dir_index);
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
      const int cmp = CompareKeys(
          entry->kind, entry->sort_key, entry->dir_index, reading->anchor_kind,
          reading->anchor_key, reading->anchor_dir_index,
          reading->has_anchor_dir_index);
      if (cmp < 0) {
        KeepLargest(list, entry, &list->window_start);
      }
      break;
    }
    case kFileListScanFrom: {
      const int cmp = CompareKeys(
          entry->kind, entry->sort_key, entry->dir_index, reading->anchor_kind,
          reading->anchor_key, reading->anchor_dir_index,
          reading->has_anchor_dir_index);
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

static bool IsEntrySkipped(const FILINFO* info) {
  return (info->fattrib & (AM_HID | AM_SYS)) != 0 ||
         (info->fname[0] == '?' && info->fname[1] == '\0');
}

static void CopySortKey(
    const char* name, char key[kFileListSortKeyLength + 1]) {
  size_t length = strlen(name);
  if (length > kFileListSortKeyLength) {
    length = kFileListSortKeyLength;
  }
  memcpy(key, name, length);
  key[length] = '\0';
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
  };
  if (!(info->fattrib & AM_DIR)) {
    if (reading->accept_size == NULL ||
        !reading->accept_size((uint32_t)info->fsize, reading->context)) {
      return true;
    }
    entry.kind = kFileListImage;
    entry.size = (uint32_t)info->fsize;
  }
  FSShortenName(info->fname, entry.name, kFileListDisplayNameLength);
  CopySortKey(info->fname, entry.sort_key);
  if (reading->on_entry != NULL) {
    reading->on_entry(entry.kind, info->fname, dir_index, reading->context);
  }
  ConsiderEntry(reading, &entry);
  return true;
}

void FileListRead(
    FileList* list, const char* path, const FileListScanOptions* options) {
  FileListScanMode mode = options->mode;
  FileListKind anchor_kind = kFileListParent;
  bool has_anchor_dir_index = false;
  uint16_t anchor_dir_index = 0;
  char anchor_key[kFileListSortKeyLength + 1] = "";
  if (options->anchor != NULL && options->anchor->name != NULL) {
    anchor_kind = options->anchor->kind;
    has_anchor_dir_index = options->anchor->has_dir_index;
    anchor_dir_index = options->anchor->dir_index;
    CopySortKey(options->anchor->name, anchor_key);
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
  Reading reading = {
      .list = list,
      .mode = mode,
      .anchor_kind = anchor_kind,
      .anchor_key = anchor_key,
      .has_anchor_dir_index = has_anchor_dir_index,
      .anchor_dir_index = anchor_dir_index,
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
        .name = "..",
        .sort_key = "..",
    };
    ConsiderEntry(&reading, &parent);
  }
  if (options->is_volume_mounted) {
    list->is_readable = FSListFolder(list->path, TakeEntry, &reading) == FR_OK;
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
