// PicoCalc wrapper over shared/disk/harddisk.h, holding the board's two
// hard disks and binding the card mount and Pico clock.
#ifndef YAX86_PICOCALC_HARDDISK_H
#define YAX86_PICOCALC_HARDDISK_H

#include "disk_image.h"
#include "shared/disk/harddisk.h"

// Open each drive's image on the SD card: a path from the card's root, or
// NULL or empty for none, which leaves the drive kDiskImageEjected. Call
// once, before HardDiskAttach(). The paths are copied.
void HardDiskOpen(const char* const paths[kNumHardDisks]);

// Attach the drives whose images opened to the hard disk controller.
void HardDiskAttach(YHDCState* hdc);

// A drive's image on the card: whether it opened, and what it has cost.
const DiskImage* HardDiskGetImage(HardDiskDrive drive);

// The geometry chosen for a drive's open image (zeroed when not open).
const YHDCDriveGeometry* HardDiskGetGeometry(HardDiskDrive drive);

#endif  // YAX86_PICOCALC_HARDDISK_H
