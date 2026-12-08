// A VM's configuration (`yax86/vm/NAME/vm.cfg`): drives, floppy drive types,
// video adapter, conventional memory size, and speed mode.
//
//   fd1=../../images/msdos330/disk01.img
//   fd1_type=360k
//   hd1=hd1.img
//   hd2=/shared/tools.img
//   video_adapter=mda
//   memory_kb=640
//   speed=1x
//
// Each line is logfmt - any number of key=value pairs - and a line starting
// with # is a comment. A path is relative to the folder the file is in, or to
// the card's root with a leading /. Keys this firmware does not know are
// skipped and reported to an optional callback.
#ifndef YAX86_SHARED_VM_VM_CONFIG_H
#define YAX86_SHARED_VM_VM_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdc.h"
#include "core/platform.h"
#include "core/video.h"
#include "shared/config/config_file.h"
#include "shared/fs/fs_path.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // Floppy disks 1 and 2, the floppy controller's drives 0 and 1, which DOS
  // calls A: and B:; and hard disks 1 and 2, the hard disk controller's
  // master and slave.
  kVMDriveFD1 = 0,
  kVMDriveFD2,
  kVMDriveHD1,
  kVMDriveHD2,
  kNumVMDrives,
  kNumVMFloppyDrives = 2,

  // Conventional memory in KB: 64 to 640 in 16KB steps, the granularity
  // GLaBIOS probes at, and 640 when not named.
  kVMMinMemoryKB = Y_PLATFORM_MIN_CONVENTIONAL_MEMORY_SIZE / 1024,
  kVMMaxMemoryKB = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE / 1024,
  kVMMemoryStepKB = 16,
  kVMDefaultMemoryKB = kVMMaxMemoryKB,

  // A VM's name: its folder's, an 8.3 name.
  kVMNameLength = 12,
  // The longest problem described.
  kVMProblemLength = kConfigFileProblemLength,
  // Maximum number of ConfigFileSetting entries produced by
  // VMConfigFormatSave().
  kVMConfigMaxSaveSettings = kNumVMDrives + kNumVMFloppyDrives + 3,
};

// The folder the VMs are in, from the card's root.
extern const char kVMsFolder[];

// Each drive's label - FD1, FD2, HD1, HD2 - as menus and status rows show them.
extern const char* const kVMDriveLabels[kNumVMDrives];

// Each drive's full name - Floppy disk 1 ... Hard disk 2 - for the menus.
extern const char* const kVMDriveNames[kNumVMDrives];

// A VM: its name, in capitals, and its file's path from the card's root,
// `yax86/vm/NAME/vm.cfg`.
typedef struct VMEntry {
  char name[kVMNameLength + 1];
  char path[kFSMaxPath + 1];
} VMEntry;

// Speed mode for a VM: 4.77MHz (a real PC/XT, the default) or Max (runs the
// CPU as fast as the host allows while keeping guest time locked to real time).
typedef enum VMSpeed {
  kVMSpeed1x = 0,
  kVMSpeedMax,
  kNumVMSpeeds,
} VMSpeed;

// A VM's machine settings, outside its drives: video adapter, conventional
// memory in KB, and speed mode. The has_unknown_* flags mark named values read
// from vm.cfg that this firmware does not recognize, so VMConfigFormatSave()
// omits those keys and leaves the original lines untouched until changed.
typedef struct VMMachine {
  YVideoAdapter video_adapter;
  uint16_t memory_kb;
  VMSpeed speed;
  bool has_unknown_video_adapter;
  bool has_unknown_speed;
} VMMachine;

// Scratch storage for the ConfigFileSetting values built by
// VMConfigFormatSave(), kept in a caller-owned struct so stack-constrained
// boards can place it in static storage.
typedef struct VMConfigSaveData {
  char drive_values[kNumVMDrives][kFSMaxPath + 2];
  char memory_kb[8];
  ConfigFileSetting settings[kVMConfigMaxSaveSettings];
  uint8_t num_settings;
} VMConfigSaveData;

typedef struct VMConfig {
  VMEntry entry;
  // Each drive's image, as a path from the card's root, or empty.
  char drives[kNumVMDrives][kFSMaxPath + 1];
  // Whether the file names each drive, even as empty. Floppy disk 2 is there
  // only if it does; a hard disk not named is empty either way.
  bool is_present[kNumVMDrives];
  // Each floppy drive's mechanism type: Y_FDC_DRIVE_TYPE_360KB when not named
  // in the file.
  YFDCDriveType floppy_types[kNumVMFloppyDrives];
  // The VM's video adapter: Y_VIDEO_ADAPTER_CGA when not named or unknown.
  YVideoAdapter video_adapter;
  // The VM's conventional memory in KB: kVMDefaultMemoryKB when not named.
  uint16_t memory_kb;
  // The VM's speed mode: kVMSpeed1x when not named or unknown.
  VMSpeed speed;
  // Whether video_adapter or speed in vm.cfg held an unrecognized value (and
  // was not overridden by a later valid line for the same key).
  bool has_unknown_video_adapter;
  bool has_unknown_speed;
} VMConfig;

// Optional callback notified when a vm.cfg contains an unrecognized key
// (value == NULL) or an unrecognized named value for a known key
// (value != NULL).
typedef void (*VMConfigOnIgnored)(
    const char* path, const char* key, const char* value, void* context);

// Parser state passed as context to VMConfigTakePair().
typedef struct VMConfigParser {
  VMConfig* config;
  char folder[kFSMaxPath + 1];
  VMConfigOnIgnored on_ignored;
  void* ignored_context;
} VMConfigParser;

// A floppy drive type's name in vm.cfg and the report (360k, 720k, 1.2m,
// 1.44m), and its label in menus and on status pages (360KB, 720KB, 1.2MB,
// 1.44MB).
const char* VMConfigFloppyDriveTypeName(YFDCDriveType type);
const char* VMConfigFloppyDriveTypeLabel(YFDCDriveType type);

// The video adapter's name in vm.cfg and the report (cga, mda), and its label
// on the status row and menus (CGA, MDA).
const char* VMConfigVideoAdapterName(YVideoAdapter adapter);
const char* VMConfigVideoAdapterLabel(YVideoAdapter adapter);

// The speed mode's name in vm.cfg and the report (1x, max), and its label in
// menus and status pages (4.77MHz, Max).
const char* VMConfigSpeedName(VMSpeed speed);
const char* VMConfigSpeedLabel(VMSpeed speed);

// The entry of the VM named name, whether or not it is on the card. Returns
// false if the name is too long for one.
bool VMEntryMake(const char* name, VMEntry* entry);

// Reset config to defaults for vm (empty drives, 360KB floppy drives, CGA,
// 640KB, 1x speed).
void VMConfigInit(const VMEntry* vm, VMConfig* config);

// Prepare parser for reading vm's configuration into config (calling
// VMConfigInit() first).
void VMConfigParserInit(
    VMConfigParser* parser, const VMEntry* vm, VMConfig* config,
    VMConfigOnIgnored on_ignored, void* ignored_context);

// ConfigFileTakePair callback taking a VMConfigParser* as context.
bool VMConfigTakePair(
    const char* key, const char* value, void* context,
    char problem[kVMProblemLength + 1]);

// Parse NUL-terminated vm.cfg text in place into config. Unknown keys and
// unknown named values for video_adapter or speed are reported to on_ignored
// (if non-NULL) and leave their defaults in place. Returns false, with the
// first problem described, if a line is malformed or a strict setting (drive
// path, floppy type, memory_kb) is invalid; later valid lines are still read
// into config.
bool VMConfigParse(
    const VMEntry* vm, char* text, VMConfig* config,
    VMConfigOnIgnored on_ignored, void* ignored_context,
    char problem[kVMProblemLength + 1]);

// Format a VM's drives, floppy types, and machine settings into
// out->settings[0..out->num_settings) for ConfigFileFormatUpdate() /
// ConfigFileFatFsUpdate(). Drive paths are converted relative to vm's folder;
// NULL removes the drive's line (and its floppy type for floppy drives).
// video_adapter and speed are omitted when machine->has_unknown_* is set so
// unrecognized lines in vm.cfg stay untouched. Returns false, with problem
// described, if a path would be too long.
bool VMConfigFormatSave(
    const VMEntry* vm, const char* const drives[kNumVMDrives],
    const YFDCDriveType floppy_types[kNumVMFloppyDrives],
    const VMMachine* machine, VMConfigSaveData* out,
    char problem[kVMProblemLength + 1]);

// Format a single drive's setting (path from card root, or NULL/empty for
// none) into value and setting, relative to config->entry's folder. Returns
// false, with problem described, if the relative path would be too long.
bool VMConfigFormatDriveSetting(
    const VMConfig* config, uint8_t drive, const char* path,
    char value[kFSMaxPath + 2], ConfigFileSetting* setting,
    char problem[kVMProblemLength + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_VM_VM_CONFIG_H
