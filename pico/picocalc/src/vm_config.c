#include "vm_config.h"

#include <stdio.h>

#include "config_file.h"
#include "disk_image.h"
#include "pico/platform.h"
#include "runtime_log.h"
#include "shared/vm/vm_config_fatfs.h"

const char* const kVMDriveNames[kNumVMDrives] = {
    [kVMDriveFD1] = "Floppy disk 1",
    [kVMDriveFD2] = "Floppy disk 2",
    [kVMDriveHD1] = "Hard disk 1",
    [kVMDriveHD2] = "Hard disk 2",
};

static const char* const kFloppyDriveTypeLabels[Y_FDC_NUM_DRIVE_TYPES] = {
    [Y_FDC_DRIVE_TYPE_NONE] = "360KB",    [Y_FDC_DRIVE_TYPE_360KB] = "360KB",
    [Y_FDC_DRIVE_TYPE_720KB] = "720KB",   [Y_FDC_DRIVE_TYPE_1200KB] = "1.2MB",
    [Y_FDC_DRIVE_TYPE_1440KB] = "1.44MB",
};

static const char* const kSpeedLabels[kNumVMSpeeds] = {
    [kVMSpeed1x] = "4.77MHz",
    [kVMSpeedMax] = "Max",
};

const char* VMConfigFloppyDriveTypeLabel(YFDCDriveType type) {
  return kFloppyDriveTypeLabels
      [type < Y_FDC_NUM_DRIVE_TYPES ? type : Y_FDC_DRIVE_TYPE_360KB];
}

const char* VMConfigSpeedLabel(VMSpeed speed) {
  return kSpeedLabels[speed < kNumVMSpeeds ? speed : kVMSpeed1x];
}

static __noinline void LogIgnoredKey(
    const char* path, const char* key, void* context) {
  (void)context;
  SYSTEM_WARN(
      "vm_config_key_ignored", Y_LOG_STRING("path", path),
      Y_LOG_STRING("key", key));
}

bool VMConfigRead(
    const VMEntry* vm, VMConfig* config, char problem[kVMProblemLength + 1]) {
  if (DiskImageMountCard() != kDiskImageOpen) {
    VMConfigInit(vm, config);
    snprintf(problem, kVMProblemLength + 1, "no SD card to read");
    return false;
  }
  return VMConfigFatFsRead(vm, config, LogIgnoredKey, NULL, problem);
}

bool VMConfigSaveDrive(
    const VMConfig* config, uint8_t drive, const char* path,
    char problem[kVMProblemLength + 1]) {
  char value[kFSMaxPath + 2];
  ConfigFileSetting setting;
  if (!VMConfigFormatDriveSetting(
          config, drive, path, value, &setting, problem)) {
    return false;
  }
  return ConfigFileUpdate(config->entry.path, &setting, 1, problem);
}

bool VMConfigSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, char problem[kVMProblemLength + 1]) {
  // Kept off the stack, with ConfigFileUpdate() under it.
  static VMConfigSaveData save_data;
  if (!VMConfigFormatSave(
          vm, drives, floppy_types, machine, &save_data, problem)) {
    return false;
  }
  return ConfigFileUpdate(
      vm->path, save_data.settings, kVMConfigNumSaveSettings, problem);
}
