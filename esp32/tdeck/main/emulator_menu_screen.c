#include "emulator_menu_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"
#include "shared/ui/question_screen.h"
#include "shared/ui/vm_speed_screen.h"

typedef enum MainMenuItem {
  kMainSpeed = 0,
  kMainStatus,
  kMainCtrlAltDel,
  kMainReset,
  kNumMainItems,
} MainMenuItem;

static const Question kResetQuestion = {
    .title = "Reset",
    .question = "Reset the VM?",
    .action = "Reset",
    .page_name = "reset",
};

const char kEmulatorMenuSubmenuHint[] =
    "\x18\x19=Move  Click/Enter=Select  Bksp=Back";

extern const Screen kEmulatorMenuScreen;

static const EmulatorMenuConfig* g_config;
static ListBox g_list_box;
static VMSpeed g_speed_choice;
static bool g_is_choosing_speed;
static bool g_is_reset_confirmed;

ScreenResult EmulatorMenuScreenOpen(const EmulatorMenuConfig* config) {
  g_config = config;
  *g_config->exit = kEmulatorMenuExitResume;
  g_is_choosing_speed = false;
  g_is_reset_confirmed = false;
  g_speed_choice = *g_config->speed;
  g_list_box.selected = 0;
  return ScreenOpen(&kEmulatorMenuScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumMainItems)) {
    case kListBoxActionSelect:
      switch ((MainMenuItem)g_list_box.selected) {
        case kMainSpeed:
          g_speed_choice = *g_config->speed;
          g_is_choosing_speed = true;
          return VMSpeedScreenOpen(&(VMSpeedScreenConfig){
              .chosen = &g_speed_choice,
              .hint = kEmulatorMenuSubmenuHint,
          });
        case kMainStatus:
          return StatusScreenOpen(g_config->status);
        case kMainCtrlAltDel:
          *g_config->exit = kEmulatorMenuExitCtrlAltDel;
          return ScreenClose();
        case kMainReset:
          return QuestionScreenOpen(&(QuestionScreenConfig){
              .question = &kResetQuestion,
              .hint = kEmulatorMenuSubmenuHint,
              .is_confirmed = &g_is_reset_confirmed,
          });
        default:
          return ScreenStays();
      }
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static ScreenResult OnResume(void) {
  if (g_is_choosing_speed) {
    g_is_choosing_speed = false;
    if (g_speed_choice != *g_config->speed) {
      g_config->set_speed(g_speed_choice);
      return ScreenClose();
    }
    return ScreenStays();
  }
  if (g_is_reset_confirmed) {
    *g_config->exit = kEmulatorMenuExitReset;
    return ScreenClose();
  }
  return ScreenStays();
}

static void OnDraw(Box* box) {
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
      box, "Menu", NULL, 0, items, kNumMainItems, g_list_box.selected, false);
}

static const char* Hint(void) {
  return "\x18\x19=Move  Click/Enter=Select  Bksp=Close";
}

static const char* PageName(void) { return "main"; }

const Screen kEmulatorMenuScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
