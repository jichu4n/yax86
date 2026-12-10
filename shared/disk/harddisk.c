#include "shared/disk/harddisk.h"

#include <stddef.h>

enum {
  // What a read from an out-of-range drive returns: what an undriven data bus
  // reads.
  kOpenBusByte = 0xFF,
};

static bool AcceptHardDiskSize(uint32_t size, void* context) {
  (void)context;
  return YHDCIsValidImageSize(size);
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
    if (!YHDCGeometryFromImage(
            first_sector, image->size, &drives->geometries[drive])) {
      DiskImageClose(image);
      image->status = kDiskImageWrongSize;
      continue;
    }
  }
}

void HardDiskDrivesAttachDrives(const HardDiskDrives* drives, YHDCState* hdc) {
  for (uint8_t drive = 0; drive < kNumHardDisks; ++drive) {
    if (drives->images[drive].status == kDiskImageOpen) {
      YHDCAttachDrive(hdc, drive, &drives->geometries[drive]);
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

const YHDCDriveGeometry* HardDiskDrivesGetGeometry(
    const HardDiskDrives* drives, HardDiskDrive drive) {
  return &drives->geometries[drive];
}

uint32_t HardDiskBlankSizeForMB(uint16_t megabytes) {
  if (megabytes < kHardDiskMinBlankMB || megabytes > kHardDiskMaxBlankMB) {
    return 0;
  }
  YHDCDriveGeometry geometry;
  if (!YHDCGeometryForSize(
          (uint32_t)megabytes * (uint32_t)kHardDiskBytesPerMB, &geometry)) {
    return 0;
  }
  return YHDCGeometryImageSize(&geometry);
}

uint16_t HardDiskSizeInMB(uint32_t image_size) {
  return (uint16_t)(((uint64_t)image_size + (uint64_t)kHardDiskBytesPerMB / 2) /
                    (uint64_t)kHardDiskBytesPerMB);
}
