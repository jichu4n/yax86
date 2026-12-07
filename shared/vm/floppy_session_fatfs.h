// Shared in-VM floppy drive session operations: inserting or ejecting a floppy
// disk image, refusing an image already open in the other drive, posting a
// brief status message, logging the outcome, and saving what the drive now
// holds to the VM's vm.cfg.
#ifndef YAX86_SHARED_VM_FLOPPY_SESSION_FATFS_H
#define YAX86_SHARED_VM_FLOPPY_SESSION_FATFS_H

#include "core/fdc.h"
#include "core/util.h"
#include "shared/disk/floppy_fatfs.h"
#include "shared/vm/vm_config.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

typedef struct FloppySession {
  // The machine's two floppy drives and floppy disk controller.
  FloppyDrives* drives;
  YFDCState* fdc;
  // The running VM's configuration, updated in memory and saved to vm.cfg when
  // a drive changes; NULL when running the built-in floppy without a VM.
  VMConfig* vm;
  // Passed to every callback below.
  void* context;
  // Return the SD card's mount status before touching FatFs (e.g. mounting
  // lazily on PicoCalc or waiting for any startup read test on T-Deck). NULL
  // means the volume is already mounted (kDiskImageOpen).
  DiskImageStatus (*card_status)(void* context);
  // Show a short user-facing status message (e.g. on the status row). Optional.
  void (*post_message)(void* context, const char* message);
  // Optional logger and log modules for disk events ("inserted",
  // "insert_failed", "ejected") and vm.cfg save events ("drive_saved",
  // "drive_not_saved"). Either module may be NULL to skip that category of
  // logs; both are skipped if logger is NULL.
  YLogger* logger;
  const YLogModule* disk_log_module;
  const YLogModule* system_log_module;
} FloppySession;

// Take the disk out of drive, announce it, log it, and save the empty drive to
// vm.cfg when running a VM.
void FloppySessionEject(FloppySession* session, FloppyDrive drive);

// Put the image at path, a path from the card's root, in drive, announce
// whether it went in, log the outcome, and save what the drive now holds to
// vm.cfg when running a VM. An image already in the other drive stays there:
// two drives writing one image would each overwrite the other's sectors.
void FloppySessionInsert(
    FloppySession* session, FloppyDrive drive, const char* path);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_VM_FLOPPY_SESSION_FATFS_H
