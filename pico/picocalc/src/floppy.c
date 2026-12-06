#include "floppy.h"

#include "pico/time.h"
// Generated into the build directory - see the floppy image section of
// CMakeLists.txt.
#include "generated/dos_floppy_data.h"

static FloppyDrives g_floppies;

void FloppyOpen(
    const char* const paths[kNumFloppyDrives],
    const YFDCDriveType drive_types[kNumFloppyDrives], bool is_built_in,
    DiskImageStatus opened[kNumFloppyDrives]) {
  const FloppyBuiltIn built_in = {
      .data = kDOSFloppyData,
      .size = kDOSFloppyDataSize,
  };
  FloppyDrivesOpen(
      &g_floppies, paths, drive_types, built_in, is_built_in,
      DiskImageMountCard(), time_us_64, opened);
}

const DiskImage* FloppyGetImage(FloppyDrive drive) {
  return FloppyDrivesGetImage(&g_floppies, drive);
}

YFDCDriveType FloppyGetDriveType(FloppyDrive drive) {
  return FloppyDrivesGetDriveType(&g_floppies, drive);
}

FloppyDrive FloppyDriveHolding(const char* path) {
  return FloppyDrivesDriveHolding(&g_floppies, path);
}

static uint8_t ReadByte(
    Y_UNUSED void* context, uint8_t drive, uint32_t offset) {
  return FloppyDrivesReadByte(&g_floppies, drive, offset);
}

static void WriteByte(
    Y_UNUSED void* context, uint8_t drive, uint32_t offset, uint8_t value) {
  FloppyDrivesWriteByte(&g_floppies, drive, offset, value);
}

void FloppyAttach(YFDCState* fdc) {
  fdc->config.read_image_byte = ReadByte;
  fdc->config.write_image_byte = WriteByte;
  FloppyDrivesAttachDisks(&g_floppies, fdc);
}

void FloppyEject(YFDCState* fdc, FloppyDrive drive) {
  FloppyDrivesEject(&g_floppies, fdc, drive);
}

DiskImageStatus FloppyInsertImage(
    YFDCState* fdc, FloppyDrive drive, const char* path) {
  return FloppyDrivesInsertImage(
      &g_floppies, fdc, drive, path, DiskImageMountCard());
}
