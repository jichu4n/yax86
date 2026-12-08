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
  // The most entries a list holds. A folder with more lists the first ones
  // found and says it was cut short.
  kFileListMaxEntries = 64,
};

typedef enum FileListKind {
  // "..", the folder above.
  kFileListParent = 0,
  kFileListFolder,
  kFileListImage,
} FileListKind;

typedef struct FileListEntry {
  FileListKind kind;
  char name[kFSMaxName + 1];
  // An image's size in bytes, one of the sizes listed.
  uint32_t size;
} FileListEntry;

typedef struct FileList {
  // The folder listed.
  char path[kFSMaxPath + 1];
  FileListEntry entries[kFileListMaxEntries];
  uint8_t num_entries;
  // Whether the folder had more than kFileListMaxEntries.
  bool is_truncated;
  // Whether the folder could be read at all.
  bool is_readable;
} FileList;

// Returns whether a file of size bytes is a disk image the listing should
// include.
typedef bool (*FileListAcceptSize)(uint32_t size, void* context);

// Read the folder at path, listing the files whose byte length accept_size
// accepts as images, and every folder that is not hidden or a system folder.
// If is_volume_mounted is false, records path (and ".." when non-root) and
// leaves is_readable false without touching FatFs.
void FileListRead(
    FileList* list, const char* path, FileListAcceptSize accept_size,
    void* context, bool is_volume_mounted);

// The path of an entry of the list: the folder above for kFileListParent.
// Returns false if it would not fit in kFSMaxPath.
bool FileListEntryPath(
    const FileList* list, const FileListEntry* entry,
    char path[kFSMaxPath + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_FS_FILE_LIST_H
