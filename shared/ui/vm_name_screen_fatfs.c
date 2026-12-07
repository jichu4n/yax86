#include "shared/ui/vm_name_screen_fatfs.h"

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>

#include "core/util.h"
#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

enum {
  kMicrosecondsPerMillisecond = 1000,
};

static const char kDefaultRenameHint[] =
    "Enter=Rename  Backspace=Erase  Esc=Cancel";
static const char kDefaultCloneHint[] =
    "Enter=Clone  Backspace=Erase  Esc=Cancel";

extern const Screen kVMNameScreen;

static VMManager* g_vm_manager;
// The list box, for whether it is out of date. It has no items to select.
static ListBox g_list_box;
// The VM, an index in the list; the name being typed; and whether it is for
// a clone rather than a rename.
static uint8_t g_vm;
static char g_name[kFSMaxFolderName + 1];
static uint8_t g_name_length;
static bool g_is_cloning;

ScreenResult VMNameScreenOpen(
    VMManager* vm_manager, uint8_t index, bool is_cloning) {
  g_vm_manager = vm_manager;
  g_vm = index;
  g_is_cloning = is_cloning;
  const char* name = vm_manager->config.vms->vms[index].name;
  g_name_length = 0;
  while (name[g_name_length] != '\0' && g_name_length < kFSMaxFolderName) {
    g_name[g_name_length] = name[g_name_length];
    ++g_name_length;
  }
  // A clone's name has _2 at the end, in the name's 8 characters.
  if (is_cloning) {
    if (g_name_length > kFSMaxFolderName - 2) {
      g_name_length = kFSMaxFolderName - 2;
    }
    g_name[g_name_length++] = '_';
    g_name[g_name_length++] = '2';
  }
  g_name[g_name_length] = '\0';
  return ScreenOpen(&kVMNameScreen);
}

static Y_NOINLINE ScreenResult Rename(void) {
  const VMEntry vm = g_vm_manager->config.vms->vms[g_vm];
  VMEntry renamed;
  char problem[kVMProblemLength + 1];
  const VMOpsBootDefault boot_default = VMManagerBootDefault(g_vm_manager);
  const VMOpsResult result = VMOpsFatFsRename(
      g_vm_manager->config.vms, &boot_default, &vm, g_name, &renamed, problem);
  if (result == kVMOpsRefused) {
    VMManagerSetProblem(g_vm_manager, problem);
    return ScreenStays();
  }
  VMManagerNoteChange(
      g_vm_manager, result == kVMOpsDone ? renamed.name : vm.name, false);
  if (result == kVMOpsDone) {
    if (g_vm_manager->config.logger != NULL &&
        g_vm_manager->config.log_module != NULL) {
      Y_LOG(
          g_vm_manager->config.logger, g_vm_manager->config.log_module,
          Y_LOG_LEVEL_INFO, "vm_renamed", Y_LOG_STRING("from", vm.name),
          Y_LOG_STRING("to", renamed.name));
    }
  } else {
    VMManagerShowProblem(g_vm_manager, "vm_not_renamed", &vm, problem);
  }
  return ScreenBack();
}

static Y_NOINLINE ScreenResult Clone(void) {
  const VMEntry vm = g_vm_manager->config.vms->vms[g_vm];
  VMEntry copy;
  char problem[kVMProblemLength + 1];
  char what[kListBoxNarrowColumns];
  snprintf(what, sizeof(what), "Copying %s to %s...", vm.name, g_name);
  const uint64_t start_us = VMManagerNowUs(g_vm_manager);
  FSTransfer transfer = VMManagerBeginCopy(g_vm_manager, "Clone", what);
  const VMOpsResult result =
      VMOpsFatFsClone(&vm, g_name, &transfer, &copy, problem);
  VMManagerEndCopy(g_vm_manager);
  if (result == kVMOpsRefused) {
    VMManagerSetProblem(g_vm_manager, problem);
    return ScreenStays();
  }
  VMManagerNoteChange(
      g_vm_manager, result == kVMOpsDone ? copy.name : vm.name, false);
  if (result == kVMOpsDone) {
    if (g_vm_manager->config.logger != NULL &&
        g_vm_manager->config.log_module != NULL) {
      Y_LOG(
          g_vm_manager->config.logger, g_vm_manager->config.log_module,
          Y_LOG_LEVEL_INFO, "vm_cloned", Y_LOG_STRING("from", vm.name),
          Y_LOG_STRING("to", copy.name),
          Y_LOG_UINT(
              "ms", (VMManagerNowUs(g_vm_manager) - start_us) /
                        kMicrosecondsPerMillisecond));
    }
  } else {
    VMManagerShowProblem(g_vm_manager, "vm_not_cloned", &vm, problem);
  }
  return ScreenBack();
}

static ScreenResult OnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (event.key) {
    case kUIKeyEnter:
      return g_is_cloning ? Clone() : Rename();
    case kUIKeyEsc:
      return ScreenBack();
    case kUIKeyBackspace:
      if (g_name_length > 0) {
        g_name[--g_name_length] = '\0';
        g_list_box.is_dirty = true;
      }
      return ScreenStays();
    case kUIKeyChar:
      if (FSIsFolderNameCharacter(event.character) &&
          g_name_length < kFSMaxFolderName) {
        g_name[g_name_length++] = (char)toupper((unsigned char)event.character);
        g_name[g_name_length] = '\0';
        g_list_box.is_dirty = true;
      }
      return ScreenStays();
    default:
      return ScreenStays();
  }
}

// The name being typed, in a field marked as the item selected is, with a
// cursor after it while there is room.
static void OnDraw(Box* box) {
  char title[kListBoxNarrowColumns];
  snprintf(
      title, sizeof(title), "%s %s", g_is_cloning ? "Clone" : "Rename",
      g_vm_manager->config.vms->vms[g_vm].name);
  const char* const lines[] = {
      g_is_cloning ? "Name of the copy:" : "New name:",
      "",
      "",
      "Up to 8 letters, digits, - and _.",
  };
  ListBoxDrawItems(
      box, title, lines, sizeof(lines) / sizeof(lines[0]), NULL, 0, 0, true);
  // The field, on the blank line: the box's edge, a blank row, then the
  // first line.
  BoxTextRow* row = &box->text[3];
  char field[kFSMaxFolderName + 1];
  for (uint8_t i = 0; i < kFSMaxFolderName; ++i) {
    field[i] = i < g_name_length ? g_name[i] : ' ';
  }
  if (g_name_length < kFSMaxFolderName) {
    field[g_name_length] = '_';
  }
  field[kFSMaxFolderName] = '\0';
  BoxPutText(row, box->columns, 3, field, kBoxAttrSelected);
}

static const char* Hint(void) {
  if (g_is_cloning) {
    return g_vm_manager->config.clone_hint != NULL
               ? g_vm_manager->config.clone_hint
               : kDefaultCloneHint;
  }
  return g_vm_manager->config.rename_hint != NULL
             ? g_vm_manager->config.rename_hint
             : kDefaultRenameHint;
}

static const char* PageName(void) { return "vm_name"; }

const Screen kVMNameScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
