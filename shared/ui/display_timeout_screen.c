#include "shared/ui/display_timeout_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

typedef struct TimeoutPreset {
  const char* label;
  uint16_t seconds;
} TimeoutPreset;

static const TimeoutPreset kPresets[] = {
    {"30 seconds", 30}, {"1 minute", 60},    {"2 minutes", 120},
    {"5 minutes", 300}, {"10 minutes", 600}, {"30 minutes", 1800},
    {"Never", 0},
};

enum {
  kNumPresets = sizeof(kPresets) / sizeof(kPresets[0]),
};

extern const Screen kDisplayTimeoutScreen;

static uint16_t* g_chosen;
static const char* g_hint;
static ListBox g_list_box;

// Index of the preset matching seconds, or the closest non-zero preset for a
// hand-edited value in yax86.cfg.
static uint8_t PresetForSeconds(uint16_t seconds) {
  if (seconds == 0) {
    return kNumPresets - 1;
  }
  uint8_t best = 0;
  uint32_t best_distance = UINT32_MAX;
  for (uint8_t i = 0; i < kNumPresets; ++i) {
    if (kPresets[i].seconds == 0) {
      continue;
    }
    const uint32_t distance = kPresets[i].seconds > seconds
                                  ? (uint32_t)(kPresets[i].seconds - seconds)
                                  : (uint32_t)(seconds - kPresets[i].seconds);
    if (distance < best_distance) {
      best_distance = distance;
      best = i;
    }
  }
  return best;
}

ScreenResult DisplayTimeoutScreenOpen(
    const DisplayTimeoutScreenConfig* config) {
  g_chosen = config->chosen;
  g_hint = config->hint != NULL ? config->hint : kListBoxHint;
  g_list_box.selected = PresetForSeconds(*g_chosen);
  return ScreenOpen(&kDisplayTimeoutScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumPresets)) {
    case kListBoxActionSelect:
      *g_chosen = kPresets[g_list_box.selected].seconds;
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void OnDraw(Box* box) {
  BoxItem items[kNumPresets];
  for (uint8_t i = 0; i < kNumPresets; ++i) {
    items[i] = (BoxItem){kPresets[i].label, false};
  }
  ListBoxDrawItems(
      box, "Display timeout", NULL, 0, items, kNumPresets, g_list_box.selected,
      true);
}

static const char* Hint(void) { return g_hint; }

static const char* PageName(void) { return "display_timeout"; }

const Screen kDisplayTimeoutScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = NULL,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
