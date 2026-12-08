#include "shared/ui/vm_manager_fatfs.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "shared/ui/list_box.h"
#include "shared/vm/vm_config_fatfs.h"

enum {
  kBytesPerKB = 1024,
};

// The active transfer's manager, title, and action line, used by
// ShowCopyProgress().
static const VMManager* g_copy_manager;
static const char* g_copy_title;
static const char* g_copy_what;

void VMManagerNoteChange(
    VMManager* vm_manager, const char* name, bool should_show_vm) {
  vm_manager->did_change = true;
  snprintf(vm_manager->to_select, sizeof(vm_manager->to_select), "%s", name);
  vm_manager->should_show_vm = should_show_vm;
}

void VMManagerSetProblem(const VMManager* vm_manager, const char* problem) {
  if (vm_manager->config.set_problem != NULL) {
    vm_manager->config.set_problem(problem, vm_manager->config.context);
  }
}

void VMManagerShowProblem(
    const VMManager* vm_manager, const char* event, const VMEntry* vm,
    const char* problem) {
  VMManagerSetProblem(vm_manager, problem);
  if (vm_manager->config.logger != NULL &&
      vm_manager->config.log_module != NULL) {
    Y_LOG(
        vm_manager->config.logger, vm_manager->config.log_module,
        Y_LOG_LEVEL_WARN, event, Y_LOG_STRING("path", vm->path),
        Y_LOG_STRING("problem", problem));
  }
}

void VMManagerLogIgnored(
    const char* path, const char* key, const char* value, void* context) {
  const VMManager* vm_manager = context;
  if (vm_manager == NULL || vm_manager->config.logger == NULL ||
      vm_manager->config.log_module == NULL) {
    return;
  }
  if (value == NULL) {
    Y_LOG(
        vm_manager->config.logger, vm_manager->config.log_module,
        Y_LOG_LEVEL_WARN, "vm_config_key_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key));
  } else {
    Y_LOG(
        vm_manager->config.logger, vm_manager->config.log_module,
        Y_LOG_LEVEL_WARN, "vm_config_value_ignored", Y_LOG_STRING("path", path),
        Y_LOG_STRING("key", key), Y_LOG_STRING("value", value));
  }
}

bool VMManagerReadConfig(
    const VMManager* vm_manager, const VMEntry* vm, VMConfig* config,
    char problem[kVMProblemLength + 1]) {
  return VMConfigFatFsRead(
      vm, config, VMManagerLogIgnored, (void*)vm_manager, problem);
}

VMOpsBootDefault VMManagerBootDefault(const VMManager* vm_manager) {
  return (VMOpsBootDefault){
      .current = vm_manager->config.boot_default,
      .save = vm_manager->config.save_boot_default,
      .context = vm_manager->config.context,
  };
}

uint64_t VMManagerNowUs(const VMManager* vm_manager) {
  return vm_manager->config.now_us != NULL ? vm_manager->config.now_us() : 0;
}

void VMManagerFormatProgressBox(
    Box* box, const char* title, const char* what, uint64_t done,
    uint64_t total) {
  char progress[48];
  snprintf(
      progress, sizeof(progress), "%lu of %lu KB",
      (unsigned long)(done / kBytesPerKB),
      (unsigned long)(total / kBytesPerKB));
  const char* const lines[] = {what, progress};
  ListBoxDrawItems(box, title, lines, 2, NULL, 0, 0, true);
}

static void ShowCopyProgress(uint64_t done, uint64_t total) {
  if (g_copy_manager != NULL && g_copy_manager->config.draw_progress != NULL) {
    g_copy_manager->config.draw_progress(
        g_copy_title, g_copy_what, done, total, g_copy_manager->config.context);
  }
}

FSTransfer VMManagerBeginCopy(
    const VMManager* vm_manager, const char* title, const char* what) {
  g_copy_manager = vm_manager;
  g_copy_title = title;
  g_copy_what = what;
  return (FSTransfer){
      .buffer = vm_manager->config.copy_buffer,
      .buffer_size = vm_manager->config.copy_buffer_size,
      .progress =
          vm_manager->config.draw_progress != NULL ? ShowCopyProgress : NULL,
  };
}

void VMManagerEndCopy(const VMManager* vm_manager) {
  if (vm_manager->config.copy_buffer != NULL &&
      vm_manager->config.copy_buffer_size > 0) {
    memset(
        vm_manager->config.copy_buffer, 0, vm_manager->config.copy_buffer_size);
  }
  g_copy_manager = NULL;
  g_copy_title = NULL;
  g_copy_what = NULL;
}
