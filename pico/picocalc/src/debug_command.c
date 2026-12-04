#include "debug_command.h"

#include <stddef.h>

#include "display.h"
#include "hardware/clocks.h"
#include "pico/stdio.h"
#include "pico/stdlib.h"
#include "psram.h"
#include "sdcard.h"
#include "southbridge.h"
#include "speaker.h"
#include "stack_usage.h"
#include "typing.h"
#include "usb_storage.h"

enum {
  // The most bytes taken in one call, so that a host sending a lot at once
  // cannot hold a batch up for long.
  kMaxBytesPerPoll = 64,
};

// What initializing the system found, main.c's.
static const InitStatus* g_init_status;
static DebugCommandReader g_reader;

bool DebugCommandPoll(DebugCommand* command) {
  for (uint8_t i = 0; i < kMaxBytesPerPoll; ++i) {
    const int c = getchar_timeout_us(0);
    if (c < 0) {
      return false;
    }
    if (DebugCommandFeedByte(
            &g_reader, (uint8_t)c, &g_runtime_logger, command)) {
      return true;
    }
  }
  return false;
}

void DebugCommandInit(const InitStatus* init_status) {
  g_init_status = init_status;
}

// The system's groups, in two parts, neither inlined into the other: each
// group's fields take stack until the function they are in returns, and a
// report whole is among the deepest calls on core 0's stack. See
// StackUsagePaint().
//
// What the system is, how initializing it went, and its stacks.
static __noinline void ReportSystem(const DebugCommand* command) {
  char version[16];
  InitFormatKeyboardVersion(g_init_status, version, sizeof(version));
  // Kept under Y_LOG_MAX_LINE_LENGTH (256 bytes): a reverted boot is never on
  // trial, so clock_revert and reverted_from_khz replace clock_trial when set.
  if (g_init_status->clock_revert != kClockRevertNone) {
    DEBUG_COMMAND_REPLY_GROUP(
        &g_runtime_logger, command, "system",
        Y_LOG_STRING("runtime", "yax86 picocalc"),
        Y_LOG_UINT("sys_clk_khz", clock_get_hz(clk_sys) / KHZ),
        Y_LOG_STRING("overclock", InitOverclockName(g_init_status->overclock)),
        Y_LOG_STRING(
            "clock_revert", InitClockRevertName(g_init_status->clock_revert)),
        Y_LOG_UINT("reverted_from_khz", g_init_status->reverted_from_khz),
        Y_LOG_UINT("lcd_spi_hz", g_init_status->lcd_spi_hz),
        Y_LOG_UINT("sd_clock_hz", SdcardGetClockHz()),
        Y_LOG_UINT("sd_blocks", SdcardGetNumBlocks()),
        Y_LOG_STRING("keyboard_fw", version));
  } else {
    DEBUG_COMMAND_REPLY_GROUP(
        &g_runtime_logger, command, "system",
        Y_LOG_STRING("runtime", "yax86 picocalc"),
        Y_LOG_UINT("sys_clk_khz", clock_get_hz(clk_sys) / KHZ),
        Y_LOG_STRING("overclock", InitOverclockName(g_init_status->overclock)),
        Y_LOG_BOOL("clock_trial", g_init_status->is_clock_on_trial),
        Y_LOG_UINT("lcd_spi_hz", g_init_status->lcd_spi_hz),
        Y_LOG_UINT("sd_clock_hz", SdcardGetClockHz()),
        Y_LOG_UINT("sd_blocks", SdcardGetNumBlocks()),
        Y_LOG_STRING("keyboard_fw", version));
  }
  const PsramStats psram = PsramGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "psram",
      Y_LOG_STRING("state", PsramStateName(psram.state)),
      Y_LOG_UINT("serial_hz", psram.serial_hz), Y_LOG_HEX8("kgd", psram.kgd),
      Y_LOG_UINT("read_512_us", psram.read_512_us),
      Y_LOG_UINT("write_512_us", psram.write_512_us),
      Y_LOG_UINT("bytes_read", psram.bytes_read),
      Y_LOG_UINT("bytes_written", psram.bytes_written),
      Y_LOG_UINT("timeouts", psram.num_timeouts));
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "stack", Y_LOG_UINT("size", StackUsageSize()),
      Y_LOG_UINT("core0_used", StackUsageCore0()),
      Y_LOG_UINT("core1_used", StackUsageCore1()));
}

// What has been done with USB storage, the keyboard and the speaker.
static __noinline void ReportDevices(const DebugCommand* command) {
  const UsbStorageStats usb = UsbStorageGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "usb",
      Y_LOG_BOOL("exporting", usb.is_exporting),
      Y_LOG_STRING("image", usb.image_path != NULL ? usb.image_path : ""),
      Y_LOG_BOOL("connected", usb.is_connected),
      Y_LOG_BOOL("host_seen", usb.was_seen),
      Y_LOG_BOOL("ejected", usb.was_ejected),
      Y_LOG_UINT("blocks_read", usb.num_blocks_read),
      Y_LOG_UINT("blocks_written", usb.num_blocks_written),
      Y_LOG_UINT("read_us", usb.read_us), Y_LOG_UINT("write_us", usb.write_us),
      Y_LOG_UINT("errors", usb.num_errors));
  const SouthbridgePollStats keyboard = SouthbridgeGetPollStats();
  const SouthbridgeBacklights backlights = SouthbridgeGetBacklights();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "keyboard",
      Y_LOG_UINT("reads", keyboard.num_reads),
      Y_LOG_UINT("keys", keyboard.num_keys),
      Y_LOG_UINT("stale_keys", keyboard.num_stale_keys),
      Y_LOG_UINT("aborts", keyboard.num_aborts),
      Y_LOG_UINT("timeouts", keyboard.num_timeouts),
      Y_LOG_UINT("display_backlight", backlights.display),
      Y_LOG_UINT("keyboard_backlight", backlights.keyboard));
  const SpeakerStats speaker = SpeakerGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      &g_runtime_logger, command, "speaker",
      Y_LOG_UINT("frequency_hz", speaker.frequency_hz),
      Y_LOG_UINT("output_hz", speaker.output_hz),
      Y_LOG_UINT("changes", speaker.num_changes));
}

void DebugCommandReportSystem(const DebugCommand* command) {
  ReportSystem(command);
  ReportDevices(command);
}

static DebugKeyResult HandleDebugKey(
    void* context, const char* name, DebugKeyAction action) {
  (void)context;
  uint8_t code = 0;
  if (!TypingFindKey(name, &code)) {
    return kDebugKeyUnknown;
  }
  const TypingAction typing_action = action == kDebugKeyPress ? kTypingPress
                                     : action == kDebugKeyRelease
                                         ? kTypingRelease
                                         : kTypingTap;
  return TypingQueueKey(code, typing_action) ? kDebugKeyQueued
                                             : kDebugKeyQueueFull;
}

void DebugCommandRunCommon(const DebugCommand* command) {
  if (DebugCommandIs(command, "ping")) {
    DebugCommandReplyOk(&g_runtime_logger, command);
  } else if (DebugCommandIs(command, "screenshot")) {
    // Core 1 owns the panel, so it reads it back and sends the reply.
    if (!DisplaySendScreenshot(command->id)) {
      DebugCommandReplyError(&g_runtime_logger, command, "busy");
    }
  } else if (DebugCommandIs(command, "key")) {
    DebugCommandRunKey(&g_runtime_logger, command, HandleDebugKey, NULL);
  } else {
    DebugCommandReplyError(&g_runtime_logger, command, "unknown_command");
  }
}
