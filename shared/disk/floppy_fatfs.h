// The floppies in drives A and B, backed by FatFs disk images or a caller-owned
// built-in 360KB image in flash.
//
// Each drive holds the image its VM's configuration names - a 360KB, 720KB,
// 1.2MB or 1.44MB floppy on the volume that its drive type accepts - or
// nothing. With no VM to start, drive A holds the built-in 360KB boot floppy
// and drive B is empty. What the guest writes to an image on the card is
// written to the card; writes to the built-in floppy are dropped.
#ifndef YAX86_SHARED_DISK_FLOPPY_FATFS_H
#define YAX86_SHARED_DISK_FLOPPY_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdc.h"
#include "shared/disk/disk_image_fatfs.h"
#include "shared/fs/fs_path.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef enum FloppyDrive {
  kFloppyDriveA = 0,
  kFloppyDriveB,
  kNumFloppyDrives,
} FloppyDrive;

// A read-only built-in 360KB floppy image (for booting without a VM).
typedef struct FloppyBuiltIn {
  const uint8_t* data;
  uint32_t size;
} FloppyBuiltIn;

typedef struct FloppyDrives {
  DiskImage images[kNumFloppyDrives];
  // The configured mechanism type of each drive.
  YFDCDriveType drive_types[kNumFloppyDrives];
  // The format of the disk in each drive, or NULL when empty.
  const YFDCDiskFormat* formats[kNumFloppyDrives];
  // Copies of the open images' paths, which images[i].path points to.
  char paths[kNumFloppyDrives][kFSMaxPath + 1];
  FloppyBuiltIn built_in;
  // Whether drive A holds built_in.
  bool is_built_in;
  DiskImageClockFn now_us;
} FloppyDrives;

// Open each drive's image on a mounted FatFs volume: a path from the card's
// root, or NULL or empty for none, checked against drive_types. card_status is
// kDiskImageOpen when the volume is mounted, or why it is not. A drive whose
// image does not open or does not fit its drive type is left empty. If
// is_built_in, drive A's path is to be empty, and it holds built_in instead,
// its image's status saying why there is none on the card: card_status if not
// mounted, or kDiskImageNotFound. Fills opened (if non-NULL) with how each
// drive's open went. Call before FloppyDrivesAttachDisks().
void FloppyDrivesOpen(
    FloppyDrives* drives, const char* const paths[kNumFloppyDrives],
    const YFDCDriveType drive_types[kNumFloppyDrives], FloppyBuiltIn built_in,
    bool is_built_in, DiskImageStatus card_status, DiskImageClockFn now_us,
    DiskImageStatus opened[kNumFloppyDrives]);

// Close all open floppy images, flushing any pending sector writes.
void FloppyDrivesClose(FloppyDrives* drives);

// Insert each open floppy disk (and the built-in floppy, if active) into fdc.
// The caller wires fdc->config.read_image_byte / write_image_byte to
// FloppyDrivesReadByte() / FloppyDrivesWriteByte() without overwriting
// fdc->config.context.
void FloppyDrivesAttachDisks(const FloppyDrives* drives, YFDCState* fdc);

// Read or write a byte from a floppy drive's open image (or built-in floppy).
uint8_t FloppyDrivesReadByte(
    FloppyDrives* drives, uint8_t drive, uint32_t offset);
void FloppyDrivesWriteByte(
    FloppyDrives* drives, uint8_t drive, uint32_t offset, uint8_t value);

// A drive's image on the card: whether it is open, and what it has cost.
const DiskImage* FloppyDrivesGetImage(
    const FloppyDrives* drives, FloppyDrive drive);

// The drive's mechanism type (360KB, 720KB, 1.2MB or 1.44MB).
YFDCDriveType FloppyDrivesGetDriveType(
    const FloppyDrives* drives, FloppyDrive drive);

// The drive whose image is the one at path, or kNumFloppyDrives if none is.
FloppyDrive FloppyDrivesDriveHolding(
    const FloppyDrives* drives, const char* path);

// Take the disk out of a drive, writing back what the guest was part way
// through writing.
void FloppyDrivesEject(FloppyDrives* drives, YFDCState* fdc, FloppyDrive drive);

// Put the image at path on the mounted volume in a drive, in place of what was
// there. card_status is kDiskImageOpen when mounted, or why it is not. Returns
// kDiskImageOpen if it went in, or why not, in which case the drive is left
// empty. Only formats accepted by the drive's type fit.
DiskImageStatus FloppyDrivesInsertImage(
    FloppyDrives* drives, YFDCState* fdc, FloppyDrive drive, const char* path,
    DiskImageStatus card_status);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_DISK_FLOPPY_FATFS_H
