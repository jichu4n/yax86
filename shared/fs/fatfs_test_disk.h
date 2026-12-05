// Minimal in-memory FAT12 RAM disk backing FatFs's disk_* callbacks for native
// GoogleTests.
#ifndef YAX86_SHARED_FS_FATFS_TEST_DISK_H
#define YAX86_SHARED_FS_FATFS_TEST_DISK_H

namespace fatfs_test {

// Format a fresh 128 KB (256-sector) FAT12 volume in memory and mark drive 0
// ready.
void FormatFreshFat12Disk();

// Format a fresh 16 MB (32768-sector) FAT16 volume in memory and mark drive 0
// ready, large enough for full floppy and 10 MB hard disk images.
void FormatFreshFat16Disk();

// Mark drive 0 as unavailable (simulating no SD card inserted).
void EjectDisk();

}  // namespace fatfs_test

#endif  // YAX86_SHARED_FS_FATFS_TEST_DISK_H
