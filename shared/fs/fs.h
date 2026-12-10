// FatFs directory and whole-folder helpers: existence checks, error
// descriptions, folder listings, recursive size/copy/delete, and zero-filled
// file creation. Pure path manipulation lives in fs_path.h.
#ifndef YAX86_SHARED_FS_FS_H
#define YAX86_SHARED_FS_FS_H

#include <stdbool.h>
#include <stdint.h>

#include "ff.h"
#include "shared/fs/fs_path.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// Whether path is a file or a folder on the card.
bool FSExists(const char* path);

// Read the byte length of the file at path into *size. Returns false if path
// does not exist or is a folder.
bool FSFileSize(const char* path, uint32_t* size);

// Read the volume's free space in bytes (into *free_bytes if non-NULL) and
// cluster size in bytes (into *cluster_size if non-NULL).
FRESULT FSFreeSpace(uint64_t* free_bytes, uint32_t* cluster_size);

// Why the card would not do something, as a problem says it: "the card is
// full".
const char* FSDescribeResult(FRESULT result);

// What a listing hands each entry of a folder: the entry, and the caller's
// context. Returns false to stop the listing.
typedef bool (*FSVisit)(const FILINFO* info, void* context);

// Hand every entry of the folder at path to visit, in the order the card keeps
// them - "." and ".." left out, should FatFs ever list them. Returns how
// reading the folder went.
FRESULT FSListFolder(const char* path, FSVisit visit, void* context);

// How a copy is going, in bytes, called after each piece is written.
typedef void (*FSProgress)(uint64_t done, uint64_t total);

// A copy or a write of whole files under way: the buffer they go through,
// whose length is a whole number of the card's blocks, so that each piece goes
// to and from the card a run of blocks at a time; and how far it has come of
// how much.
typedef struct FSTransfer {
  // Caller-owned scratch buffer used for block-sized reads and writes.
  uint8_t* buffer;
  // Length of buffer in bytes.
  uint32_t buffer_size;
  // Optional callback invoked after each chunk is written, or NULL.
  FSProgress progress;
  // Cumulative bytes written so far across the transfer.
  uint64_t done;
  // Total expected bytes for progress reporting.
  uint64_t total;
} FSTransfer;

// The bytes of every file in the folder at path, at any depth.
uint64_t FSFolderSize(const char* path);

// The bytes every file and subfolder in path (including path itself) occupies
// when rounded up to cluster_size-byte clusters.
uint64_t FSFolderAllocatedSize(const char* path, uint32_t cluster_size);

// Make the folder to, and copy everything in the folder from into it, at any
// depth. On a failure what was made of to is deleted.
FRESULT FSCopyFolder(const char* from, const char* to, FSTransfer* transfer);

// Write a new file at path of size zeros, through transfer's buffer, which it
// zeroes first, calling its progress as it goes.
FRESULT FSWriteZeros(const char* path, uint32_t size, FSTransfer* transfer);

// Create a new file of size bytes at path by allocating a contiguous block
// with f_expand() and zeroing only the first zero_bytes bytes (leaving the
// rest with whatever data was already on the card). If no contiguous run of
// clusters is available, falls back to writing size zeros the whole way.
FRESULT FSAllocateBlankFile(
    const char* path, uint32_t size, uint32_t zero_bytes, FSTransfer* transfer);

// Delete the folder at path and everything in it, at any depth. last, if not
// NULL, is a file directly in it deleted after everything else, so that a
// delete cut short still leaves it.
FRESULT FSDeleteFolder(const char* path, const char* last);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_FS_FS_H
