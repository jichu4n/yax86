#include "emulator_session.h"

#include <stddef.h>
#include <stdio.h>

#include "disk_image.h"
#include "display.h"
#include "emulator_status_bar.h"
#include "runtime_log.h"
#include "shared/vm/floppy_session_fatfs.h"

static DiskImageStatus CardStatus(Y_UNUSED void* context) {
  return DiskImageMountCard();
}

static void PostMessage(Y_UNUSED void* context, const char* message) {
  EmulatorStatusBarPostMessage(message);
}

static FloppySession MakeFloppySession(EmulatorSession* session) {
  return (FloppySession){
      .drives = FloppyGetDrives(),
      .fdc = session->fdc,
      .vm = session->config,
      .context = NULL,
      .card_status = CardStatus,
      .post_message = PostMessage,
      .logger = &g_runtime_logger,
      .disk_log_module = &kDiskLogModule,
      .system_log_module = &kSystemLogModule,
  };
}

uint8_t EmulatorSessionNumFloppyDrives(const EmulatorSession* session) {
  return session->config != NULL && !session->config->is_present[kVMDriveFD2]
             ? 1
             : kNumFloppyDrives;
}

bool EmulatorSessionCanPowerOff(const EmulatorSession* session) {
  return session->config != NULL;
}

VMSpeed EmulatorSessionSpeed(const EmulatorSession* session) {
  return session->speed != NULL ? *session->speed : kVMSpeed1x;
}

void EmulatorSessionSetSpeed(EmulatorSession* session, VMSpeed speed) {
  if (session->set_speed != NULL) {
    session->set_speed(speed);
  }
  char message[kTextColumns + 1];
  snprintf(
      message, sizeof(message), "Speed set to %s", VMConfigSpeedLabel(speed));
  EmulatorStatusBarPostMessage(message);
  SYSTEM_INFO("speed_changed", Y_LOG_STRING("speed", VMConfigSpeedName(speed)));
}

void EmulatorSessionEjectFloppy(EmulatorSession* session, FloppyDrive drive) {
  FloppySession floppy = MakeFloppySession(session);
  FloppySessionEject(&floppy, drive);
}

void EmulatorSessionInsertFloppy(
    EmulatorSession* session, FloppyDrive drive, const char* path) {
  FloppySession floppy = MakeFloppySession(session);
  FloppySessionInsert(&floppy, drive, path);
}
