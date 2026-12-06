#include "shared/vm/vm_config_fatfs.h"

#include "shared/config/config_file_fatfs.h"

bool VMConfigFatFsRead(
    const VMEntry* vm, VMConfig* config, VMConfigOnIgnoredKey on_ignored_key,
    void* ignored_context, char problem[kVMProblemLength + 1]) {
  VMConfigParser parser;
  VMConfigParserInit(&parser, vm, config, on_ignored_key, ignored_context);
  return ConfigFileFatFsRead(vm->path, VMConfigTakePair, &parser, problem) ==
         kConfigFileOk;
}
