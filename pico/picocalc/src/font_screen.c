#include "font_screen.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "display.h"
#include "pico/stdlib.h"
#include "runtime_log.h"
#include "shared/fonts/font_4x10.h"
#include "shared/ui/box.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"
#include "shared/vm/vm_config.h"
#include "status_bar.h"
#include "text.h"

extern const Screen kFontScreen;

static Settings* g_settings;
// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;

ScreenResult FontScreenOpen(Settings* settings) {
  g_settings = settings;
  g_list_box.selected = settings->font;
  return ScreenOpen(&kFontScreen);
}

// Use the font chosen, and save it if it changed. Kept out of line, so that
// its message is on core 0's stack only while it runs.
static __noinline void ChooseFont(void) {
  const Font4x10 font = (Font4x10)g_list_box.selected;
  DisplaySetFont(font);
  if (font == g_settings->font) {
    return;
  }
  char problem[kVMProblemLength + 1];
  if (SettingsSaveFont(g_settings, font, problem)) {
    SYSTEM_INFO("font_saved", Y_LOG_STRING("font", Font4x10Name(font)));
    return;
  }
  char message[kTextColumns + 1];
  snprintf(message, sizeof(message), "Could not save font: %.50s", problem);
  StatusBarSetProblem(message);
  SYSTEM_WARN("font_not_saved", Y_LOG_STRING("problem", problem));
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kFont4x10NumFonts)) {
    case kListBoxActionSelect:
      ChooseFont();
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void OnDraw(DisplayBox* box) {
  BoxItem items[kFont4x10NumFonts];
  for (uint8_t i = 0; i < kFont4x10NumFonts; ++i) {
    items[i] = (BoxItem){Font4x10Label((Font4x10)i), false};
  }
  ListBoxDrawItems(
      box, "Font", NULL, 0, items, kFont4x10NumFonts, g_list_box.selected,
      true);
}

static const char* Hint(void) { return UIHintText(kUIHintList); }

static const char* PageName(void) { return "font"; }

const Screen kFontScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
