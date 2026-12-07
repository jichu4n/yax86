// Shared state and board callbacks for the Manage VMs screen flow: the list of
// VMs on the card, the RAM buffer a copy or blank-disk write goes through, and
// what a child screen changed on the card, for the VM manager's screen to show
// once it is back on top.
//
// Also what those screens have in common in carrying out a change: showing and
// logging a problem, reading a VM's config, formatting and drawing a copy's
// progress as it goes, and zeroing the copy buffer afterwards.
#ifndef YAX86_SHARED_UI_VM_MANAGER_FATFS_H
#define YAX86_SHARED_UI_VM_MANAGER_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "core/util.h"
#include "shared/fs/fs_fatfs.h"
#include "shared/ui/box.h"
#include "shared/vm/vm_config.h"
#include "shared/vm/vm_list_fatfs.h"
#include "shared/vm/vm_ops_fatfs.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef struct VMManagerConfig {
  // The launcher's VM list, refreshed whenever a child screen modifies the
  // card. Must outlive the Manage VMs flow.
  VMList* vms;
  // Guest RAM (or scratch storage) lent before a VM starts for copying files
  // and writing blank disks, and its length in bytes. Zeroed on completion by
  // VMManagerEndCopy().
  uint8_t* copy_buffer;
  uint32_t copy_buffer_size;
  // Guest memory size in bytes above which memory sizes are labelled
  // "(paged)". Pass Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE on hosts that
  // never page.
  uint32_t direct_memory_limit_bytes;
  // Optional board context passed to callbacks below.
  void* context;
  // Optional callback to re-read vms after a card change (e.g. mounting the
  // card lazily first). When NULL, VMListFatFsRead(vms) is called directly.
  void (*refresh_vms)(VMList* vms, void* context);
  // Optional callback to read a VM's vm.cfg (e.g. logging unknown keys). When
  // NULL, VMConfigFatFsRead() is called directly.
  bool (*read_vm_config)(
      const VMEntry* vm, VMConfig* config, char problem[kVMProblemLength + 1],
      void* context);
  // Optional pointer to the board's current default VM name (e.g.
  // settings->boot_default) and callback to save it on rename or delete. Both
  // must be non-NULL to keep the default VM in sync.
  const char* boot_default;
  bool (*save_boot_default)(
      const char* name, void* context, char problem[kVMProblemLength + 1]);
  // Optional monotonic microsecond clock for elapsed-time logging on create
  // and clone. When NULL, elapsed ms is logged as 0.
  uint64_t (*now_us)(void);
  // Optional callback to display an error message on the status row.
  void (*set_problem)(const char* problem, void* context);
  // Optional callback invoked immediately during blocking blank-disk creation
  // and VM cloning so the board can paint progress via
  // VMManagerFormatProgressBox().
  void (*draw_progress)(
      const char* title, const char* what, uint64_t done, uint64_t total,
      void* context);
  // Optional logger and log module for VM lifecycle events. Both must be
  // non-NULL to emit log lines.
  YLogger* logger;
  const YLogModule* log_module;
  // Optional status-row key legends; NULL selects each screen's default hint.
  // Any non-NULL string must outlive the Manage VMs flow.
  const char* list_hint;
  const char* browser_hint;
  const char* form_hint;
  const char* form_name_hint;
  const char* rename_hint;
  const char* clone_hint;
} VMManagerConfig;

typedef struct VMManager {
  VMManagerConfig config;
  // Set by a screen that changed the card, before it goes back: the VM to
  // select once the list is read again, the first if it is not there, and
  // whether to show its screen too.
  bool did_change;
  char to_select[kVMNameLength + 1];
  bool should_show_vm;
} VMManager;

// Note that the card changed, with name the VM to select after, and with
// should_show_vm, to show its screen too.
void VMManagerNoteChange(
    VMManager* vm_manager, const char* name, bool should_show_vm);

// Display problem on the board's status row, if a callback is configured.
void VMManagerSetProblem(const VMManager* vm_manager, const char* problem);

// Show why something could not be done to vm, and log it as event.
void VMManagerShowProblem(
    const VMManager* vm_manager, const char* event, const VMEntry* vm,
    const char* problem);

// Read vm's configuration using config.read_vm_config if set, otherwise
// VMConfigFatFsRead().
bool VMManagerReadConfig(
    const VMManager* vm_manager, const VMEntry* vm, VMConfig* config,
    char problem[kVMProblemLength + 1]);

// Build a VMOpsBootDefault hook from vm_manager's configuration.
VMOpsBootDefault VMManagerBootDefault(const VMManager* vm_manager);

// Read the board's monotonic microsecond clock, or 0 if unconfigured.
uint64_t VMManagerNowUs(const VMManager* vm_manager);

// Format a blocking copy or blank-disk progress dialog into box: a page titled
// title, saying what with the KB copied under it.
void VMManagerFormatProgressBox(
    Box* box, const char* title, const char* what, uint64_t done,
    uint64_t total);

// A transfer through the copy buffer that draws its progress as it goes via
// config.draw_progress. title and what must outlive the copy.
FSTransfer VMManagerBeginCopy(
    const VMManager* vm_manager, const char* title, const char* what);

// Zero the copy buffer after a copy, leaving it as the guest would find RAM
// at power on, whatever it held.
void VMManagerEndCopy(const VMManager* vm_manager);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_VM_MANAGER_FATFS_H
