#include "shared/disk/floppy_fatfs.h"

#include <stddef.h>

enum {
  // What a read from beyond the built-in floppy returns: what an undriven
  // data bus reads.
  kOpenBusByte = 0xFF,
};

static DiskImageStatus OpenDriveImage(
    FloppyDrives* drives, FloppyDrive drive, const char* path,
    DiskImageStatus card_status) {
  FSCopyPath(path, drives->paths[drive]);
  DiskImage* image = &drives->images[drive];
  if (card_status != kDiskImageOpen) {
    image->path = drives->paths[drive];
    image->status = card_status;
    drives->formats[drive] = NULL;
    return card_status;
  }
  const DiskImageStatus status = DiskImageFatFsOpenSizes(
      image, drives->paths[drive], YFDCFormatImageSizes, Y_FDC_NUM_FORMATS,
      drives->now_us);
  if (status != kDiskImageOpen) {
    drives->formats[drive] = NULL;
    return status;
  }
  const YFDCDiskFormat* format = YFDCFindFormat(image->size);
  if (!YFDCDoesDriveTypeSupportFormat(drives->drive_types[drive], format)) {
    DiskImageClose(image);
    image->status = kDiskImageIncompatibleDrive;
    drives->formats[drive] = NULL;
    return kDiskImageIncompatibleDrive;
  }
  drives->formats[drive] = format;
  return kDiskImageOpen;
}

void FloppyDrivesOpen(
    FloppyDrives* drives, const char* const paths[kNumFloppyDrives],
    const YFDCDriveType drive_types[kNumFloppyDrives], FloppyBuiltIn built_in,
    bool is_built_in, DiskImageStatus card_status, DiskImageClockFn now_us,
    DiskImageStatus opened[kNumFloppyDrives]) {
  drives->built_in = built_in;
  drives->now_us = now_us;
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    DiskImage* image = &drives->images[drive];
    drives->drive_types[drive] = drive_types[drive] != Y_FDC_DRIVE_TYPE_NONE
                                     ? drive_types[drive]
                                     : Y_FDC_DRIVE_TYPE_360KB;
    drives->formats[drive] = NULL;
    image->path = NULL;
    if (paths[drive] == NULL || paths[drive][0] == '\0') {
      image->status = kDiskImageEjected;
    } else {
      OpenDriveImage(drives, (FloppyDrive)drive, paths[drive], card_status);
    }
    if (opened != NULL) {
      opened[drive] = image->status;
    }
  }
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    if (drives->images[drive].status != kDiskImageOpen) {
      drives->images[drive].status = kDiskImageEjected;
    }
  }
  drives->is_built_in = is_built_in;
  if (is_built_in) {
    // Why drive A has no image on the card, for the status page and report.
    DiskImage* image = &drives->images[kFloppyDriveA];
    image->status =
        card_status != kDiskImageOpen ? card_status : kDiskImageNotFound;
    drives->formats[kFloppyDriveA] = &YFDCFormat360KB;
    if (opened != NULL) {
      opened[kFloppyDriveA] = image->status;
    }
  }
}

void FloppyDrivesClose(FloppyDrives* drives) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    DiskImageClose(&drives->images[drive]);
    drives->formats[drive] = NULL;
  }
  drives->is_built_in = false;
}

void FloppyDrivesAttachDisks(const FloppyDrives* drives, YFDCState* fdc) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    if (drives->formats[drive] != NULL) {
      YFDCInsertDisk(fdc, drive, drives->formats[drive]);
    }
  }
}

uint8_t FloppyDrivesReadByte(
    FloppyDrives* drives, uint8_t drive, uint32_t offset) {
  if (drive == kFloppyDriveA && drives->is_built_in) {
    return drives->built_in.data != NULL && offset < drives->built_in.size
               ? drives->built_in.data[offset]
               : kOpenBusByte;
  }
  if (drive >= kNumFloppyDrives) {
    return kOpenBusByte;
  }
  return DiskImageReadByte(&drives->images[drive], offset);
}

void FloppyDrivesWriteByte(
    FloppyDrives* drives, uint8_t drive, uint32_t offset, uint8_t value) {
  if ((drive == kFloppyDriveA && drives->is_built_in) ||
      drive >= kNumFloppyDrives) {
    return;
  }
  DiskImageWriteByte(&drives->images[drive], offset, value);
}

const DiskImage* FloppyDrivesGetImage(
    const FloppyDrives* drives, FloppyDrive drive) {
  return &drives->images[drive];
}

YFDCDriveType FloppyDrivesGetDriveType(
    const FloppyDrives* drives, FloppyDrive drive) {
  return drives->drive_types[drive];
}

FloppyDrive FloppyDrivesDriveHolding(
    const FloppyDrives* drives, const char* path) {
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    const DiskImage* image = &drives->images[drive];
    if (image->status == kDiskImageOpen && FSIsSamePath(image->path, path)) {
      return (FloppyDrive)drive;
    }
  }
  return kNumFloppyDrives;
}

void FloppyDrivesEject(
    FloppyDrives* drives, YFDCState* fdc, FloppyDrive drive) {
  DiskImageClose(&drives->images[drive]);
  drives->formats[drive] = NULL;
  if (drive == kFloppyDriveA) {
    drives->is_built_in = false;
  }
  YFDCEjectDisk(fdc, drive);
}

DiskImageStatus FloppyDrivesInsertImage(
    FloppyDrives* drives, YFDCState* fdc, FloppyDrive drive, const char* path,
    DiskImageStatus card_status) {
  FloppyDrivesEject(drives, fdc, drive);
  const DiskImageStatus status =
      OpenDriveImage(drives, drive, path, card_status);
  if (status != kDiskImageOpen) {
    // Nothing to fall back to: the drive stays empty.
    drives->images[drive].status = kDiskImageEjected;
    return status;
  }
  YFDCInsertDisk(fdc, drive, drives->formats[drive]);
  return status;
}
