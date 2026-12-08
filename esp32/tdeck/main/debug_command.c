#include "debug_command.h"

#include <stdint.h>

#include "console.h"
#include "display.h"
#include "display_power.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_psram.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyboard.h"
#include "keymap.h"
#include "lcd.h"
#include "sdcard.h"
#include "sdkconfig.h"
#include "speaker.h"

static DebugCommandReader g_command_reader;

bool DebugCommandPoll(YLogger* logger, DebugCommand* command) {
  for (;;) {
    const int byte = ConsoleReadByte();
    if (byte < 0) {
      return false;
    }
    if (DebugCommandFeedByte(
            &g_command_reader, (uint8_t)byte, logger, command)) {
      return true;
    }
  }
}

static DebugKeyResult HandleDebugKey(
    void* context, const char* name, DebugKeyAction action) {
  (void)context;
  const KeymapTypingAction keymap_action =
      action == kDebugKeyPress     ? kKeymapPress
      : action == kDebugKeyRelease ? kKeymapRelease
                                   : kKeymapTap;
  switch (KeymapQueueTyping(name, keymap_action)) {
    case kKeymapQueued:
      return kDebugKeyQueued;
    case kKeymapUnknownKey:
      return kDebugKeyUnknown;
    case kKeymapQueueFull:
      return kDebugKeyQueueFull;
  }
  return kDebugKeyUnknown;
}

static void RunBacklight(YLogger* logger, const DebugCommand* command) {
  const char* display = DebugCommandArgument(command, "display");
  const char* keyboard = DebugCommandArgument(command, "keyboard");
  uint64_t display_level = 0;
  uint64_t keyboard_level = 0;
  if ((display == NULL && keyboard == NULL) ||
      (display != NULL &&
       (!YLogfmtParseUInt(display, &display_level) || display_level < 1 ||
        display_level > kLcdMaxBacklight)) ||
      (keyboard != NULL && (!YLogfmtParseUInt(keyboard, &keyboard_level) ||
                            keyboard_level > UINT8_MAX))) {
    DebugCommandReplyError(logger, command, "bad_level");
    return;
  }
  if (display != NULL) {
    DisplayPowerSetDisplayBacklight((uint8_t)display_level);
  }
  if (keyboard != NULL) {
    DisplayPowerSetKeyboardBacklight((uint8_t)keyboard_level);
  }
  DebugCommandReplyOk(logger, command);
}

void DebugCommandRunCommon(YLogger* logger, const DebugCommand* command) {
  if (DebugCommandIs(command, "ping")) {
    DebugCommandReplyOk(logger, command);
  } else if (DebugCommandIs(command, "key")) {
    DebugCommandRunKey(logger, command, HandleDebugKey, NULL);
  } else if (DebugCommandIs(command, "backlight")) {
    RunBacklight(logger, command);
  } else if (DebugCommandIs(command, "screenshot")) {
    if (!DisplaySendScreenshot(command->id)) {
      DebugCommandReplyError(logger, command, "busy");
    }
  } else {
    DebugCommandReplyError(logger, command, "unknown_command");
  }
}

void DebugCommandReportSystem(YLogger* logger, const DebugCommand* command) {
  DEBUG_COMMAND_REPLY_GROUP(
      logger, command, "system", Y_LOG_STRING("runtime", "yax86 tdeck"),
      Y_LOG_UINT("sys_clk_khz", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000),
      Y_LOG_STRING("idf", esp_get_idf_version()),
      Y_LOG_UINT("psram_bytes", esp_psram_get_size()),
      Y_LOG_UINT("internal_free", heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
      Y_LOG_UINT("stack_free", uxTaskGetStackHighWaterMark(NULL)));
}

void DebugCommandReportPeripherals(
    YLogger* logger, const DebugCommand* command,
    const BatteryReading* battery) {
  DEBUG_COMMAND_REPLY_GROUP(
      logger, command, "backlight",
      Y_LOG_UINT("display", DisplayPowerGetDisplayBacklight()),
      Y_LOG_UINT("display_max", kLcdMaxBacklight),
      Y_LOG_UINT("keyboard", DisplayPowerGetKeyboardBacklight()));
  const KeyboardStats keyboard = KeyboardGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      logger, command, "keyboard", Y_LOG_BOOL("raw_mode", keyboard.is_raw_mode),
      Y_LOG_UINT("scans", keyboard.num_scans),
      Y_LOG_UINT("read_errors", keyboard.num_read_errors),
      Y_LOG_UINT("ghost_holds", keyboard.num_ghost_holds),
      Y_LOG_UINT("events", keyboard.num_events),
      Y_LOG_UINT("dropped", keyboard.num_dropped),
      Y_LOG_UINT("backlight_sent", keyboard.backlight));
  const SpeakerStats speaker = SpeakerGetStats();
  DEBUG_COMMAND_REPLY_GROUP(
      logger, command, "speaker", Y_LOG_BOOL("ok", speaker.is_ok),
      Y_LOG_UINT("volume", SpeakerGetVolume()),
      Y_LOG_UINT("frequency_hz", speaker.frequency_hz),
      Y_LOG_UINT("output_hz", speaker.output_hz),
      Y_LOG_UINT("changes", speaker.num_changes));
  DEBUG_COMMAND_REPLY_GROUP(
      logger, command, "battery", Y_LOG_BOOL("ok", battery->is_ok),
      Y_LOG_UINT("millivolts", battery->millivolts),
      Y_LOG_BOOL("external", battery->is_external),
      Y_LOG_UINT("percent", battery->percent),
      Y_LOG_UINT("min_mv", BatteryGetRange().min_millivolts),
      Y_LOG_UINT("max_mv", BatteryGetRange().max_millivolts),
      Y_LOG_UINT("readings", BatteryGetRange().num_readings));
}

void DebugCommandReportSdcard(
    YLogger* logger, const DebugCommand* command, bool include_read_test) {
  const SdcardInfo sd = SdcardGetInfo();
  if (include_read_test) {
    DEBUG_COMMAND_REPLY_GROUP(
        logger, command, "sdcard",
        Y_LOG_STRING("state", SdcardStateName(sd.state)),
        Y_LOG_STRING("name", sd.name), Y_LOG_BOOL("sdhc", sd.is_sdhc),
        Y_LOG_UINT("sectors", sd.num_sectors),
        Y_LOG_UINT("clock_khz", sd.clock_khz),
        Y_LOG_BOOL("boot_signature", sd.has_boot_signature),
        Y_LOG_BOOL("fatfs", sd.is_fatfs_mounted),
        Y_LOG_UINT("root_entries", sd.num_root_entries),
        Y_LOG_UINT("test_bytes", kSdcardTestBytes),
        Y_LOG_UINT("test_read_us", sd.test_read_us),
        Y_LOG_UINT("test_frames_drawn", sd.test_frames_drawn));
    return;
  }
  DEBUG_COMMAND_REPLY_GROUP(
      logger, command, "sdcard",
      Y_LOG_STRING("state", SdcardStateName(sd.state)),
      Y_LOG_STRING("name", sd.name), Y_LOG_BOOL("sdhc", sd.is_sdhc),
      Y_LOG_UINT("sectors", sd.num_sectors),
      Y_LOG_UINT("clock_khz", sd.clock_khz),
      Y_LOG_BOOL("boot_signature", sd.has_boot_signature),
      Y_LOG_BOOL("fatfs", sd.is_fatfs_mounted),
      Y_LOG_UINT("root_entries", sd.num_root_entries));
}
