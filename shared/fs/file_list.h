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
  const char* name;
} FileListAnchor;

typedef struct FileListEntry {
  FileListKind kind;
  char name[kFSMaxName + 1];
  // An image's size in bytes, one of the sizes listed.
  uint32_t size;
} FileListEntry;

typedef struct FileList {
  // The folder listed.
  char path[kFSMaxPath + 1];
  // The entries currently in the window, sorted by kind then name
  // (case-insensitive).
  FileListEntry entries[kFileListWindowSize];
  // Number of valid entries in entries[] (0..kFileListWindowSize).
  uint8_t num_entries;
  // 0-based position of entries[0] in the sorted folder listing (the count of
  // accepted entries sorting before the window).
  uint16_t window_start;
  // Total number of accepted entries in the folder (including ".." when not at
  // the root).
  uint16_t total_entries;
  // Whether the folder could be read at all.
  bool is_readable;
} FileList;

// Returns whether a file of size bytes is a disk image the listing should
// include.
typedef bool (*FileListAcceptSize)(uint32_t size, void* context);

// Read one window of the folder at path, listing the files whose byte length
// accept_size accepts as images, and every folder that is not hidden or a
// system folder. Entries are sorted by kind ("..", then folders, then images)
// and then by name ignoring ASCII case. anchor is required for After, Before,
// and From modes and ignored for First and Last; path and anchor->name may
// point into list itself. If is_volume_mounted is false, records path (and ".."
// when non-root) and leaves is_readable false without touching FatFs.
void FileListRead(
    FileList* list, const char* path, FileListScanMode mode,
    const FileListAnchor* anchor, FileListAcceptSize accept_size, void* context,
    bool is_volume_mounted);

// The path of an entry of the list: the folder above for kFileListParent.
// Returns false if it would not fit in kFSMaxPath.
bool FileListEntryPath(
    const FileList* list, const FileListEntry* entry,
    char path[kFSMaxPath + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_FS_FILE_LIST_H
