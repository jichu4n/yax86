// PicoCalc wrapper over shared/disk/floppy_fatfs.h, holding the board's two
// floppy drives and binding the built-in 360KB boot image, card mount and
// Pico clock.
#ifndef YAX86_PICOCALC_FLOPPY_H
#define YAX86_PICOCALC_FLOPPY_H

#include "disk_image.h"
#include "shared/disk/floppy_fatfs.h"

// Open each drive's image on the SD card, or the built-in floppy in drive A if
// is_built_in. Call once, before FloppyAttach().
void FloppyOpen(
    const char* const paths[kNumFloppyDrives],
    const YFDCDriveType drive_types[kNumFloppyDrives], bool is_built_in,
    DiskImageStatus opened[kNumFloppyDrives]);

// Hand the drives to the floppy controller, with their disks in.
void FloppyAttach(YFDCState* fdc);

// A drive's image on the card: whether it is open, and what it has cost.
const DiskImage* FloppyGetImage(FloppyDrive drive);

// The drive's mechanism type (360KB, 720KB, 1.2MB or 1.44MB).
YFDCDriveType FloppyGetDriveType(FloppyDrive drive);

// The drive whose image is the one at path, or kNumFloppyDrives if none is.
FloppyDrive FloppyDriveHolding(const char* path);

// Take the disk out of a drive, writing back what the guest was part way
// through writing.
void FloppyEject(YFDCState* fdc, FloppyDrive drive);

// Put the image at path on the card in a drive, in place of what was there.
DiskImageStatus FloppyInsertImage(
    YFDCState* fdc, FloppyDrive drive, const char* path);

#endif  // YAX86_PICOCALC_FLOPPY_H
