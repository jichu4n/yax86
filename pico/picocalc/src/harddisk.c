#include "harddisk.h"

#include "pico/time.h"

static HardDiskDrives g_harddisks;

void HardDiskOpen(const char* const paths[kNumHardDisks]) {
  HardDiskDrivesOpen(&g_harddisks, paths, DiskImageMountCard(), time_us_64);
}

const DiskImage* HardDiskGetImage(HardDiskDrive drive) {
  return HardDiskDrivesGetImage(&g_harddisks, drive);
}

const YHDCDriveGeometry* HardDiskGetGeometry(HardDiskDrive drive) {
  return HardDiskDrivesGetGeometry(&g_harddisks, drive);
}

static uint8_t ReadByte(
    Y_UNUSED void* context, uint8_t drive, uint32_t offset) {
  return HardDiskDrivesReadByte(&g_harddisks, drive, offset);
}

static void WriteByte(
    Y_UNUSED void* context, uint8_t drive, uint32_t offset, uint8_t value) {
  HardDiskDrivesWriteByte(&g_harddisks, drive, offset, value);
}

void HardDiskAttach(YHDCState* hdc) {
  hdc->config.read_image_byte = ReadByte;
  hdc->config.write_image_byte = WriteByte;
  HardDiskDrivesAttachDrives(&g_harddisks, hdc);
}
