// The hard disks: FatFs-backed 10MB images on a mounted volume as the hard disk
// controller's master and slave.
//
// An image is the core's 10MB drive (306 cylinders of 4 heads and 17 sectors),
// and what the guest writes to it is written to the card. A drive with no open
// image is not attached.
#ifndef YAX86_SHARED_DISK_HARDDISK_FATFS_H
#define YAX86_SHARED_DISK_HARDDISK_FATFS_H

#include <stdint.h>

#include "core/hdc.h"
#include "shared/disk/disk_image_fatfs.h"
#include "shared/fs/fs_path.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef enum HardDiskDrive {
  kHardDisk1 = 0,
  kHardDisk2,
  kNumHardDisks,
} HardDiskDrive;

typedef struct HardDiskDrives {
  DiskImage images[kNumHardDisks];
  // Copies of the open images' paths, which images[i].path points to.
  char paths[kNumHardDisks][kFSMaxPath + 1];
} HardDiskDrives;

// Open each drive's image on a mounted FatFs volume: a path from the card's
// root, or NULL or empty for none, which leaves the drive kDiskImageEjected.
// card_status is kDiskImageOpen when mounted, or why it is not. The paths are
// copied. Call before HardDiskDrivesAttachDrives().
void HardDiskDrivesOpen(
    HardDiskDrives* drives, const char* const paths[kNumHardDisks],
    DiskImageStatus card_status, DiskImageClockFn now_us);

// Close all open hard disk images, flushing any pending sector writes.
void HardDiskDrivesClose(HardDiskDrives* drives);

// Attach the drives whose images opened to hdc. The caller wires
// hdc->config.read_image_byte / write_image_byte to HardDiskDrivesReadByte() /
// HardDiskDrivesWriteByte() without overwriting hdc->config.context.
void HardDiskDrivesAttachDrives(const HardDiskDrives* drives, YHDCState* hdc);

// Read or write a byte from a hard disk drive's open image.
uint8_t HardDiskDrivesReadByte(
    HardDiskDrives* drives, uint8_t drive, uint32_t offset);
void HardDiskDrivesWriteByte(
    HardDiskDrives* drives, uint8_t drive, uint32_t offset, uint8_t value);

// A drive's image on the card: whether it opened, and what it has cost.
const DiskImage* HardDiskDrivesGetImage(
    const HardDiskDrives* drives, HardDiskDrive drive);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_DISK_HARDDISK_FATFS_H
