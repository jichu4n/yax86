#include "shared/ui/status_screen.h"

#include <stdbool.h>
#include <stddef.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"

enum {
  // A label's width, in columns, before its value.
  kLabelColumns = 10,
  // How often the page is drawn again while it shows.
  kRefreshUs = 1000 * 1000,
};

extern const Screen kStatusScreen;

static const StatusScreenConfig* g_config;
// The list box, for whether it is out of date. It has no items to select.
static ListBox g_list_box;
// When the page was last marked out of date, in microseconds since boot. It
// is marked again kRefreshUs later, so that its figures stay current.
static uint64_t g_refreshed_us;

ScreenResult StatusScreenOpen(const StatusScreenConfig* config) {
  g_config = config;
  g_list_box.selected = 0;
  g_refreshed_us = g_config->now_us();
  return ScreenOpen(&kStatusScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, 0)) {
    case kListBoxActionSelect:
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

// Mark the page out of date once a second, so that it is drawn again with
// fresh figures.
static ScreenResult OnTick(void) {
  const uint64_t now_us = g_config->now_us();
  if (now_us - g_refreshed_us >= kRefreshUs) {
    g_refreshed_us = now_us;
    g_list_box.is_dirty = true;
  }
  return ScreenStays();
}

static void OnDraw(Box* box) {
  if (g_config->describe != NULL) {
    g_config->describe(g_config->lines);
  }
  BoxPlace(box, kListBoxWideColumns, kStatusScreenNumLines + 4);
  uint8_t row = 0;
  BoxEdgeRow(&box->text[row++], box->columns, true, "Status");
  BoxBlankRow(&box->text[row++], box->columns);
  for (uint8_t i = 0; i < kStatusScreenNumLines; ++i) {
    BoxTextRow* text = &box->text[row++];
    BoxBlankRow(text, box->columns);
    BoxPutText(text, box->columns, 2, g_config->lines[i].label, kBoxAttrTitle);
    BoxPutText(
        text, box->columns, 2 + kLabelColumns, g_config->lines[i].value,
        kBoxAttrText);
  }
  BoxBlankRow(&box->text[row++], box->columns);
  BoxEdgeRow(&box->text[row], box->columns, false, NULL);
}

static const char* Hint(void) { return UIHintText(kUIHintDismiss); }

static const char* PageName(void) { return "status"; }

const Screen kStatusScreen = {
    .on_key = OnKey,
    .on_tick = OnTick,
    .on_draw = OnDraw,
    .on_resume = NULL,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
