#include "shared/vm/vm_ops.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "core/hdc.h"
#include "ff.h"
#include "shared/disk/harddisk.h"
#include "shared/vm/vm_config.h"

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
static void FolderOf(const VMEntry* vm, char folder[kVMConfigPathLength + 1]) {
  const char* slash = strrchr(vm->path, '/');
  if (slash == NULL) {
    folder[0] = '\0';
    return;
  }
  const size_t length = (size_t)(slash - vm->path);
  memcpy(folder, vm->path, length);
  folder[length] = '\0';
}

static bool IsTaken(const VMEntry* vm, char problem[kVMProblemLength + 1]) {
  char folder[kVMConfigPathLength + 1];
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
  char path[kVMConfigPathLength + 1];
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
    if (length >= kVMConfigPathLength) {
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

// Scratch storage kept off the stack, since ConfigFileUpdate() runs under
// these functions. The operations are not reentrant, so config (used by
// Describe/Rename/Clone) and blank_paths (used by Create/Edit) share storage,
// as do the pair of folder paths.
static union {
  VMConfig config;
  char blank_paths[kNumVMDrives][kFSMaxPath + 1];
} g_scratch;
static char g_path_a[kVMConfigPathLength + 1];
static char g_path_b[kVMConfigPathLength + 1];
static const char* g_paths[kNumVMDrives];

// Write again the drives of vm that name a file in from, to name it in to. A
// VM that does not read has what was read of it written again, and nothing
// else; one with nothing in from is not written.
static bool Retarget(
    const VMEntry* vm, const char* from, const char* to,
    VMConfigOnIgnored on_ignored, void* ignored_context,
    char problem[kVMProblemLength + 1]) {
  char ignored[kVMProblemLength + 1];
  VMConfigRead(vm, &g_scratch.config, on_ignored, ignored_context, ignored);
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
    if (!VMConfigSaveDrive(&g_scratch.config, drive, rebased, problem)) {
      return false;
    }
  }
  return true;
}

// A look through a VM's folder for VMOpsDescribe().
static bool CountFile(const FILINFO* info, void* context) {
  VMOpsContents* contents = context;
  if (strcasecmp(info->fname, kConfigFile) == 0) {
    return true;
  }
  if (contents->num_files < kVMOpsNumNamed) {
    FSShortenName(
        info->fname, contents->files[contents->num_files],
        kVMOpsFileNameLength);
  }
  if (contents->num_files < UINT8_MAX) {
    ++contents->num_files;
  }
  return true;
}

void VMOpsDescribe(
    const VMList* list, const VMEntry* vm, VMConfigOnIgnored on_ignored,
    void* ignored_context, VMOpsContents* contents) {
  contents->num_files = 0;
  contents->num_users = 0;
  char folder[kVMConfigPathLength + 1];
  FolderOf(vm, folder);
  FSListFolder(folder, CountFile, contents);
  for (uint8_t i = 0; i < list->num_vms; ++i) {
    const VMEntry* other = &list->vms[i];
    if (strcasecmp(other->name, vm->name) == 0) {
      continue;
    }
    char ignored[kVMProblemLength + 1];
    VMConfigRead(
        other, &g_scratch.config, on_ignored, ignored_context, ignored);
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

VMOpsResult VMOpsRename(
    const VMList* list, const VMOpsBootDefault* boot_default, const VMEntry* vm,
    const char* name, VMConfigOnIgnored on_ignored, void* ignored_context,
    VMEntry* renamed, char problem[kVMProblemLength + 1]) {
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
            g_path_b, on_ignored, ignored_context, problem)) {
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
    char name[16];
    snprintf(name, sizeof(name), "%s_%c.img", kBlankStems[drive], n);
    if (FSJoin(folder, name, path) && !FSExists(path)) {
      return true;
    }
  }
  return false;
}

static uint64_t RoundUpToCluster(uint64_t bytes, uint32_t cluster_size) {
  if (cluster_size == 0) {
    return bytes;
  }
  return ((bytes + cluster_size - 1) / cluster_size) * cluster_size;
}

static void FormatNotEnoughSpace(
    uint64_t free_bytes, uint64_t needed_bytes,
    char problem[kVMProblemLength + 1]) {
  if (needed_bytes >= kHardDiskBytesPerMB) {
    const uint64_t free_mb = free_bytes / kHardDiskBytesPerMB;
    const uint64_t need_mb =
        (needed_bytes + kHardDiskBytesPerMB - 1) / kHardDiskBytesPerMB;
    const unsigned free_clamped =
        free_mb > UINT32_MAX ? UINT32_MAX : (unsigned)free_mb;
    const unsigned need_clamped =
        need_mb > UINT32_MAX ? UINT32_MAX : (unsigned)need_mb;
    snprintf(
        problem, kVMProblemLength + 1,
        "Not enough space (%uMB free, need %uMB)", free_clamped, need_clamped);
  } else {
    const unsigned free_kb = (unsigned)(free_bytes / 1024);
    const unsigned need_kb = (unsigned)((needed_bytes + 1023) / 1024);
    snprintf(
        problem, kVMProblemLength + 1,
        "Not enough space (%uKB free, need %uKB)", free_kb, need_kb);
  }
}

// Work out what vm's drives are to hold, in g_paths, refusing one image in
// two drives, a blank disk with no free name, or blank disks larger than the
// card's free space.
static VMOpsResult PlanDrives(
    const VMEntry* vm, const char* folder, const VMOpsDrives* drives,
    uint8_t extra_clusters, FSTransfer* transfer,
    char problem[kVMProblemLength + 1]) {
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
      return kVMOpsRefused;
    }
    g_paths[drive] = g_scratch.blank_paths[drive];
    transfer->total += blank_size;
  }
  for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
    for (uint8_t earlier = 0; earlier < drive; ++earlier) {
      if (g_paths[drive] != NULL && g_paths[earlier] != NULL &&
          g_paths[drive][0] != '\0' &&
          FSIsSamePath(g_paths[drive], g_paths[earlier])) {
        enum {
          // Room inside "%s is in both %s and %s" within kVMProblemLength.
          kDuplicateNameWidth = 32,
        };
        char name[kDuplicateNameWidth + 1];
        DiskImageName(g_paths[drive], name, kDuplicateNameWidth);
        snprintf(
            problem, kVMProblemLength + 1, "%s is in both %s and %s", name,
            kVMDriveLabels[earlier], kVMDriveLabels[drive]);
        return kVMOpsRefused;
      }
    }
  }
  if (transfer->total > 0) {
    uint64_t free_bytes = 0;
    uint32_t cluster_size = 0;
    const FRESULT free_result = FSFreeSpace(&free_bytes, &cluster_size);
    if (free_result != FR_OK) {
      Describe("check free space for", vm, free_result, problem);
      return kVMOpsFailed;
    }
    uint64_t needed_bytes = (uint64_t)extra_clusters * cluster_size;
    for (uint8_t drive = 0; drive < kNumVMDrives; ++drive) {
      if (drives->paths[drive] != NULL && drives->blank_sizes[drive] != 0) {
        needed_bytes +=
            RoundUpToCluster(drives->blank_sizes[drive], cluster_size);
      }
    }
    if (needed_bytes > free_bytes) {
      FormatNotEnoughSpace(free_bytes, needed_bytes, problem);
      return kVMOpsRefused;
    }
  }
  return kVMOpsDone;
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
    if (drives->paths[written] == NULL || blank_size == 0) {
      continue;
    }
    if (written >= kVMDriveHD1) {
      YHDCDriveGeometry geometry;
      const uint32_t zero_bytes = YHDCGeometryForSize(blank_size, &geometry)
                                      ? YHDCGeometryCylinderSize(&geometry)
                                      : blank_size;
      result = FSAllocateBlankFile(
          g_scratch.blank_paths[written], blank_size, zero_bytes, transfer);
    } else {
      result =
          FSWriteZeros(g_scratch.blank_paths[written], blank_size, transfer);
    }
  }
  if (result != FR_OK) {
    Describe("make the disks of", vm, result, problem);
  } else if (
      VMConfigSave(vm, g_paths, drives->floppy_types, machine, problem)) {
    return true;
  }
  for (uint8_t drive = 0; drive < written; ++drive) {
    if (drives->paths[drive] != NULL && drives->blank_sizes[drive] != 0) {
      f_unlink(g_scratch.blank_paths[drive]);
    }
  }
  return false;
}

VMOpsResult VMOpsCreate(
    const char* name, const VMOpsDrives* drives, const VMMachine* machine,
    FSTransfer* transfer, VMEntry* created,
    char problem[kVMProblemLength + 1]) {
  if (!TakeName(name, created, problem) || IsTaken(created, problem)) {
    return kVMOpsRefused;
  }
  FolderOf(created, g_path_a);
  const VMOpsResult planned =
      PlanDrives(created, g_path_a, drives, 2, transfer, problem);
  if (planned != kVMOpsDone) {
    return planned;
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

VMOpsResult VMOpsEdit(
    const VMEntry* vm, const VMOpsDrives* drives, const VMMachine* machine,
    FSTransfer* transfer, char problem[kVMProblemLength + 1]) {
  FolderOf(vm, g_path_a);
  const VMOpsResult planned =
      PlanDrives(vm, g_path_a, drives, 1, transfer, problem);
  if (planned != kVMOpsDone) {
    return planned;
  }
  return WriteConfig(vm, drives, machine, transfer, problem) ? kVMOpsDone
                                                             : kVMOpsFailed;
}

VMOpsResult VMOpsClone(
    const VMEntry* vm, const char* name, FSTransfer* transfer,
    VMConfigOnIgnored on_ignored, void* ignored_context, VMEntry* copy,
    char problem[kVMProblemLength + 1]) {
  if (!TakeName(name, copy, problem) || IsTaken(copy, problem)) {
    return kVMOpsRefused;
  }
  FolderOf(vm, g_path_a);
  FolderOf(copy, g_path_b);
  transfer->done = 0;
  transfer->total = FSFolderSize(g_path_a);
  uint64_t free_bytes = 0;
  uint32_t cluster_size = 0;
  const FRESULT free_result = FSFreeSpace(&free_bytes, &cluster_size);
  if (free_result != FR_OK) {
    Describe("check free space for", vm, free_result, problem);
    return kVMOpsFailed;
  }
  const uint64_t needed_bytes = FSFolderAllocatedSize(g_path_a, cluster_size);
  if (needed_bytes > free_bytes) {
    FormatNotEnoughSpace(free_bytes, needed_bytes, problem);
    return kVMOpsRefused;
  }
  if (transfer->progress != NULL) {
    transfer->progress(0, transfer->total);
  }
  const FRESULT result = FSCopyFolder(g_path_a, g_path_b, transfer);
  if (result != FR_OK) {
    Describe("copy", vm, result, problem);
    return kVMOpsFailed;
  }
  return Retarget(
             copy, g_path_a, g_path_b, on_ignored, ignored_context, problem)
             ? kVMOpsDone
             : kVMOpsFailed;
}

bool VMOpsDelete(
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
