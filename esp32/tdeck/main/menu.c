#include "menu.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

enum {
  kStatusLabelColumns = 10,
  kStatusRefreshUs = 1000 * 1000,
};

typedef enum MainMenuItem {
  kMainSpeed = 0,
  kMainStatus,
  kMainCtrlAltDel,
  kMainReset,
  kNumMainItems,
} MainMenuItem;

typedef enum ConfirmItem {
  kConfirmCancel = 0,
  kConfirmReset,
  kNumConfirmItems,
} ConfirmItem;

static const MenuConfig* g_config;
static const char kSubmenuHint[] =
    "\x18\x19=Move  Click/Enter=Select  Bksp=Back";

// ============================================================================
// Speed chooser screen
// ============================================================================

static const VMSpeed kSpeeds[kNumVMSpeeds] = {
    kVMSpeed1x,
    kVMSpeedMax,
};

static ListBox g_speed_list;
static VMSpeed g_speed_choice;
extern const Screen kSpeedScreen;

static ScreenResult SpeedOpen(void) {
  g_speed_choice = *g_config->speed;
  g_speed_list.selected = 0;
  for (uint8_t i = 0; i < kNumVMSpeeds; ++i) {
    if (kSpeeds[i] == g_speed_choice) {
      g_speed_list.selected = i;
      break;
    }
  }
  return ScreenOpen(&kSpeedScreen);
}

static ScreenResult SpeedOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_speed_list, event.key, kNumVMSpeeds)) {
    case kListBoxActionSelect:
      g_speed_choice = kSpeeds[g_speed_list.selected];
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void SpeedOnDraw(Box* box) {
  BoxItem items[kNumVMSpeeds];
  for (uint8_t i = 0; i < kNumVMSpeeds; ++i) {
    items[i] = (BoxItem){VMConfigSpeedLabel(kSpeeds[i]), false};
  }
  ListBoxDrawItems(
      box, "Speed", NULL, 0, items, kNumVMSpeeds, g_speed_list.selected, false);
}

static const char* SpeedHint(void) { return kSubmenuHint; }
static const char* SpeedPageName(void) { return "speed"; }

const Screen kSpeedScreen = {
    .on_key = SpeedOnKey,
    .on_tick = NULL,
    .on_draw = SpeedOnDraw,
    .on_resume = NULL,
    .hint = SpeedHint,
    .page_name = SpeedPageName,
    .is_dirty = &g_speed_list.is_dirty,
};

// ============================================================================
// Status screen
// ============================================================================

static ListBox g_status_list;
static MenuStatusLine g_status_lines[kMenuNumStatusLines];
static uint64_t g_status_refreshed_us;
extern const Screen kStatusScreen;

static ScreenResult StatusOpen(void) {
  g_status_list.selected = 0;
  g_status_refreshed_us = g_config->now_us();
  return ScreenOpen(&kStatusScreen);
}

static ScreenResult StatusOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_status_list, event.key, 0)) {
    case kListBoxActionSelect:
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult StatusOnTick(void) {
  const uint64_t now_us = g_config->now_us();
  if (now_us - g_status_refreshed_us >= kStatusRefreshUs) {
    g_status_refreshed_us = now_us;
    g_status_list.is_dirty = true;
  }
  return ScreenStays();
}

static void StatusOnDraw(Box* box) {
  g_config->describe_status(g_status_lines);
  BoxPlace(box, kListBoxWideColumns, kMenuNumStatusLines + 4);
  uint8_t row = 0;
  BoxEdgeRow(&box->text[row++], box->columns, true, "Status");
  BoxBlankRow(&box->text[row++], box->columns);
  for (uint8_t i = 0; i < kMenuNumStatusLines; ++i) {
    BoxTextRow* text = &box->text[row++];
    BoxBlankRow(text, box->columns);
    BoxPutText(text, box->columns, 2, g_status_lines[i].label, kBoxAttrTitle);
    BoxPutText(
        text, box->columns, 2 + kStatusLabelColumns, g_status_lines[i].value,
        kBoxAttrText);
  }
  BoxBlankRow(&box->text[row++], box->columns);
  BoxEdgeRow(&box->text[row], box->columns, false, NULL);
}

static const char* StatusHint(void) { return "Click/Bksp=Back"; }
static const char* StatusPageName(void) { return "status"; }

const Screen kStatusScreen = {
    .on_key = StatusOnKey,
    .on_tick = StatusOnTick,
    .on_draw = StatusOnDraw,
    .on_resume = NULL,
    .hint = StatusHint,
    .page_name = StatusPageName,
    .is_dirty = &g_status_list.is_dirty,
};

// ============================================================================
// Reset confirmation screen
// ============================================================================

static ListBox g_reset_list;
static bool g_is_reset_confirmed;
extern const Screen kResetScreen;

static ScreenResult ResetOpen(void) {
  g_is_reset_confirmed = false;
  g_reset_list.selected = kConfirmCancel;
  return ScreenOpen(&kResetScreen);
}

static ScreenResult ResetOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_reset_list, event.key, kNumConfirmItems)) {
    case kListBoxActionSelect:
      g_is_reset_confirmed = g_reset_list.selected == kConfirmReset;
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void ResetOnDraw(Box* box) {
  static const char* const kQuestion = "Reset the VM?";
  static const BoxItem kItems[kNumConfirmItems] = {
      [kConfirmCancel] = {"Cancel", false},
      [kConfirmReset] = {"Reset", false},
  };
  ListBoxDrawItems(
      box, "Reset", &kQuestion, 1, kItems, kNumConfirmItems,
      g_reset_list.selected, false);
}

static const char* ResetHint(void) { return kSubmenuHint; }
static const char* ResetPageName(void) { return "reset"; }

const Screen kResetScreen = {
    .on_key = ResetOnKey,
    .on_tick = NULL,
    .on_draw = ResetOnDraw,
    .on_resume = NULL,
    .hint = ResetHint,
    .page_name = ResetPageName,
    .is_dirty = &g_reset_list.is_dirty,
};

// ============================================================================
// Main menu screen
// ============================================================================

static ListBox g_main_list;
extern const Screen kMainMenuScreen;

ScreenResult MenuOpen(const MenuConfig* config) {
  g_config = config;
  *g_config->exit = kMenuExitResume;
  g_is_reset_confirmed = false;
  g_speed_choice = *g_config->speed;
  g_main_list.selected = 0;
  return ScreenOpen(&kMainMenuScreen);
}

static ScreenResult MainOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_main_list, event.key, kNumMainItems)) {
    case kListBoxActionSelect:
      switch ((MainMenuItem)g_main_list.selected) {
        case kMainSpeed:
          return SpeedOpen();
        case kMainStatus:
          return StatusOpen();
        case kMainCtrlAltDel:
          *g_config->exit = kMenuExitCtrlAltDel;
          return ScreenClose();
        case kMainReset:
          return ResetOpen();
        default:
          return ScreenStays();
      }
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult MainOnResume(void) {
  if (g_speed_choice != *g_config->speed) {
    g_config->set_speed(g_speed_choice);
    return ScreenClose();
  }
  if (g_is_reset_confirmed) {
    *g_config->exit = kMenuExitReset;
    return ScreenClose();
  }
  return ScreenStays();
}

static void MainOnDraw(Box* box) {
  char speed_row[24];
  snprintf(
      speed_row, sizeof(speed_row), "Speed: %s",
      VMConfigSpeedLabel(*g_config->speed));
  const BoxItem items[kNumMainItems] = {
      [kMainSpeed] = {speed_row, true},
      [kMainStatus] = {"Status", true},
      [kMainCtrlAltDel] = {"Send Ctrl+Alt+Del", false},
      [kMainReset] = {"Reset", false},
  };
  ListBoxDrawItems(
      box, "Menu", NULL, 0, items, kNumMainItems, g_main_list.selected, false);
}

static const char* MainHint(void) {
  return "\x18\x19=Move  Click/Enter=Select  Bksp=Close";
}

static const char* MainPageName(void) { return "main"; }

const Screen kMainMenuScreen = {
    .on_key = MainOnKey,
    .on_tick = NULL,
    .on_draw = MainOnDraw,
    .on_resume = MainOnResume,
    .hint = MainHint,
    .page_name = MainPageName,
    .is_dirty = &g_main_list.is_dirty,
};
