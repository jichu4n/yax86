// PicoCalc SD card volume mount/unmount over shared/disk/disk_image.h: mounts
// the card lazily on first access and unmounts it for USB mass storage.
#ifndef YAX86_PICOCALC_DISK_IMAGE_H
#define YAX86_PICOCALC_DISK_IMAGE_H

#include "shared/disk/disk_image.h"

// Mount the card's volume, the first time an image or this asks, and return
// whether it is mounted: kDiskImageOpen if it is, and why not if it is not.
DiskImageStatus DiskImageMountCard(void);

// Mount the card's volume if needed and return whether it is ready to read.
bool DiskImageEnsureCardMounted(void);

// Unmount the card's volume, so that something else can have the card - a
// computer over USB - and the next DiskImageMountCard() mounts it afresh,
// reading what that something changed. No file may be open.
void DiskImageUnmountCard(void);

#endif  // YAX86_PICOCALC_DISK_IMAGE_H
