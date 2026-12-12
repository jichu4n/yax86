// A folder on a FatFs volume, read for a disk-image browser: the way up, the
// folders in it, and the disk images in it, each sorted by name. Paths are as
// shared/fs/fs_path.h has them.
#ifndef YAX86_SHARED_FS_FILE_LIST_H
#define YAX86_SHARED_FS_FILE_LIST_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/fs/fs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // The most entries a window holds at once, matching one screen of the file
  // browser (kListBoxRows).
  kFileListWindowSize = 12,
  // How many characters of an entry's name the window keeps for display: the
  // usable width of a 40-column box (kListBoxNarrowColumns - 6). Longer names
  // are shortened in the middle with '~', and full names are recovered from
  // dir_index when an entry is selected.
  kFileListDisplayNameLength = 34,
  // Leading characters of each entry's full name kept in RAM so sorting and
  // window paging run in a single directory pass without rereading on prefix
  // collisions.
  kFileListSortKeyLength = 64,
};

typedef enum FileListKind {
  // "..", the folder above.
  kFileListParent = 0,
  kFileListFolder,
  kFileListImage,
} FileListKind;

// Which window of a sorted folder listing a scan keeps.
typedef enum FileListScanMode {
  // The first kFileListWindowSize entries overall.
  kFileListScanFirst = 0,
  // The last kFileListWindowSize entries overall.
  kFileListScanLast,
  // The first kFileListWindowSize entries strictly after anchor.
  kFileListScanAfter,
  // The last kFileListWindowSize entries strictly before anchor.
  kFileListScanBefore,
  // The first kFileListWindowSize entries at or after anchor.
  kFileListScanFrom,
} FileListScanMode;

// A sort key used as the boundary for kFileListScanAfter, kFileListScanBefore,
// and kFileListScanFrom.
typedef struct FileListAnchor {
  FileListKind kind;
  // Prefix compared case-insensitively up to kFileListSortKeyLength characters.
  const char* name;
  // When true, tie-break equal sort_keys using dir_index (used when anchoring
  // on an entry from a previous window). When false, compare only kind and
  // sort_key.
  bool has_dir_index;
  uint16_t dir_index;
} FileListAnchor;

typedef struct FileListEntry {
  // An image's size in bytes (0 for folders and "..").
  uint32_t size;
  // Its position in the folder, counting in f_readdir() order and skipping
  // . and ..
  uint16_t dir_index;
  FileListKind kind;
  // Shortened display name for the browser row.
  char name[kFileListDisplayNameLength + 1];
  // First kFileListSortKeyLength characters of the full name, used for
  // case-insensitive sorting and window anchoring in a single pass.
  char sort_key[kFileListSortKeyLength + 1];
} FileListEntry;

typedef struct FileList {
  // The folder listed.
  char path[kFSMaxPath + 1];
  // The entries currently in the window, sorted by kind, then sort_key
  // (case-insensitive), then dir_index.
  FileListEntry entries[kFileListWindowSize];
  // How many of entries hold an entry.
  uint8_t num_entries;
  // The position of entries[0] in the folder: how many entries sort before the
  // window.
  uint16_t window_start;
  // How many accepted entries the folder holds in all (including ".." when not
  // at the root).
  uint16_t num_folder_entries;
  // Whether the folder could be read at all.
  bool is_readable;
} FileList;

// Returns whether a file of size bytes is a disk image the listing should
// include.
typedef bool (*FileListAcceptSize)(uint32_t size, void* context);

// Optional observer invoked once per accepted directory entry (excluding "..")
// during FileListRead(), with its kind, full filename, and 0-based directory
// position.
typedef void (*FileListOnEntry)(
    FileListKind kind, const char* full_name, uint16_t dir_index,
    void* context);

typedef struct FileListScanOptions {
  FileListScanMode mode;
  // Boundary anchor for After, Before, and From modes (ignored for First/Last).
  // anchor->name may point into list itself (such as entries[i].sort_key).
  const FileListAnchor* anchor;
  // Filter for disk image file sizes.
  FileListAcceptSize accept_size;
  // Optional observer for each accepted directory entry, or NULL.
  FileListOnEntry on_entry;
  // Context passed to accept_size and on_entry.
  void* context;
  // Whether the FatFs volume is mounted; false records path (and ".." when
  // non-root) and leaves is_readable false without touching FatFs.
  bool is_volume_mounted;
} FileListScanOptions;

// Read one window of the folder at path, listing the files whose byte length
// accept_size accepts as images, and every folder that is not hidden, system,
// or an unopenable "?" entry. Entries are sorted by kind ("..", then folders,
// then images), then by the first kFileListSortKeyLength characters of their
// name ignoring ASCII case, then by dir_index. path may point into list->path.
void FileListRead(
    FileList* list, const char* path, const FileListScanOptions* options);

// Recover the full filename of an entry in list by rereading list->path to
// entry->dir_index and checking that its kind, size, and shortened display
// name still match. For kFileListParent, writes ".." without touching the
// card. Returns false if the folder changed under the window or could not be
// read.
bool FileListResolveEntryName(
    const FileList* list, const FileListEntry* entry,
    char name[kFSMaxName + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_FS_FILE_LIST_H
