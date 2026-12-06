#include "shared/vm/vm_list_fatfs.h"

#include <string.h>
#include <strings.h>

#include "ff.h"
#include "shared/fs/fs_fatfs.h"

// Add a VM where it belongs, keeping the list sorted by name.
static void Insert(VMList* list, const VMEntry* entry) {
  if (list->num_vms == kVMListMaxVMs) {
    list->is_truncated = true;
    return;
  }
  uint8_t i = list->num_vms;
  while (i > 0 && strcmp(list->vms[i - 1].name, entry->name) > 0) {
    list->vms[i] = list->vms[i - 1];
    --i;
  }
  list->vms[i] = *entry;
  ++list->num_vms;
}

uint8_t VMListFind(const VMList* list, const char* name) {
  for (uint8_t i = 0; i < list->num_vms; ++i) {
    if (strcasecmp(list->vms[i].name, name) == 0) {
      return i;
    }
  }
  return kVMListMaxVMs;
}

// Add a folder of the VMs folder to the list, if it is a VM: a folder,
// neither hidden nor a system folder, with a vm.cfg in it.
static bool TakeVMFolder(const FILINFO* info, void* context) {
  VMList* list = context;
  VMEntry entry;
  FILINFO config;
  if ((info->fattrib & AM_DIR) && !(info->fattrib & (AM_HID | AM_SYS)) &&
      VMEntryMake(info->fname, &entry) &&
      f_stat(entry.path, &config) == FR_OK && !(config.fattrib & AM_DIR)) {
    Insert(list, &entry);
  }
  return true;
}

void VMListFatFsRead(VMList* list) {
  list->num_vms = 0;
  list->is_truncated = false;
  FSListFolder(kVMsFolder, TakeVMFolder, list);
}
