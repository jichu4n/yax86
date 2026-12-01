#include "system_clock_screen.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "box.h"
#include "display.h"
#include "hardware/clocks.h"
#include "list_box.h"
#include "pico/stdlib.h"
#include "runtime_log.h"
#include "status_bar.h"
#include "text.h"
#include "vm_config.h"

enum {
  kKHzPerMHz = 1000,
  kHzPerMHz = 1000 * 1000,
};

// Cast to uint32_t rather than comparing distinct enums (-Wenum-compare).
_Static_assert(
    (uint32_t)kNumSystemClocks <= (uint32_t)kListBoxRows,
    "system clock presets must fit in one list");

extern const Screen kSystemClockScreen;

static Settings* g_settings;
// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;

ScreenResult SystemClockScreenOpen(Settings* settings) {
  g_settings = settings;
  g_list_box.selected = settings->system_clock < kNumSystemClocks
                            ? (uint8_t)settings->system_clock
                            : (uint8_t)kSystemClockDefault;
  return ScreenOpen(&kSystemClockScreen);
}

// Save the system clock chosen, for the next power on, if it changed. Kept out
// of line, so that its message is on core 0's stack only while it runs.
static __noinline void ChooseSystemClock(void) {
  const SystemClock clock = (SystemClock)g_list_box.selected;
  if (clock == g_settings->system_clock) {
    return;
  }
  char problem[kVMProblemLength + 1];
  if (SettingsSaveSystemClock(g_settings, clock, problem)) {
    SYSTEM_INFO(
        "system_clock_saved",
        Y_LOG_UINT("mhz", SettingsSystemClockKHz(clock) / kKHzPerMHz));
    return;
  }
  char message[kTextColumns + 1];
  snprintf(
      message, sizeof(message), "Could not save system_clock_mhz: %.46s",
      problem);
  StatusBarSetProblem(message);
  SYSTEM_WARN("system_clock_not_saved", Y_LOG_STRING("problem", problem));
}

static ScreenResult OnKey(SouthbridgeKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumSystemClocks)) {
    case kListBoxActionSelect:
      ChooseSystemClock();
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void OnDraw(DisplayBox* box) {
  char running[kListBoxNarrowColumns];
  snprintf(
      running, sizeof(running), "Running: %luMHz",
      (unsigned long)(clock_get_hz(clk_sys) / kHzPerMHz));
  const char* const lines[] = {
      running,
#ifdef YAX86_PICOCALC_SYS_CLK_KHZ
      "Fixed at build time.",
#else
      "Takes effect on next start.",
#endif
  };
  BoxItem items[kNumSystemClocks];
  for (uint8_t i = 0; i < kNumSystemClocks; ++i) {
    items[i] = (BoxItem){SettingsSystemClockLabel((SystemClock)i), false};
  }
  ListBoxDrawItems(
      box, "System clock", lines, sizeof(lines) / sizeof(lines[0]), items,
      kNumSystemClocks, g_list_box.selected, true);
}

static const char* Hint(void) { return kListBoxHint; }

static const char* PageName(void) { return "system_clock"; }

const Screen kSystemClockScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
