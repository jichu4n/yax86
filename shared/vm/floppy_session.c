#include "shared/vm/floppy_session.h"

#include <stddef.h>
#include <stdio.h>

#include "shared/fs/fs_path.h"
#include "shared/vm/vm_config.h"

enum {
  // Fits on an 80-column status row with a terminating NUL byte.
  kMessageBufferSize = 81,
  // Display width for image names in status-row messages.
  kSessionNameWidth = 36,
};

#define SESSION_LOG(session, module, level, ...)                \
  do {                                                          \
    if ((session)->logger != NULL && (module) != NULL) {        \
      Y_LOG((session)->logger, (module), (level), __VA_ARGS__); \
    }                                                           \
  } while (0)

// Each floppy drive's name in the logs.
static const char* const kDriveLogNames[kNumFloppyDrives] = {
    [kFloppyDriveA] = "fd1",
    [kFloppyDriveB] = "fd2",
};

static DiskImageStatus GetCardStatus(const FloppySession* session) {
  return session->card_status != NULL ? session->card_status(session->context)
                                      : kDiskImageOpen;
}

static void PostMessage(const FloppySession* session, const char* message) {
  if (session->post_message != NULL) {
    session->post_message(session->context, message);
  }
}

// Save what a floppy drive now holds to the VM's vm.cfg, so that the next
// start has it. Without a VM there is nothing to save to.
static void SaveFloppy(
    FloppySession* session, FloppyDrive drive, DiskImageStatus card_status) {
  if (session->vm == NULL) {
    return;
  }
  const DiskImage* image = FloppyDrivesGetImage(session->drives, drive);
  const char* path = image->status == kDiskImageOpen ? image->path : "";
  char problem[kVMProblemLength + 1];
  bool is_saved = false;
  if (card_status != kDiskImageOpen) {
    snprintf(
        problem, sizeof(problem), "%s", DiskImageDescribeStatus(card_status));
  } else {
    is_saved =
        VMConfigSaveDrive(session->vm, kVMDriveFD1 + drive, path, problem);
  }
  if (!is_saved) {
    char message[kMessageBufferSize];
    snprintf(
        message, sizeof(message), "Could not save %s: %.45s",
        kVMDriveLabels[drive], problem);
    PostMessage(session, message);
    SESSION_LOG(
        session, session->system_log_module, Y_LOG_LEVEL_WARN,
        "drive_not_saved", Y_LOG_STRING("drive", kDriveLogNames[drive]),
        Y_LOG_STRING("problem", problem));
    return;
  }
  FSCopyPath(path, session->vm->drives[kVMDriveFD1 + drive]);
  SESSION_LOG(
      session, session->system_log_module, Y_LOG_LEVEL_INFO, "drive_saved",
      Y_LOG_STRING("drive", kDriveLogNames[drive]), Y_LOG_STRING("path", path));
}

void FloppySessionEject(FloppySession* session, FloppyDrive drive) {
  const DiskImageStatus card_status = GetCardStatus(session);
  FloppyDrivesEject(session->drives, session->fdc, drive);
  char message[kMessageBufferSize];
  snprintf(
      message, sizeof(message), "Ejected the disk from %s",
      kVMDriveLabels[drive]);
  PostMessage(session, message);
  SESSION_LOG(
      session, session->disk_log_module, Y_LOG_LEVEL_INFO, "ejected",
      Y_LOG_STRING("drive", kDriveLogNames[drive]));
  SaveFloppy(session, drive, card_status);
}

void FloppySessionInsert(
    FloppySession* session, FloppyDrive drive, const char* path) {
  const DiskImageStatus card_status = GetCardStatus(session);
  char name[kSessionNameWidth + 1];
  DiskImageName(path, name, kSessionNameWidth);
  char message[kMessageBufferSize];
  const FloppyDrive holding = FloppyDrivesDriveHolding(session->drives, path);
  if (holding != kNumFloppyDrives) {
    snprintf(
        message, sizeof(message), "%s is already in %s", name,
        kVMDriveLabels[holding]);
    PostMessage(session, message);
    SESSION_LOG(
        session, session->disk_log_module, Y_LOG_LEVEL_WARN, "insert_failed",
        Y_LOG_STRING("drive", kDriveLogNames[drive]),
        Y_LOG_STRING("path", path), Y_LOG_STRING("error", "in_other_drive"));
    return;
  }
  const DiskImageStatus status = FloppyDrivesInsertImage(
      session->drives, session->fdc, drive, path, card_status);
  if (status == kDiskImageOpen) {
    snprintf(
        message, sizeof(message), "Inserted %s in %s", name,
        kVMDriveLabels[drive]);
    SESSION_LOG(
        session, session->disk_log_module, Y_LOG_LEVEL_INFO, "inserted",
        Y_LOG_STRING("drive", kDriveLogNames[drive]),
        Y_LOG_STRING("path", path));
  } else {
    snprintf(
        message, sizeof(message), "Could not insert %s: %s", name,
        DiskImageDescribeStatus(status));
    SESSION_LOG(
        session, session->disk_log_module, Y_LOG_LEVEL_WARN, "insert_failed",
        Y_LOG_STRING("drive", kDriveLogNames[drive]),
        Y_LOG_STRING("path", path),
        Y_LOG_STRING("error", DiskImageDescribeStatus(status)));
  }
  PostMessage(session, message);
  // The drive is empty after an insert that failed.
  SaveFloppy(session, drive, card_status);
}
