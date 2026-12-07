#include "shared/ui/boot_delay_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

typedef struct BootDelayPreset {
  const char* label;
  // Seconds to count down (at most 60), or kBootDelayNever.
  uint8_t boot_delay;
} BootDelayPreset;

static const BootDelayPreset kPresets[] = {
    {"Start at once", 0}, {"1 second", 1},
    {"3 seconds", 3},     {"5 seconds", 5},
    {"10 seconds", 10},   {"30 seconds", 30},
    {"1 minute", 60},     {"Never", kBootDelayNever},
};

enum {
  kNumPresets = sizeof(kPresets) / sizeof(kPresets[0]),
};

extern const Screen kBootDelayScreen;

static uint8_t* g_chosen;
static const char* g_hint;
static ListBox g_list_box;

// Index of the preset matching boot_delay, or the closest numbered preset for
// a hand-edited value in yax86.cfg.
static uint8_t PresetForBootDelay(uint8_t boot_delay) {
  if (boot_delay == kBootDelayNever) {
    return kNumPresets - 1;
  }
  uint8_t best = 0;
  uint32_t best_distance = UINT32_MAX;
  for (uint8_t i = 0; i < kNumPresets; ++i) {
    if (kPresets[i].boot_delay == kBootDelayNever) {
      continue;
    }
    const uint32_t distance =
        kPresets[i].boot_delay > boot_delay
            ? (uint32_t)(kPresets[i].boot_delay - boot_delay)
            : (uint32_t)(boot_delay - kPresets[i].boot_delay);
    if (distance < best_distance) {
      best_distance = distance;
      best = i;
    }
  }
  return best;
}

ScreenResult BootDelayScreenOpen(const BootDelayScreenConfig* config) {
  g_chosen = config->chosen;
  g_hint = config->hint != NULL ? config->hint : kListBoxHint;
  g_list_box.selected = PresetForBootDelay(*g_chosen);
  return ScreenOpen(&kBootDelayScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumPresets)) {
    case kListBoxActionSelect:
      *g_chosen = kPresets[g_list_box.selected].boot_delay;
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
      box, "Boot delay", NULL, 0, items, kNumPresets, g_list_box.selected,
      true);
}

static const char* Hint(void) { return g_hint; }

static const char* PageName(void) { return "boot_delay"; }

const Screen kBootDelayScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = NULL,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
