// Minimal in-memory FAT12 RAM disk backing FatFs's disk_* callbacks for native
// GoogleTests.
#ifndef YAX86_SHARED_FS_FATFS_TEST_DISK_H
#define YAX86_SHARED_FS_FATFS_TEST_DISK_H

#include <cstdint>
#include <string>

namespace fatfs_test {

// Format a fresh 128 KB (256-sector) FAT12 volume in memory and mark drive 0
// ready.
void FormatFreshFat12Disk();

// Format a fresh 16 MB (32768-sector) FAT16 volume in memory and mark drive 0
// ready, large enough for full floppy and 10 MB hard disk images.
void FormatFreshFat16Disk();

// Mark drive 0 as unavailable (simulating no SD card inserted).
void EjectDisk();

// Reset and query the cumulative number of 512-byte sectors read via
// disk_read() on the in-memory test disk.
void ResetReadSectorCount();
uint64_t ReadSectorCount();

// Set FAT attribute bits (e.g. AM_HID, AM_SYS) on every 32-byte slot across
// the whole disk image (file data included) whose first 11 bytes match the
// space-padded uppercase 8.3 name (e.g. "HIDDEN  IMG"). Callers should not use
// this on a disk whose file contents contain the same 11-byte sequence. Returns
// the number of slots updated.
int SetFatEntryAttr(const char* name_11, uint8_t attr_bits);

// Create or overwrite path on the mounted test volume with text.
void WriteFile(const char* path, const std::string& text);

// Read the entire contents of path from the mounted test volume.
std::string ReadFile(const char* path);

}  // namespace fatfs_test

#endif  // YAX86_SHARED_FS_FATFS_TEST_DISK_H
