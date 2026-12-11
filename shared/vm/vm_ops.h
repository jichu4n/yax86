// FatFs VM folder operations: inspecting what deleting a VM would take,
// making a new VM, editing its configuration, renaming it, cloning it, and
// deleting it, on an already-mounted FatFs volume.
//
// Everything in a VM's folder is its own, and goes with it: renamed, copied
// or deleted. An image a VM names outside its folder is shared, and stays
// where it is - a copy names the same image. What names the VM or a file in
// its folder follows a rename: boot_default (via the optional callback), and
// any VM's drives, the VM's own written from the card's root included.
#ifndef YAX86_SHARED_VM_VM_OPS_H
#define YAX86_SHARED_VM_VM_OPS_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/fs/fs.h"
#include "shared/vm/vm_config.h"
#include "shared/vm/vm_list.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // The most files and VMs VMOpsDescribe() names.
  kVMOpsNumNamed = 3,
  // Display width kept for each named file in VMOpsContents.
  kVMOpsFileNameLength = 24,
};

// What deleting a VM would take with it.
typedef struct VMOpsContents {
  // The files and folders in the VM's folder besides its vm.cfg, and the
  // first few of their shortened display names.
  uint8_t num_files;
  char files[kVMOpsNumNamed][kVMOpsFileNameLength + 1];
  // The other VMs with a drive naming a file in the folder, which would be
  // left without that disk, and the first few of their names.
  uint8_t num_users;
  char users[kVMOpsNumNamed][kVMNameLength + 1];
} VMOpsContents;

// What a VM's drives are to hold: each an image, a path from the card's root
// or empty for none, or NULL for floppy disk 2 left out of the machine - or a
// new blank disk of the VM's own, sized in bytes (0 if not a new blank disk) -
// and each floppy drive's mechanism type.
typedef struct VMOpsDrives {
  const char* paths[kNumVMDrives];
  uint32_t blank_sizes[kNumVMDrives];
  YFDCDriveType floppy_types[kNumVMFloppyDrives];
} VMOpsDrives;

// Optional hook for keeping a board's saved default VM in sync with a rename
// or delete.
typedef struct VMOpsBootDefault {
  // Current saved default VM name, or NULL / empty if none.
  const char* current;
  // Save the updated default VM name ("" when cleared). Returns false, with
  // problem described, if saving failed.
  bool (*save)(
      const char* name, void* context, char problem[kVMProblemLength + 1]);
  void* context;
} VMOpsBootDefault;

// How making, editing, renaming or cloning a VM went.
typedef enum VMOpsResult {
  kVMOpsDone = 0,
  // What was asked will not do - a name, or one image in two drives - and
  // nothing was changed.
  kVMOpsRefused,
  // The card would not do it, or did part of it.
  kVMOpsFailed,
} VMOpsResult;

// What deleting vm would take, of the VMs in list. Unknown keys and named
// values in other VMs' vm.cfg are reported to on_ignored if non-NULL.
void VMOpsDescribe(
    const VMList* list, const VMEntry* vm, VMConfigOnIgnored on_ignored,
    void* ignored_context, VMOpsContents* contents);

// Rename vm to name - its folder - and write what names it or a file in it
// again to follow: boot_default (if provided and matching vm->name), and the
// drives of the VMs in list. renamed is the VM under its new name. A name is
// up to kFSMaxFolderName letters, digits, - and _, and no DOS device's.
// Anything but kVMOpsDone comes with the problem described: a name that will
// not do, or one taken; or a folder that could not be renamed, or something
// naming it that could not be written again after. Unknown keys and named
// values in vm.cfg files read while retargeting are reported to on_ignored if
// non-NULL.
VMOpsResult VMOpsRename(
    const VMList* list, const VMOpsBootDefault* boot_default, const VMEntry* vm,
    const char* name, VMConfigOnIgnored on_ignored, void* ignored_context,
    VMEntry* renamed, char problem[kVMProblemLength + 1]);

// Make a new VM, name: its folder (creating parent folders under kVMsFolder if
// needed), with a vm.cfg naming its drives and machine settings, and its blank
// disks, written through transfer's buffer, calling its progress as it goes. A
// blank floppy is zeros, unformatted as a new disk was, for DOS's FORMAT:
// 360KB, 720KB, 1.2MB or 1.44MB for drive A or B, `fd1.img` or `fd2.img`. A
// blank hard disk (`hd1.img` or `hd2.img`) is allocated contiguously with
// f_expand() with only its first cylinder zeroed (falling back to full zeros
// if fragmented), for FDISK and FORMAT. When a name is taken, `fd1_2.img`,
// `hd1_2.img` and on are used instead. Free space is checked with f_getfree()
// before creating, and one image in two drives is refused. created is the new
// VM. Anything but kVMOpsDone comes with the problem described, as for
// VMOpsRename(); a VM that could not be made has what was made of it
// deleted.
VMOpsResult VMOpsCreate(
    const char* name, const VMOpsDrives* drives, const VMMachine* machine,
    FSTransfer* transfer, VMEntry* created, char problem[kVMProblemLength + 1]);

// Change what vm's drives hold and its machine settings, as VMOpsCreate()
// makes them. An image of the VM's own that a drive no longer holds stays in
// its folder, deleted with the VM. Anything but kVMOpsDone comes with the
// problem described; blank disks made for a change that could not be saved are
// deleted.
VMOpsResult VMOpsEdit(
    const VMEntry* vm, const VMOpsDrives* drives, const VMMachine* machine,
    FSTransfer* transfer, char problem[kVMProblemLength + 1]);

// Copy vm's folder as a new VM, name, moving the files through transfer's
// buffer and calling its progress as it goes. The copy's drives that name a
// file in the original's folder are written again to name its own. copy is the
// new VM. Anything but kVMOpsDone comes with the problem described, as for
// VMOpsRename(); a copy that could not be made has what was made of it
// deleted. Unknown keys and named values in the copy's vm.cfg are reported to
// on_ignored if non-NULL.
VMOpsResult VMOpsClone(
    const VMEntry* vm, const char* name, FSTransfer* transfer,
    VMConfigOnIgnored on_ignored, void* ignored_context, VMEntry* copy,
    char problem[kVMProblemLength + 1]);

// Delete vm's folder and everything in it, its vm.cfg last, so that a delete
// cut short leaves a VM to delete again. boot_default, if provided and naming
// the VM, is cleared to "", leaving the first VM listed as the default. Other
// VMs' drives naming a file in it are left as they are, and find it gone when
// they start.
bool VMOpsDelete(
    const VMOpsBootDefault* boot_default, const VMEntry* vm,
    char problem[kVMProblemLength + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_VM_VM_OPS_H
