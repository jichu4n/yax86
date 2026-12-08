#include "shared/vm/vm_config_fatfs.h"

#include "shared/config/config_file_fatfs.h"

bool VMConfigFatFsRead(
    const VMEntry* vm, VMConfig* config, VMConfigOnIgnored on_ignored,
    void* ignored_context, char problem[kVMProblemLength + 1]) {
  VMConfigParser parser;
  VMConfigParserInit(&parser, vm, config, on_ignored, ignored_context);
  return ConfigFileFatFsRead(vm->path, VMConfigTakePair, &parser, problem) ==
         kConfigFileOk;
}

bool VMConfigFatFsSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, char problem[kVMProblemLength + 1]) {
  // Kept off the stack, with ConfigFileFatFsUpdate() under it.
  static VMConfigSaveData save_data;
  if (!VMConfigFormatSave(
          vm, drives, floppy_types, machine, &save_data, problem)) {
    return false;
  }
  return ConfigFileFatFsUpdate(
      vm->path, save_data.settings, kVMConfigNumSaveSettings, problem);
}

bool VMConfigFatFsSaveDrive(
    const VMConfig* config, uint8_t drive, const char* path,
    char problem[kVMProblemLength + 1]) {
  char value[kFSMaxPath + 2];
  ConfigFileSetting setting;
  if (!VMConfigFormatDriveSetting(
          config, drive, path, value, &setting, problem)) {
    return false;
  }
  return ConfigFileFatFsUpdate(config->entry.path, &setting, 1, problem);
}
