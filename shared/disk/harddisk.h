// The hard disks: FatFs-backed images on a mounted volume as the hard disk
// controller's master and slave.
//
// Any image accepted by YHDCGeometryFromImage() (a whole number of
// 512-byte sectors larger than 1.44MB up to 504MB) can be attached, with its
// geometry read from a valid MBR partition table in sector 0 or computed from
// its size. What the guest writes is written to the card. A drive with no open
// image is not attached.
#ifndef YAX86_SHARED_DISK_HARDDISK_H
#define YAX86_SHARED_DISK_HARDDISK_H

#include <stdint.h>

#include "core/hdc.h"
#include "shared/disk/disk_image.h"
#include "shared/fs/fs_path.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef enum HardDiskDrive {
  kHardDisk1 = 0,
  kHardDisk2,
  kNumHardDisks,
} HardDiskDrive;

enum {
  // Megabyte unit and target bounds for creating a new blank hard disk image.
  kHardDiskBytesPerMB = 1024 * 1024,
  kHardDiskMinBlankMB = 2,
  kHardDiskMaxBlankMB = 504,
  kHardDiskDefaultBlankMB = 20,
};

// Returns the cylinder-rounded byte length of a new blank hard disk image for
// a target size in megabytes (1MB = 1,048,576 bytes) in [kHardDiskMinBlankMB,
// kHardDiskMaxBlankMB], or 0 if out of range.
uint32_t HardDiskBlankSizeForMB(uint16_t megabytes);

// Returns image_size rounded to the nearest megabyte (1MB = 1,048,576 bytes).
uint16_t HardDiskSizeInMB(uint32_t image_size);

typedef struct HardDiskDrives {
  DiskImage images[kNumHardDisks];
  // Geometry chosen for each open drive's image.
  YHDCDriveGeometry geometries[kNumHardDisks];
  // Copies of the open images' paths, which images[i].path points to.
  char paths[kNumHardDisks][kFSMaxPath + 1];
} HardDiskDrives;

// Open each drive's image on a mounted FatFs volume: a path from the card's
// root, or NULL or empty for none, which leaves the drive kDiskImageEjected.
// card_status is kDiskImageOpen when mounted, or why it is not. The paths are
// copied. Call before HardDiskDrivesAttachDrives().
void HardDiskDrivesOpen(
    HardDiskDrives* drives, const char* const paths[kNumHardDisks],
    DiskImageStatus card_status, DiskImageClock now_us);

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

// The geometry chosen for a drive's open image (zeroed when not open).
const YHDCDriveGeometry* HardDiskDrivesGetGeometry(
    const HardDiskDrives* drives, HardDiskDrive drive);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_DISK_HARDDISK_H
