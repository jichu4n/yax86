#include "shared/vm/vm_config.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "core/util.h"

enum {
  // Maximum number of ConfigFileSetting entries produced by FormatSave().
  kMaxSaveSettings = kNumVMDrives + kNumVMFloppyDrives + 3,
};

// Scratch storage for the ConfigFileSetting values built by FormatSave().
// VMConfigSave() keeps one in static storage, off the stack, since
// ConfigFileUpdate() runs under it.
typedef struct SaveData {
  char drive_values[kNumVMDrives][kFSMaxPath + 2];
  char memory_kb[8];
  ConfigFileSetting settings[kMaxSaveSettings];
  uint8_t num_settings;
} SaveData;

// Parser state passed as context to TakePair().
typedef struct Parser {
  VMConfig* config;
  char folder[kVMConfigPathLength + 1];
  VMConfigOnIgnored on_ignored;
  void* ignored_context;
} Parser;

static void VMFolderOf(
    const char* vm_path, char folder[kVMConfigPathLength + 1]) {
  snprintf(folder, kVMConfigPathLength + 1, "%s", vm_path);
  char* slash = strrchr(folder, '/');
  *(slash != NULL ? slash : folder) = '\0';
}

const char kVMsFolder[] = "yax86/vm";
static const char kConfigFile[] = "vm.cfg";
static const char kVideoAdapterKey[] = "video_adapter";
static const char kMemoryKBKey[] = "memory_kb";
static const char kSpeedKey[] = "speed";

const char* const kVMDriveLabels[kNumVMDrives] = {
    [kVMDriveFD1] = "FD1",
    [kVMDriveFD2] = "FD2",
    [kVMDriveHD1] = "HD1",
    [kVMDriveHD2] = "HD2",
};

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

static const char* const kFloppyDriveTypeNames[Y_FDC_NUM_DRIVE_TYPES] = {
    [Y_FDC_DRIVE_TYPE_NONE] = "360k",    [Y_FDC_DRIVE_TYPE_360KB] = "360k",
    [Y_FDC_DRIVE_TYPE_720KB] = "720k",   [Y_FDC_DRIVE_TYPE_1200KB] = "1.2m",
    [Y_FDC_DRIVE_TYPE_1440KB] = "1.44m",
};

static const char* const kFloppyDriveTypeLabels[Y_FDC_NUM_DRIVE_TYPES] = {
    [Y_FDC_DRIVE_TYPE_NONE] = "360KB",    [Y_FDC_DRIVE_TYPE_360KB] = "360KB",
    [Y_FDC_DRIVE_TYPE_720KB] = "720KB",   [Y_FDC_DRIVE_TYPE_1200KB] = "1.2MB",
    [Y_FDC_DRIVE_TYPE_1440KB] = "1.44MB",
};

static const char* const kVideoAdapterNames[Y_VIDEO_NUM_ADAPTERS] = {
    [Y_VIDEO_ADAPTER_MDA] = "mda",
    [Y_VIDEO_ADAPTER_CGA] = "cga",
};

static const char* const kVideoAdapterLabels[Y_VIDEO_NUM_ADAPTERS] = {
    [Y_VIDEO_ADAPTER_MDA] = "MDA",
    [Y_VIDEO_ADAPTER_CGA] = "CGA",
};

static const char* const kSpeedNames[kNumVMSpeeds] = {
    [kVMSpeed1x] = "1x",
    [kVMSpeedMax] = "max",
};

static const char* const kSpeedLabels[kNumVMSpeeds] = {
    [kVMSpeed1x] = "4.77MHz",
    [kVMSpeedMax] = "Max",
};

const char* VMConfigFloppyDriveTypeName(YFDCDriveType type) {
  return kFloppyDriveTypeNames
      [type < Y_FDC_NUM_DRIVE_TYPES ? type : Y_FDC_DRIVE_TYPE_360KB];
}

const char* VMConfigFloppyDriveTypeLabel(YFDCDriveType type) {
  return kFloppyDriveTypeLabels
      [type < Y_FDC_NUM_DRIVE_TYPES ? type : Y_FDC_DRIVE_TYPE_360KB];
}

static bool FloppyDriveTypeFromName(const char* name, YFDCDriveType* type) {
  for (uint8_t i = Y_FDC_DRIVE_TYPE_360KB; i < Y_FDC_NUM_DRIVE_TYPES; ++i) {
    if (strcasecmp(name, kFloppyDriveTypeNames[i]) == 0) {
      *type = (YFDCDriveType)i;
      return true;
    }
  }
  return false;
}

const char* VMConfigVideoAdapterName(YVideoAdapter adapter) {
  return kVideoAdapterNames
      [adapter < Y_VIDEO_NUM_ADAPTERS ? adapter : Y_VIDEO_ADAPTER_CGA];
}

const char* VMConfigVideoAdapterLabel(YVideoAdapter adapter) {
  return kVideoAdapterLabels
      [adapter < Y_VIDEO_NUM_ADAPTERS ? adapter : Y_VIDEO_ADAPTER_CGA];
}

static bool VideoAdapterFromName(const char* name, YVideoAdapter* adapter) {
  for (uint8_t i = 0; i < Y_VIDEO_NUM_ADAPTERS; ++i) {
    if (strcasecmp(name, kVideoAdapterNames[i]) == 0) {
      *adapter = (YVideoAdapter)i;
      return true;
    }
  }
  return false;
}

const char* VMConfigSpeedName(VMSpeed speed) {
  return kSpeedNames[speed < kNumVMSpeeds ? speed : kVMSpeed1x];
}

const char* VMConfigSpeedLabel(VMSpeed speed) {
  return kSpeedLabels[speed < kNumVMSpeeds ? speed : kVMSpeed1x];
}

static bool SpeedFromName(const char* name, VMSpeed* speed) {
  for (uint8_t i = 0; i < kNumVMSpeeds; ++i) {
    if (strcasecmp(name, kSpeedNames[i]) == 0) {
      *speed = (VMSpeed)i;
      return true;
    }
  }
  return false;
}

bool VMEntryMake(const char* name, VMEntry* entry) {
  if (strlen(name) > kVMNameLength) {
    return false;
  }
  for (size_t i = 0;; ++i) {
    entry->name[i] = (char)toupper((unsigned char)name[i]);
    if (name[i] == '\0') {
      break;
    }
  }
  const int length = snprintf(
      entry->path, sizeof(entry->path), "%s/%s/%s", kVMsFolder, entry->name,
      kConfigFile);
  return length >= 0 && (size_t)length < sizeof(entry->path);
}

void VMConfigInit(const VMEntry* vm, VMConfig* config) {
  config->entry = *vm;
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    config->drives[drive][0] = '\0';
    config->is_present[drive] = false;
  }
  for (uint8_t floppy = 0; floppy < kNumVMFloppyDrives; ++floppy) {
    config->floppy_types[floppy] = Y_FDC_DRIVE_TYPE_360KB;
  }
  config->video_adapter = Y_VIDEO_ADAPTER_CGA;
  config->memory_kb = kVMDefaultMemoryKB;
  config->speed = kVMSpeed1x;
  config->has_unknown_video_adapter = false;
  config->has_unknown_speed = false;
}

static void ParserInit(
    Parser* parser, const VMEntry* vm, VMConfig* config,
    VMConfigOnIgnored on_ignored, void* ignored_context) {
  VMConfigInit(vm, config);
  parser->config = config;
  VMFolderOf(vm->path, parser->folder);
  parser->on_ignored = on_ignored;
  parser->ignored_context = ignored_context;
}

static bool TakePair(
    const char* key, const char* value, void* context,
    char problem[kVMProblemLength + 1]) {
  Parser* parser = context;
  VMConfig* config = parser->config;
  if (strcmp(key, kVideoAdapterKey) == 0) {
    if (VideoAdapterFromName(value, &config->video_adapter)) {
      config->has_unknown_video_adapter = false;
    } else {
      config->video_adapter = Y_VIDEO_ADAPTER_CGA;
      config->has_unknown_video_adapter = true;
      if (parser->on_ignored != NULL) {
        parser->on_ignored(
            config->entry.path, kVideoAdapterKey, value,
            parser->ignored_context);
      }
    }
    return true;
  }
  for (uint8_t floppy = 0; floppy < kNumVMFloppyDrives; ++floppy) {
    if (strcmp(key, kFloppyDriveTypeKeys[floppy]) == 0) {
      if (!FloppyDriveTypeFromName(value, &config->floppy_types[floppy])) {
        snprintf(
            problem, kVMProblemLength + 1,
            "%s is not 360k, 720k, 1.2m or 1.44m",
            kFloppyDriveTypeKeys[floppy]);
        return false;
      }
      config->is_present[floppy] = true;
      return true;
    }
  }
  if (strcmp(key, kMemoryKBKey) == 0) {
    uint64_t memory_kb = 0;
    if (!YLogfmtParseUInt(value, &memory_kb) || memory_kb < kVMMinMemoryKB ||
        memory_kb > kVMMaxMemoryKB || memory_kb % kVMMemoryStepKB != 0) {
      snprintf(
          problem, kVMProblemLength + 1,
          "memory_kb is not %u to %u in steps of %u", (unsigned)kVMMinMemoryKB,
          (unsigned)kVMMaxMemoryKB, (unsigned)kVMMemoryStepKB);
      return false;
    }
    config->memory_kb = (uint16_t)memory_kb;
    return true;
  }
  if (strcmp(key, kSpeedKey) == 0) {
    if (SpeedFromName(value, &config->speed)) {
      config->has_unknown_speed = false;
    } else {
      config->speed = kVMSpeed1x;
      config->has_unknown_speed = true;
      if (parser->on_ignored != NULL) {
        parser->on_ignored(
            config->entry.path, kSpeedKey, value, parser->ignored_context);
      }
    }
    return true;
  }
  uint8_t drive = 0;
  while (drive < kNumVMDrives && strcmp(key, kDriveKeys[drive]) != 0) {
    ++drive;
  }
  if (drive == kNumVMDrives) {
    // A key this firmware does not know, perhaps one a later firmware wrote,
    // is left for whatever reads it, rather than stopping the reading.
    if (parser->on_ignored != NULL) {
      parser->on_ignored(
          config->entry.path, key, NULL, parser->ignored_context);
    }
    return true;
  }
  config->is_present[drive] = true;
  if (value[0] == '\0') {
    config->drives[drive][0] = '\0';
  } else if (!FSResolvePath(parser->folder, value, config->drives[drive])) {
    snprintf(
        problem, kVMProblemLength + 1, "%s is not a path here",
        kDriveKeys[drive]);
    config->drives[drive][0] = '\0';
    return false;
  }
  return true;
}

static bool FormatDriveSetting(
    const VMConfig* config, uint8_t drive, const char* path,
    char value[kFSMaxPath + 2], ConfigFileSetting* setting,
    char problem[kVMProblemLength + 1]) {
  value[0] = '\0';
  if (path != NULL && path[0] != '\0') {
    char folder[kVMConfigPathLength + 1];
    VMFolderOf(config->entry.path, folder);
    if (!FSRelativePath(folder, path, value)) {
      snprintf(problem, kVMProblemLength + 1, "path too long");
      return false;
    }
  }
  setting->key = kDriveKeys[drive];
  setting->value = value;
  return true;
}

static bool FormatSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, SaveData* out,
    char problem[kVMProblemLength + 1]) {
  char folder[kVMConfigPathLength + 1];
  VMFolderOf(vm->path, folder);
  snprintf(
      out->memory_kb, sizeof(out->memory_kb), "%u",
      (unsigned)machine->memory_kb);
  uint8_t num_settings = 0;
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    out->drive_values[drive][0] = '\0';
    if (drives[drive] != NULL && drives[drive][0] != '\0' &&
        !FSRelativePath(folder, drives[drive], out->drive_values[drive])) {
      snprintf(
          problem, kVMProblemLength + 1, "A disk's path would be too long");
      return false;
    }
    out->settings[num_settings++] = (ConfigFileSetting){
        .key = kDriveKeys[drive],
        .value = drives[drive] != NULL ? out->drive_values[drive] : NULL,
    };
  }
  for (uint8_t floppy = 0; floppy < kNumVMFloppyDrives; ++floppy) {
    out->settings[num_settings++] = (ConfigFileSetting){
        .key = kFloppyDriveTypeKeys[floppy],
        .value = drives[floppy] != NULL
                     ? VMConfigFloppyDriveTypeName(floppy_types[floppy])
                     : NULL,
    };
  }
  if (!machine->has_unknown_video_adapter) {
    out->settings[num_settings++] = (ConfigFileSetting){
        .key = kVideoAdapterKey,
        .value = VMConfigVideoAdapterName(machine->video_adapter),
    };
  }
  out->settings[num_settings++] = (ConfigFileSetting){
      .key = kMemoryKBKey,
      .value = out->memory_kb,
  };
  if (!machine->has_unknown_speed) {
    out->settings[num_settings++] = (ConfigFileSetting){
        .key = kSpeedKey,
        .value = VMConfigSpeedName(machine->speed),
    };
  }
  out->num_settings = num_settings;
  return true;
}

bool VMConfigRead(
    const VMEntry* vm, VMConfig* config, VMConfigOnIgnored on_ignored,
    void* ignored_context, char problem[kVMProblemLength + 1]) {
  Parser parser;
  ParserInit(&parser, vm, config, on_ignored, ignored_context);
  return ConfigFileRead(vm->path, TakePair, &parser, problem) == kConfigFileOk;
}

// Shared staging buffer for VMConfigSave() and VMConfigSaveDrive(), kept off
// the stack since neither is reentrant and both call ConfigFileUpdate().
static SaveData g_save_data;

bool VMConfigSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, char problem[kVMProblemLength + 1]) {
  if (!FormatSave(vm, drives, floppy_types, machine, &g_save_data, problem)) {
    return false;
  }
  return ConfigFileUpdate(
      vm->path, g_save_data.settings, g_save_data.num_settings, problem);
}

bool VMConfigSaveDrive(
    const VMConfig* config, uint8_t drive, const char* path,
    char problem[kVMProblemLength + 1]) {
  ConfigFileSetting setting;
  if (!FormatDriveSetting(
          config, drive, path, g_save_data.drive_values[0], &setting,
          problem)) {
    return false;
  }
  return ConfigFileUpdate(config->entry.path, &setting, 1, problem);
}
