#include "shared/ui/vm_speed_screen.h"

#include <stddef.h>
#include <stdint.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

// Listed in menu order: 4.77MHz first, the default, then Max.
static const VMSpeed kSpeeds[kNumVMSpeeds] = {
    kVMSpeed1x,
    kVMSpeedMax,
};

extern const Screen kVMSpeedScreen;

// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;
// Where the chosen speed is written on selection.
static VMSpeed* g_chosen;
static bool g_is_list_sized;
static const char* g_hint;
static const char* g_page_name;

ScreenResult VMSpeedScreenOpen(
    VMSpeed* chosen, bool is_list_sized, const char* hint,
    const char* page_name) {
  g_chosen = chosen;
  g_is_list_sized = is_list_sized;
  g_hint = hint != NULL ? hint : kListBoxHint;
  g_page_name = page_name != NULL ? page_name : "vm_speed";
  g_list_box.selected = 0;
  for (uint8_t i = 0; i < kNumVMSpeeds; ++i) {
    if (kSpeeds[i] == *chosen) {
      g_list_box.selected = i;
      break;
    }
  }
  return ScreenOpen(&kVMSpeedScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumVMSpeeds)) {
    case kListBoxActionSelect:
      *g_chosen = kSpeeds[g_list_box.selected];
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void OnDraw(Box* box) {
  BoxItem items[kNumVMSpeeds];
  for (uint8_t i = 0; i < kNumVMSpeeds; ++i) {
    items[i] = (BoxItem){VMConfigSpeedLabel(kSpeeds[i]), false};
  }
  ListBoxDrawItems(
      box, "Speed", NULL, 0, items, kNumVMSpeeds, g_list_box.selected,
      g_is_list_sized);
}

static const char* Hint(void) { return g_hint; }

static const char* PageName(void) { return g_page_name; }

const Screen kVMSpeedScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = NULL,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
