#include "shared/vm/vm_ops_fatfs.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "ff.h"
#include "shared/vm/vm_config_fatfs.h"

static const char kConfigFile[] = "vm.cfg";

// A blank disk's file, in its VM's folder, for each drive.
static const char* const kBlankFiles[kNumVMDrives] = {
    [kVMDriveFD1] = "fd1.img",
    [kVMDriveFD2] = "fd2.img",
    [kVMDriveHD1] = "hd1.img",
    [kVMDriveHD2] = "hd2.img",
};

// The stem of a blank disk's file when its own name is taken, before _2 to
// _9: fd1_2.img, hd1_2.img.
static const char* const kBlankStems[kNumVMDrives] = {
    [kVMDriveFD1] = "fd1",
    [kVMDriveFD2] = "fd2",
    [kVMDriveHD1] = "hd1",
    [kVMDriveHD2] = "hd2",
};

static bool TakeName(
    const char* name, VMEntry* entry, char problem[kVMProblemLength + 1]) {
  const size_t length = strlen(name);
  if (length == 0) {
    snprintf(problem, kVMProblemLength + 1, "Type a name for the VM");
    return false;
  }
  for (size_t i = 0; i < length; ++i) {
    if (length > kFSMaxFolderName || !FSIsFolderNameCharacter(name[i])) {
      snprintf(
          problem, kVMProblemLength + 1,
          "A name is up to %u letters, digits, - and _",
          (unsigned)kFSMaxFolderName);
      return false;
    }
  }
  if (FSIsDeviceName(name)) {
    snprintf(
        problem, kVMProblemLength + 1, "%s is the name of a DOS device", name);
    return false;
  }
  return VMEntryMake(name, entry);
}

// The folder a VM's file is in.
static void FolderOf(const VMEntry* vm, char folder[kFSMaxPath + 1]) {
  FSFolderOf(vm->path, folder);
}

static bool IsTaken(const VMEntry* vm, char problem[kVMProblemLength + 1]) {
  char folder[kFSMaxPath + 1];
  FolderOf(vm, folder);
  if (!FSExists(folder)) {
    return false;
  }
  snprintf(
      problem, kVMProblemLength + 1, "A VM named %s already exists", vm->name);
  return true;
}

// Create each path component of kVMsFolder if missing so creating the first VM
// on a fresh card succeeds.
static FRESULT EnsureVMsFolder(void) {
  char path[kFSMaxPath + 1];
  size_t length = 0;
  for (const char* p = kVMsFolder;; ++p) {
    if (*p == '/' || *p == '\0') {
      path[length] = '\0';
      const FRESULT result = f_mkdir(path);
      if (result != FR_OK && result != FR_EXIST) {
        return result;
      }
      if (*p == '\0') {
        return FR_OK;
      }
    }
    if (length >= kFSMaxPath) {
      return FR_INVALID_NAME;
    }
    path[length++] = *p;
  }
}

// Why the card would not do something to a VM: "Could not copy DOS330: the
// card is full".
static void Describe(
    const char* verb, const VMEntry* vm, FRESULT result,
    char problem[kVMProblemLength + 1]) {
  snprintf(
      problem, kVMProblemLength + 1, "Could not %s %s: %s", verb, vm->name,
      FSDescribeResult(result));
}

// Scratch storage kept off the stack, since ConfigFileFatFsUpdate() runs under
// these functions. The operations are not reentrant, so config (used by
// Describe/Rename/Clone) and blank_paths (used by Create/Edit) share storage,
// as do the pair of folder paths.
static union {
  VMConfig config;
  char blank_paths[kNumVMDrives][kFSMaxPath + 1];
} g_scratch;
static char g_path_a[kFSMaxPath + 1];
static char g_path_b[kFSMaxPath + 1];
static const char* g_paths[kNumVMDrives];

// Write again the drives of vm that name a file in from, to name it in to. A
// VM that does not read has what was read of it written again, and nothing
// else; one with nothing in from is not written.
static bool Retarget(
    const VMEntry* vm, const char* from, const char* to,
    VMConfigOnIgnoredKey on_ignored_key, void* ignored_context,
    char problem[kVMProblemLength + 1]) {
  char ignored[kVMProblemLength + 1];
  VMConfigFatFsRead(
      vm, &g_scratch.config, on_ignored_key, ignored_context, ignored);
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    const char* path = g_scratch.config.drives[drive];
    if (!FSIsInFolder(path, from)) {
      continue;
    }
    char rebased[kFSMaxPath + 1];
    const int length =
        snprintf(rebased, sizeof(rebased), "%s%s", to, path + strlen(from));
    if (length < 0 || (size_t)length >= sizeof(rebased)) {
      snprintf(
          problem, kVMProblemLength + 1, "A disk's path would be too long");
      return false;
    }
    if (!VMConfigFatFsSaveDrive(&g_scratch.config, drive, rebased, problem)) {
      return false;
    }
  }
  return true;
}

// A look through a VM's folder for VMOpsFatFsDescribe().
static bool CountFile(const FILINFO* info, void* context) {
  VMOpsContents* contents = context;
  if (strcasecmp(info->fname, kConfigFile) == 0) {
    return true;
  }
  if (contents->num_files < kVMOpsNumNamed) {
    snprintf(
        contents->files[contents->num_files],
        sizeof(contents->files[contents->num_files]), "%s", info->fname);
  }
  if (contents->num_files < UINT8_MAX) {
    ++contents->num_files;
  }
  return true;
}

void VMOpsFatFsDescribe(
    const VMList* list, const VMEntry* vm, VMConfigOnIgnoredKey on_ignored_key,
    void* ignored_context, VMOpsContents* contents) {
  contents->num_files = 0;
  contents->num_users = 0;
  char folder[kFSMaxPath + 1];
  FolderOf(vm, folder);
  FSListFolder(folder, CountFile, contents);
  for (uint8_t i = 0; i < list->num_vms; ++i) {
    const VMEntry* other = &list->vms[i];
    if (strcasecmp(other->name, vm->name) == 0) {
      continue;
    }
    char ignored[kVMProblemLength + 1];
    VMConfigFatFsRead(
        other, &g_scratch.config, on_ignored_key, ignored_context, ignored);
    for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
      if (FSIsInFolder(g_scratch.config.drives[drive], folder)) {
        if (contents->num_users < kVMOpsNumNamed) {
          memcpy(
              contents->users[contents->num_users], other->name,
              sizeof(other->name));
        }
        ++contents->num_users;
        break;
      }
    }
  }
}

VMOpsResult VMOpsFatFsRename(
    const VMList* list, const VMOpsBootDefault* boot_default, const VMEntry* vm,
    const char* name, VMConfigOnIgnoredKey on_ignored_key,
    void* ignored_context, VMEntry* renamed,
    char problem[kVMProblemLength + 1]) {
  if (!TakeName(name, renamed, problem)) {
    return kVMOpsRefused;
  }
  // The same name, perhaps in other capitals, which the card keeps as one.
  if (strcasecmp(vm->name, renamed->name) == 0) {
    *renamed = *vm;
    return kVMOpsDone;
  }
  if (IsTaken(renamed, problem)) {
    return kVMOpsRefused;
  }
  FolderOf(vm, g_path_a);
  FolderOf(renamed, g_path_b);
  const FRESULT result = f_rename(g_path_a, g_path_b);
  if (result != FR_OK) {
    Describe("rename", vm, result, problem);
    return kVMOpsFailed;
  }
  if (boot_default != NULL && boot_default->current != NULL &&
      boot_default->save != NULL &&
      strcasecmp(boot_default->current, vm->name) == 0 &&
      !boot_default->save(renamed->name, boot_default->context, problem)) {
    return kVMOpsFailed;
  }
  for (uint8_t i = 0; i < list->num_vms; ++i) {
    const VMEntry* other = &list->vms[i];
    if (!Retarget(
            strcasecmp(other->name, vm->name) == 0 ? renamed : other, g_path_a,
            g_path_b, on_ignored_key, ignored_context, problem)) {
      return kVMOpsFailed;
    }
  }
  return kVMOpsDone;
}

// A free name in folder for a blank disk for a drive: its own, or else
// hd1_2.img to hd1_9.img and the like. Returns false if none is free.
static bool BlankPath(
    const char* folder, uint8_t drive, char path[kFSMaxPath + 1]) {
  if (FSJoin(folder, kBlankFiles[drive], path) && !FSExists(path)) {
    return true;
  }
  for (char n = '2'; n <= '9'; ++n) {
    char name[kFSMaxName + 1];
    snprintf(name, sizeof(name), "%s_%c.img", kBlankStems[drive], n);
    if (FSJoin(folder, name, path) && !FSExists(path)) {
      return true;
    }
  }
  return false;
}

// Work out what vm's drives are to hold, in g_paths, refusing one image in
// two drives or a blank disk with no free name.
static bool PlanDrives(
    const VMEntry* vm, const char* folder, const VMOpsDrives* drives,
    FSTransfer* transfer, char problem[kVMProblemLength + 1]) {
  transfer->done = 0;
  transfer->total = 0;
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    g_paths[drive] = drives->paths[drive];
    const uint32_t blank_size = drives->blank_sizes[drive];
    if (g_paths[drive] == NULL || blank_size == 0) {
      continue;
    }
    if (!BlankPath(folder, drive, g_scratch.blank_paths[drive])) {
      snprintf(
          problem, kVMProblemLength + 1, "No name is free in %s for %s",
          vm->name, kVMDriveLabels[drive]);
      return false;
    }
    g_paths[drive] = g_scratch.blank_paths[drive];
    transfer->total += blank_size;
  }
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    for (uint8_t earlier = 0; earlier < drive; ++earlier) {
      if (g_paths[drive] != NULL && g_paths[earlier] != NULL &&
          g_paths[drive][0] != '\0' &&
          FSIsSamePath(g_paths[drive], g_paths[earlier])) {
        char name[kFSMaxName + 1];
        const char* slash = strrchr(g_paths[drive], '/');
        snprintf(
            name, sizeof(name), "%s",
            slash != NULL ? slash + 1 : g_paths[drive]);
        snprintf(
            problem, kVMProblemLength + 1, "%s is in both %s and %s", name,
            kVMDriveLabels[earlier], kVMDriveLabels[drive]);
        return false;
      }
    }
  }
  return true;
}

// Write the blank disks planned, then vm's file naming every drive and its
// machine settings. Deletes the blank disks written if it fails.
static bool WriteConfig(
    const VMEntry* vm, const VMOpsDrives* drives, const VMMachine* machine,
    FSTransfer* transfer, char problem[kVMProblemLength + 1]) {
  if (transfer->total > 0 && transfer->progress != NULL) {
    transfer->progress(0, transfer->total);
  }
  FRESULT result = FR_OK;
  uint8_t written = 0;
  for (; written < kNumVMDrives && result == FR_OK; ++written) {
    const uint32_t blank_size = drives->blank_sizes[written];
    if (blank_size != 0) {
      result =
          FSWriteZeros(g_scratch.blank_paths[written], blank_size, transfer);
    }
  }
  if (result != FR_OK) {
    Describe("make the disks of", vm, result, problem);
  } else if (
      VMConfigFatFsSave(vm, g_paths, drives->floppy_types, machine, problem)) {
    return true;
  }
  for (uint8_t drive = 0; drive < written; ++drive) {
    if (drives->blank_sizes[drive] != 0) {
      f_unlink(g_scratch.blank_paths[drive]);
    }
  }
  return false;
}

VMOpsResult VMOpsFatFsCreate(
    const char* name, const VMOpsDrives* drives, const VMMachine* machine,
    FSTransfer* transfer, VMEntry* created,
    char problem[kVMProblemLength + 1]) {
  if (!TakeName(name, created, problem) || IsTaken(created, problem)) {
    return kVMOpsRefused;
  }
  FolderOf(created, g_path_a);
  if (!PlanDrives(created, g_path_a, drives, transfer, problem)) {
    return kVMOpsRefused;
  }
  FRESULT result = EnsureVMsFolder();
  if (result == FR_OK) {
    result = f_mkdir(g_path_a);
  }
  if (result != FR_OK) {
    Describe("make", created, result, problem);
    return kVMOpsFailed;
  }
  if (WriteConfig(created, drives, machine, transfer, problem)) {
    return kVMOpsDone;
  }
  FSDeleteFolder(g_path_a, NULL);
  return kVMOpsFailed;
}

VMOpsResult VMOpsFatFsEdit(
    const VMEntry* vm, const VMOpsDrives* drives, const VMMachine* machine,
    FSTransfer* transfer, char problem[kVMProblemLength + 1]) {
  FolderOf(vm, g_path_a);
  if (!PlanDrives(vm, g_path_a, drives, transfer, problem)) {
    return kVMOpsRefused;
  }
  return WriteConfig(vm, drives, machine, transfer, problem) ? kVMOpsDone
                                                             : kVMOpsFailed;
}

VMOpsResult VMOpsFatFsClone(
    const VMEntry* vm, const char* name, FSTransfer* transfer,
    VMConfigOnIgnoredKey on_ignored_key, void* ignored_context, VMEntry* copy,
    char problem[kVMProblemLength + 1]) {
  if (!TakeName(name, copy, problem) || IsTaken(copy, problem)) {
    return kVMOpsRefused;
  }
  FolderOf(vm, g_path_a);
  FolderOf(copy, g_path_b);
  transfer->done = 0;
  transfer->total = FSFolderSize(g_path_a);
  if (transfer->progress != NULL) {
    transfer->progress(0, transfer->total);
  }
  const FRESULT result = FSCopyFolder(g_path_a, g_path_b, transfer);
  if (result != FR_OK) {
    Describe("copy", vm, result, problem);
    return kVMOpsFailed;
  }
  return Retarget(
             copy, g_path_a, g_path_b, on_ignored_key, ignored_context, problem)
             ? kVMOpsDone
             : kVMOpsFailed;
}

bool VMOpsFatFsDelete(
    const VMOpsBootDefault* boot_default, const VMEntry* vm,
    char problem[kVMProblemLength + 1]) {
  char folder[kFSMaxPath + 1];
  FolderOf(vm, folder);
  const FRESULT result = FSDeleteFolder(folder, kConfigFile);
  if (result != FR_OK) {
    Describe("delete", vm, result, problem);
    return false;
  }
  if (boot_default != NULL && boot_default->current != NULL &&
      boot_default->save != NULL &&
      strcasecmp(boot_default->current, vm->name) == 0) {
    return boot_default->save("", boot_default->context, problem);
  }
  return true;
}
