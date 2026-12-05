#include "shared/disk/harddisk_fatfs.h"

#include <stddef.h>

enum {
  // What a read from an out-of-range drive returns: what an undriven data bus
  // reads.
  kOpenBusByte = 0xFF,
};

void HardDiskDrivesOpen(
    HardDiskDrives* drives, const char* const paths[kNumHardDisks],
    DiskImageStatus card_status, DiskImageClockFn now_us) {
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    DiskImage* image = &drives->images[drive];
    image->path = NULL;
    if (paths[drive] == NULL || paths[drive][0] == '\0') {
      image->status = kDiskImageEjected;
      continue;
    }
    FSCopyPath(paths[drive], drives->paths[drive]);
    if (card_status != kDiskImageOpen) {
      image->path = drives->paths[drive];
      image->status = card_status;
      continue;
    }
    DiskImageFatFsOpen(
        image, drives->paths[drive], Y_HDC_GEOMETRY_10MB_IMAGE_SIZE, now_us);
  }
}

void HardDiskDrivesClose(HardDiskDrives* drives) {
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    DiskImageClose(&drives->images[drive]);
  }
}

void HardDiskDrivesAttachDrives(const HardDiskDrives* drives, YHDCState* hdc) {
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    if (drives->images[drive].status == kDiskImageOpen) {
      YHDCAttachDrive(hdc, drive, &YHDCGeometry10MB);
    }
  }
}

uint8_t HardDiskDrivesReadByte(
    HardDiskDrives* drives, uint8_t drive, uint32_t offset) {
  if (drive >= kNumHardDisks) {
    return kOpenBusByte;
  }
  return DiskImageReadByte(&drives->images[drive], offset);
}

void HardDiskDrivesWriteByte(
    HardDiskDrives* drives, uint8_t drive, uint32_t offset, uint8_t value) {
  if (drive >= kNumHardDisks) {
    return;
  }
  DiskImageWriteByte(&drives->images[drive], offset, value);
}

const DiskImage* HardDiskDrivesGetImage(
    const HardDiskDrives* drives, HardDiskDrive drive) {
  return &drives->images[drive];
}
