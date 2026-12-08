#include "shared/disk/harddisk.h"

#include <stddef.h>

#include "shared/disk/hard_disk_geometry.h"

enum {
  // What a read from an out-of-range drive returns: what an undriven data bus
  // reads.
  kOpenBusByte = 0xFF,
};

static bool AcceptHardDiskSize(uint32_t size, void* context) {
  (void)context;
  return HardDiskGeometryIsValidImageSize(size);
}

void HardDiskDrivesOpen(
    HardDiskDrives* drives, const char* const paths[kNumHardDisks],
    DiskImageStatus card_status, DiskImageClock now_us) {
  static const YHDCDriveGeometry kZeroGeometry = {0};
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    DiskImage* image = &drives->images[drive];
    image->path = NULL;
    drives->geometries[drive] = kZeroGeometry;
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
    if (DiskImageOpenWithFilter(
            image, drives->paths[drive], AcceptHardDiskSize, NULL, now_us) !=
        kDiskImageOpen) {
      continue;
    }
    uint8_t first_sector[Y_HDC_SECTOR_SIZE];
    if (!DiskImageReadSectors(image, 0, first_sector, 1)) {
      DiskImageClose(image);
      image->status = kDiskImageCardNotAnswering;
      continue;
    }
    if (!HardDiskGeometryFromImage(
            first_sector, image->size, &drives->geometries[drive])) {
      DiskImageClose(image);
      image->status = kDiskImageWrongSize;
      continue;
    }
  }
}

bool HardDiskDrivesAttachDrives(const HardDiskDrives* drives, YHDCState* hdc) {
  bool is_all_attached = true;
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    if (drives->images[drive].status == kDiskImageOpen) {
      if (!YHDCAttachDrive(hdc, drive, &drives->geometries[drive])) {
        is_all_attached = false;
      }
    }
  }
  return is_all_attached;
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

const YHDCDriveGeometry* HardDiskDrivesGetGeometry(
    const HardDiskDrives* drives, HardDiskDrive drive) {
  return &drives->geometries[drive];
}
