#include "settings_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "display.h"
#include "font_screen.h"
#include "pico/stdlib.h"
#include "runtime_log.h"
#include "shared/ui/boot_delay_screen.h"
#include "shared/ui/box.h"
#include "shared/ui/display_timeout_screen.h"
#include "shared/ui/list_box.h"
#include "status_bar.h"
#include "system_clock_screen.h"
#include "text.h"
#include "vm_config.h"

typedef enum SettingsItem {
  kSettingsItemSystemClock = 0,
  kSettingsItemFont,
  kSettingsItemDisplayTimeout,
  kSettingsItemBootDelay,
  kNumSettingsItems,
} SettingsItem;

static const BoxItem kSettingsItems[kNumSettingsItems] = {
    [kSettingsItemSystemClock] = {"System clock", true},
    [kSettingsItemFont] = {"Font", true},
    [kSettingsItemDisplayTimeout] = {"Display timeout", true},
    [kSettingsItemBootDelay] = {"Boot delay", true},
};

extern const Screen kSettingsScreen;

static Settings* g_settings;
// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;
static uint16_t g_timeout_choice;
static bool g_is_choosing_timeout;
static uint8_t g_boot_delay_choice;
static bool g_is_choosing_boot_delay;

ScreenResult SettingsScreenOpen(Settings* settings) {
  g_settings = settings;
  g_list_box.selected = 0;
  g_is_choosing_timeout = false;
  g_is_choosing_boot_delay = false;
  return ScreenOpen(&kSettingsScreen);
}

// Save the display timeout chosen if it changed. Kept out of line so its
// message is on core 0's stack only while it runs.
static __noinline void SaveDisplayTimeout(uint16_t seconds) {
  if (seconds == g_settings->display_timeout) {
    return;
  }
  char problem[kVMProblemLength + 1];
  if (SettingsSaveDisplayTimeout(g_settings, seconds, problem)) {
    SYSTEM_INFO("display_timeout_saved", Y_LOG_UINT("seconds", seconds));
    return;
  }
  char message[kTextColumns + 1];
  snprintf(
      message, sizeof(message), "Could not save display_timeout: %.48s",
      problem);
  StatusBarSetProblem(message);
  SYSTEM_WARN("display_timeout_not_saved", Y_LOG_STRING("problem", problem));
}

// Save the boot delay chosen if it changed. Kept out of line so its message is
// on core 0's stack only while it runs.
static __noinline void SaveBootDelay(uint8_t boot_delay) {
  if (boot_delay == g_settings->boot_delay) {
    return;
  }
  char problem[kVMProblemLength + 1];
  if (SettingsSaveBootDelay(g_settings, boot_delay, problem)) {
    SYSTEM_INFO(
        "boot_delay_saved", boot_delay == kSettingsBootDelayNever
                                ? Y_LOG_STRING("value", "never")
                                : Y_LOG_UINT("value", boot_delay));
    return;
  }
  char message[kTextColumns + 1];
  snprintf(
      message, sizeof(message), "Could not save boot_delay: %.50s", problem);
  StatusBarSetProblem(message);
  SYSTEM_WARN("boot_delay_not_saved", Y_LOG_STRING("problem", problem));
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumSettingsItems)) {
    case kListBoxActionSelect:
      switch ((SettingsItem)g_list_box.selected) {
        case kSettingsItemFont:
          return FontScreenOpen(g_settings);
        case kSettingsItemDisplayTimeout:
          g_timeout_choice = g_settings->display_timeout;
          g_is_choosing_timeout = true;
          return DisplayTimeoutScreenOpen(&(DisplayTimeoutScreenConfig){
              .chosen = &g_timeout_choice,
              .hint = NULL,
          });
        case kSettingsItemBootDelay:
          g_boot_delay_choice = g_settings->boot_delay;
          g_is_choosing_boot_delay = true;
          return BootDelayScreenOpen(&(BootDelayScreenConfig){
              .chosen = &g_boot_delay_choice,
              .hint = NULL,
          });
        case kSettingsItemSystemClock:
        default:
          return SystemClockScreenOpen(g_settings);
      }
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult OnResume(void) {
  if (g_is_choosing_timeout) {
    g_is_choosing_timeout = false;
    SaveDisplayTimeout(g_timeout_choice);
  }
  if (g_is_choosing_boot_delay) {
    g_is_choosing_boot_delay = false;
    SaveBootDelay(g_boot_delay_choice);
  }
  return ScreenStays();
}

static void OnDraw(DisplayBox* box) {
  ListBoxDrawItems(
      box, "Settings", NULL, 0, kSettingsItems, kNumSettingsItems,
      g_list_box.selected, true);
}

static const char* Hint(void) { return kListBoxHint; }

static const char* PageName(void) { return "settings"; }

const Screen kSettingsScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
