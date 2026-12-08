#include "vm_list.h"

#include "disk_image.h"

void VMListRead(VMList* list) {
  list->num_vms = 0;
  list->is_truncated = false;
  if (DiskImageMountCard() != kDiskImageOpen) {
    return;
  }
  VMListFatFsRead(list);
}
