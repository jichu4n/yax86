// Read-only VM discovery: listing the VM folders under `yax86/vm` on a
// mounted FatFs volume and looking them up by name.
#ifndef YAX86_SHARED_VM_VM_LIST_FATFS_H
#define YAX86_SHARED_VM_VM_LIST_FATFS_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/vm/vm_config.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // The most VMs listed: the first found past this are left out.
  kVMListMaxVMs = 16,
};

typedef struct VMList {
  VMEntry vms[kVMListMaxVMs];
  uint8_t num_vms;
  // Whether there were more VMs than the list holds.
  bool is_truncated;
} VMList;

// List the VMs in `yax86/vm` on a mounted FatFs volume, sorted by name. Each
// VM is a non-hidden, non-system directory containing a non-directory `vm.cfg`.
// An empty list means there are none to choose from.
void VMListFatFsRead(VMList* list);

// The index in the list of the VM named name, in any capitals, or
// kVMListMaxVMs if there is none.
uint8_t VMListFind(const VMList* list, const char* name);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_VM_VM_LIST_FATFS_H
