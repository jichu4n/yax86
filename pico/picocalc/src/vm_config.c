#include "vm_config.h"

#include <stdio.h>

#include "config_file.h"
#include "disk_image.h"
#include "pico/platform.h"
#include "runtime_log.h"
#include "shared/vm/vm_config_fatfs.h"

static const char kVideoAdapterKey[] = "video_adapter";
static const char kMemoryKBKey[] = "memory_kb";
static const char kSpeedKey[] = "speed";

const char* const kVMDriveNames[kNumVMDrives] = {
    [kVMDriveFD1] = "Floppy disk 1",
    [kVMDriveFD2] = "Floppy disk 2",
    [kVMDriveHD1] = "Hard disk 1",
    [kVMDriveHD2] = "Hard disk 2",
};

static const char* const kDriveKeys[kNumVMDrives] = {
    [kVMDriveFD1] = "fd1",
    [kVMDriveFD2] = "fd2",
    [kVMDriveHD1] = "hd1",
    [kVMDriveHD2] = "hd2",
};

static const char* const kFloppyDriveTypeKeys[kNumVMFloppyDrives] = {
    [kVMDriveFD1] = "fd1_type",
    [kVMDriveFD2] = "fd2_type",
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
  char value[kFSMaxPath + 2] = "";
  if (path != NULL && path[0] != '\0') {
    char folder[kFSMaxPath + 1];
    FSFolderOf(config->entry.path, folder);
    if (!FSRelativePath(folder, path, value)) {
      snprintf(problem, kVMProblemLength + 1, "path too long");
      return false;
    }
  }
  const ConfigFileSetting setting = {.key = kDriveKeys[drive], .value = value};
  return ConfigFileUpdate(config->entry.path, &setting, 1, problem);
}

bool VMConfigSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, char problem[kVMProblemLength + 1]) {
  // Kept off the stack, with ConfigFileUpdate() under them.
  static char values[kNumVMDrives][kFSMaxPath + 2];
  char folder[kFSMaxPath + 1];
  FSFolderOf(vm->path, folder);
  char memory_kb[8];
  snprintf(memory_kb, sizeof(memory_kb), "%u", (unsigned)machine->memory_kb);
  ConfigFileSetting settings[kNumVMDrives + kNumVMFloppyDrives + 3];
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    values[drive][0] = '\0';
    if (drives[drive] != NULL && drives[drive][0] != '\0' &&
        !FSRelativePath(folder, drives[drive], values[drive])) {
      snprintf(
          problem, kVMProblemLength + 1, "A disk's path would be too long");
      return false;
    }
    settings[drive].key = kDriveKeys[drive];
    settings[drive].value = drives[drive] != NULL ? values[drive] : NULL;
  }
  for (uint8_t floppy = 0; floppy < kNumVMFloppyDrives; ++floppy) {
    settings[kNumVMDrives + floppy] = (ConfigFileSetting){
        .key = kFloppyDriveTypeKeys[floppy],
        .value = drives[floppy] != NULL
                     ? VMConfigFloppyDriveTypeName(floppy_types[floppy])
                     : NULL,
    };
  }
  settings[kNumVMDrives + kNumVMFloppyDrives] = (ConfigFileSetting){
      .key = kVideoAdapterKey,
      .value = VMConfigVideoAdapterName(machine->video_adapter),
  };
  settings[kNumVMDrives + kNumVMFloppyDrives + 1] = (ConfigFileSetting){
      .key = kMemoryKBKey,
      .value = memory_kb,
  };
  settings[kNumVMDrives + kNumVMFloppyDrives + 2] = (ConfigFileSetting){
      .key = kSpeedKey,
      .value = VMConfigSpeedName(machine->speed),
  };
  return ConfigFileUpdate(
      vm->path, settings, sizeof(settings) / sizeof(settings[0]), problem);
}
