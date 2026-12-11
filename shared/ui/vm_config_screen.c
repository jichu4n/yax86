#include "shared/ui/vm_config_screen.h"

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "core/fdc.h"
#include "core/util.h"
#include "shared/disk/disk_image.h"
#include "shared/disk/harddisk.h"
#include "shared/ui/box.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"
#include "shared/ui/vm_drive_config_screen.h"
#include "shared/ui/vm_memory_screen.h"
#include "shared/ui/vm_speed_screen.h"
#include "shared/ui/vm_video_adapter_screen.h"

enum {
  kMicrosecondsPerMillisecond = 1000,
};

typedef enum FormItem {
  kFormName = 0,
  kFormMemory,
  kFormVideoAdapter,
  kFormSpeed,
  // The drives' items, in the order of the VM's drives.
  kFormDriveA,
  kFormDriveB,
  kFormDriveC,
  kFormDriveD,
  kFormCreate,
  kNumFormItems,
} FormItem;

extern const Screen kVMConfigScreen;

static VMManager* g_vm_manager;
// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;
// Whether the form configures the existing VM at g_vm, an index in the list,
// rather than making a new one; it then has no name, and saves rather than
// creates.
static bool g_is_existing;
static uint8_t g_vm;
// A new VM's name, what each drive is to hold, and its machine settings.
static char g_name[kFSMaxFolderName + 1];
static uint8_t g_name_length;
static VMDriveChoice g_drives[kNumVMDrives];
static VMMachine g_machine;
// Set by the video adapter / speed choosers when the user explicitly selects a
// value, clearing any has_unknown_* flag so the chosen value is saved.
static bool g_did_choose_video_adapter;
static bool g_did_choose_speed;

// The form's first item: its name for a new VM; for an existing one, at
// the memory size. g_list_box.selected counts from it.
static uint8_t FirstItem(void) {
  return g_is_existing ? kFormMemory : kFormName;
}

static uint8_t SelectedItem(void) {
  return (uint8_t)(g_list_box.selected + FirstItem());
}

static void SelectItem(uint8_t item) {
  g_list_box.selected = (uint8_t)(item - FirstItem());
  g_list_box.is_dirty = true;
}

ScreenResult VMConfigScreenOpenNew(VMManager* vm_manager) {
  g_vm_manager = vm_manager;
  g_is_existing = false;
  g_name[0] = '\0';
  g_name_length = 0;
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    g_drives[drive].path[0] = '\0';
    g_drives[drive].blank_size =
        drive == kVMDriveHD1 ? HardDiskBlankSizeForMB(kHardDiskDefaultBlankMB)
                             : 0;
    g_drives[drive].floppy_type = drive < kNumVMFloppyDrives
                                      ? Y_FDC_DRIVE_TYPE_360KB
                                      : Y_FDC_DRIVE_TYPE_NONE;
    g_drives[drive].is_present = drive == kVMDriveFD1 || drive == kVMDriveHD1;
  }
  g_machine = (VMMachine){
      .video_adapter = Y_VIDEO_ADAPTER_CGA,
      .memory_kb = kVMDefaultMemoryKB,
      .speed = kVMSpeed1x,
      .has_unknown_video_adapter = false,
      .has_unknown_speed = false,
  };
  g_did_choose_video_adapter = false;
  g_did_choose_speed = false;
  SelectItem(kFormName);
  return ScreenOpen(&kVMConfigScreen);
}

ScreenResult VMConfigScreenOpenExisting(VMManager* vm_manager, uint8_t index) {
  g_vm_manager = vm_manager;
  g_is_existing = true;
  g_vm = index;
  VMConfig config;
  char problem[kVMProblemLength + 1];
  VMManagerReadConfig(
      vm_manager, &vm_manager->config.vms->vms[index], &config, problem);
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    FSCopyPath(config.drives[drive], g_drives[drive].path);
    g_drives[drive].blank_size = 0;
    g_drives[drive].floppy_type = drive < kNumVMFloppyDrives
                                      ? config.floppy_types[drive]
                                      : Y_FDC_DRIVE_TYPE_NONE;
    g_drives[drive].is_present =
        drive == kVMDriveFD1 ||
        (drive == kVMDriveFD2 ? config.is_present[drive]
                              : config.drives[drive][0] != '\0');
  }
  g_machine = (VMMachine){
      .video_adapter = config.video_adapter,
      .memory_kb = config.memory_kb,
      .speed = config.speed,
      .has_unknown_video_adapter = config.has_unknown_video_adapter,
      .has_unknown_speed = config.has_unknown_speed,
  };
  g_did_choose_video_adapter = false;
  g_did_choose_speed = false;
  SelectItem(kFormMemory);
  return ScreenOpen(&kVMConfigScreen);
}

// The drives as the form has them, its strings the form's.
static void FormDrives(VMOpsDrives* drives) {
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    drives->paths[drive] =
        g_drives[drive].is_present ? g_drives[drive].path : NULL;
    drives->blank_sizes[drive] = g_drives[drive].blank_size;
  }
  for (uint8_t floppy = 0; floppy < kNumVMFloppyDrives; ++floppy) {
    drives->floppy_types[floppy] = g_drives[floppy].is_present
                                       ? g_drives[floppy].floppy_type
                                       : Y_FDC_DRIVE_TYPE_NONE;
  }
}

static Y_NOINLINE ScreenResult Create(void) {
  VMOpsDrives drives;
  FormDrives(&drives);
  VMEntry created;
  char problem[kVMProblemLength + 1];
  char what[kListBoxNarrowColumns];
  snprintf(what, sizeof(what), "Writing %s's blank disks...", g_name);
  const uint64_t start_us = VMManagerNowUs(g_vm_manager);
  // Blank disks are written through the guest's RAM, which is zeroed after.
  FSTransfer transfer = VMManagerBeginCopy(g_vm_manager, "New VM", what);
  const VMOpsResult result =
      VMOpsCreate(g_name, &drives, &g_machine, &transfer, &created, problem);
  VMManagerEndCopy(g_vm_manager);
  if (result == kVMOpsRefused) {
    VMManagerSetProblem(g_vm_manager, problem);
    return ScreenStays();
  }
  VMManagerNoteChange(g_vm_manager, created.name, false);
  if (result == kVMOpsDone) {
    if (g_vm_manager->config.logger != NULL &&
        g_vm_manager->config.log_module != NULL) {
      Y_LOG(
          g_vm_manager->config.logger, g_vm_manager->config.log_module,
          Y_LOG_LEVEL_INFO, "vm_created", Y_LOG_STRING("name", created.name),
          Y_LOG_STRING(
              "video_adapter",
              VMConfigVideoAdapterName(g_machine.video_adapter)),
          Y_LOG_UINT("memory_kb", g_machine.memory_kb),
          Y_LOG_BOOL("blank_fd1", drives.blank_sizes[kVMDriveFD1] != 0),
          Y_LOG_BOOL("blank_fd2", drives.blank_sizes[kVMDriveFD2] != 0),
          Y_LOG_BOOL("blank_hd1", drives.blank_sizes[kVMDriveHD1] != 0),
          Y_LOG_BOOL("blank_hd2", drives.blank_sizes[kVMDriveHD2] != 0),
          Y_LOG_UINT(
              "ms", (VMManagerNowUs(g_vm_manager) - start_us) /
                        kMicrosecondsPerMillisecond));
    }
  } else {
    VMManagerSetProblem(g_vm_manager, problem);
    if (g_vm_manager->config.logger != NULL &&
        g_vm_manager->config.log_module != NULL) {
      Y_LOG(
          g_vm_manager->config.logger, g_vm_manager->config.log_module,
          Y_LOG_LEVEL_WARN, "vm_not_created",
          Y_LOG_STRING("name", created.name), Y_LOG_STRING("problem", problem));
    }
  }
  return ScreenBack();
}

static Y_NOINLINE ScreenResult Save(void) {
  const VMEntry vm = g_vm_manager->config.vms->vms[g_vm];
  VMOpsDrives drives;
  FormDrives(&drives);
  char problem[kVMProblemLength + 1];
  char what[kListBoxNarrowColumns];
  snprintf(what, sizeof(what), "Writing %s's blank disks...", vm.name);
  FSTransfer transfer = VMManagerBeginCopy(g_vm_manager, "Configure", what);
  const VMOpsResult result =
      VMOpsEdit(&vm, &drives, &g_machine, &transfer, problem);
  VMManagerEndCopy(g_vm_manager);
  if (result == kVMOpsRefused) {
    VMManagerSetProblem(g_vm_manager, problem);
    return ScreenStays();
  }
  VMManagerNoteChange(g_vm_manager, vm.name, true);
  if (result == kVMOpsDone) {
    if (g_vm_manager->config.logger != NULL &&
        g_vm_manager->config.log_module != NULL) {
      Y_LOG(
          g_vm_manager->config.logger, g_vm_manager->config.log_module,
          Y_LOG_LEVEL_INFO, "vm_edited", Y_LOG_STRING("name", vm.name),
          Y_LOG_STRING(
              "video_adapter",
              VMConfigVideoAdapterName(g_machine.video_adapter)),
          Y_LOG_UINT("memory_kb", g_machine.memory_kb));
    }
  } else {
    VMManagerShowProblem(g_vm_manager, "vm_not_edited", &vm, problem);
  }
  return ScreenBack();
}

// A key while the name is selected: a character a name can have to add, and
// Backspace to take the last off. Returns whether the key was the name's.
static bool TypeName(UIKeyEvent event) {
  if (event.key == kUIKeyBackspace) {
    if (g_name_length > 0) {
      g_name[--g_name_length] = '\0';
      g_list_box.is_dirty = true;
    }
    return true;
  }
  if (event.key != kUIKeyChar || !FSIsFolderNameCharacter(event.character)) {
    return false;
  }
  if (g_name_length < kFSMaxFolderName) {
    g_name[g_name_length++] = (char)toupper((unsigned char)event.character);
    g_name[g_name_length] = '\0';
    g_list_box.is_dirty = true;
  }
  return true;
}

// Carry out the item selected: create or save the VM, move on from the
// name to the memory size, or open the memory's, the video adapter's, speed's,
// or a drive's choices.
static ScreenResult OnSelect(void) {
  const uint8_t item = SelectedItem();
  if (item == kFormCreate) {
    return g_is_existing ? Save() : Create();
  }
  if (item == kFormName) {
    SelectItem(kFormMemory);
    return ScreenStays();
  }
  if (item == kFormMemory) {
    return VMMemoryScreenOpen(
        &g_machine.memory_kb, g_vm_manager->config.direct_memory_limit_bytes);
  }
  if (item == kFormVideoAdapter) {
    return VMVideoAdapterScreenOpen(
        &g_machine.video_adapter, &g_did_choose_video_adapter);
  }
  if (item == kFormSpeed) {
    return VMSpeedScreenOpen(&g_machine.speed, true, &g_did_choose_speed);
  }
  const uint8_t drive = (uint8_t)(item - kFormDriveA);
  return VMDriveConfigScreenOpen(g_vm_manager, drive, &g_drives[drive]);
}

static ScreenResult OnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  // Backspace erases the name rather than leaving the form, wherever it is:
  // Esc leaves it.
  if ((SelectedItem() == kFormName && TypeName(event)) ||
      event.key == kUIKeyBackspace) {
    return ScreenStays();
  }
  const uint8_t num_items = (uint8_t)(kNumFormItems - FirstItem());
  switch (ListBoxHandleKey(&g_list_box, event.key, num_items)) {
    case kListBoxActionSelect:
      return OnSelect();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

// A new VM's name, typed in place with a cursor while it is selected, and the
// drives, with what each holds - or for an existing VM, the drives alone,
// under its name.
static void OnDraw(Box* box) {
  char rows[kNumFormItems][kListBoxNarrowColumns];
  BoxItem items[kNumFormItems];
  const char* cursor =
      SelectedItem() == kFormName && g_name_length < kFSMaxFolderName ? "_"
                                                                      : "";
  snprintf(
      rows[kFormName], sizeof(rows[kFormName]), "%-15s %s%s", "Name", g_name,
      cursor);
  items[kFormName] = (BoxItem){rows[kFormName], false};
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    const uint8_t item = (uint8_t)(kFormDriveA + drive);
    enum {
      // Room after "%-15s " (16 cols) before '>' at column 37 in a 40-col box.
      kDriveNameWidth = 17,
    };
    const char* what = "empty";
    char name[kDriveNameWidth + 1];
    char blank_label[24];
    if (!g_drives[drive].is_present) {
      what = "disabled";
    } else if (g_drives[drive].blank_size != 0) {
      if (drive >= kVMDriveHD1) {
        snprintf(
            blank_label, sizeof(blank_label), "new %uMB image",
            (unsigned)HardDiskSizeInMB(g_drives[drive].blank_size));
        what = blank_label;
      } else if (g_drives[drive].blank_size == Y_FDC_FORMAT_1440KB_IMAGE_SIZE) {
        what = "new 1.44MB image";
      } else if (g_drives[drive].blank_size == Y_FDC_FORMAT_1200KB_IMAGE_SIZE) {
        what = "new 1.2MB image";
      } else if (g_drives[drive].blank_size == Y_FDC_FORMAT_720KB_IMAGE_SIZE) {
        what = "new 720KB image";
      } else {
        what = "new 360KB image";
      }
    } else if (g_drives[drive].path[0] != '\0') {
      DiskImageName(g_drives[drive].path, name, kDriveNameWidth);
      what = name;
    }
    snprintf(
        rows[item], sizeof(rows[item]), "%-15s %s", kVMDriveNames[drive], what);
    items[item] = (BoxItem){rows[item], true};
  }
  char memory[kVMMemoryLabelLength + 1];
  VMMemoryFormat(
      g_machine.memory_kb, g_vm_manager->config.direct_memory_limit_bytes,
      memory, sizeof(memory));
  snprintf(
      rows[kFormMemory], sizeof(rows[kFormMemory]), "%-15s %s", "Memory",
      memory);
  items[kFormMemory] = (BoxItem){rows[kFormMemory], true};
  snprintf(
      rows[kFormVideoAdapter], sizeof(rows[kFormVideoAdapter]), "%-15s %s",
      "Video adapter", VMConfigVideoAdapterLabel(g_machine.video_adapter));
  items[kFormVideoAdapter] = (BoxItem){rows[kFormVideoAdapter], true};
  snprintf(
      rows[kFormSpeed], sizeof(rows[kFormSpeed]), "%-15s %s", "Speed",
      VMConfigSpeedLabel(g_machine.speed));
  items[kFormSpeed] = (BoxItem){rows[kFormSpeed], true};
  items[kFormCreate] = (BoxItem){g_is_existing ? "Save" : "Create", false};
  ListBoxDrawItems(
      box, g_is_existing ? g_vm_manager->config.vms->vms[g_vm].name : "New VM",
      NULL, 0, &items[FirstItem()], (uint8_t)(kNumFormItems - FirstItem()),
      g_list_box.selected, true);
}

static const char* Hint(void) {
  return UIHintText(
      SelectedItem() == kFormName ? kUIHintFormName : kUIHintForm);
}

static const char* PageName(void) {
  return g_is_existing ? "vm_configure" : "vm_create";
}

static ScreenResult OnResume(void) {
  if (g_did_choose_video_adapter) {
    g_did_choose_video_adapter = false;
    g_machine.has_unknown_video_adapter = false;
  }
  if (g_did_choose_speed) {
    g_did_choose_speed = false;
    g_machine.has_unknown_speed = false;
  }
  return ScreenStays();
}

const Screen kVMConfigScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
