#include "emulator_menu_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"
#include "shared/ui/question_screen.h"
#include "shared/ui/vm_speed_screen.h"

typedef enum MainMenuItem {
  kMainFloppyA = 0,
  kMainFloppyB,
  kMainSpeed,
  kMainStatus,
  kMainDisplayBrightness,
  kMainKeyboardBacklight,
  kMainCtrlAltDel,
  kMainReset,
  kMainPowerOff,
  kNumMainItems,
} MainMenuItem;

static const Question kResetQuestion = {
    .title = "Reset",
    .question = "Reset the VM?",
    .action = "Reset",
    .page_name = "reset",
};

static const Question kPowerOffQuestion = {
    .title = "Power off",
    .question = "Power off the VM?",
    .action = "Power off",
    .page_name = "power_off",
};

const char kEmulatorMenuSubmenuHint[] =
    "\x18\x19=Move  Click/Enter=Select  Bksp=Back";
static const char kBrowserHint[] =
    "\x18\x19=Move  Click/Enter=Open  Bksp=Up/Back";

extern const Screen kEmulatorMenuScreen;

static const EmulatorMenuConfig* g_config;
static ListBox g_list_box;
static VMSpeed g_speed_choice;
static bool g_is_choosing_speed;
static bool g_is_reset_confirmed;
static bool g_is_power_off_confirmed;

// Visible main-menu items in order: Floppy disk 2 is omitted when the VM has
// only one floppy drive, and Power off when running without a VM.
static uint8_t MainItems(MainMenuItem items[kNumMainItems]) {
  uint8_t num_items = 0;
  items[num_items++] = kMainFloppyA;
  if (g_config->num_floppy_drives > 1) {
    items[num_items++] = kMainFloppyB;
  }
  items[num_items++] = kMainSpeed;
  items[num_items++] = kMainStatus;
  items[num_items++] = kMainDisplayBrightness;
  items[num_items++] = kMainKeyboardBacklight;
  items[num_items++] = kMainCtrlAltDel;
  items[num_items++] = kMainReset;
  if (g_config->can_power_off) {
    items[num_items++] = kMainPowerOff;
  }
  return num_items;
}

ScreenResult EmulatorMenuScreenOpen(const EmulatorMenuConfig* config) {
  g_config = config;
  *g_config->exit = kEmulatorMenuExitResume;
  g_is_choosing_speed = false;
  g_is_reset_confirmed = false;
  g_is_power_off_confirmed = false;
  g_speed_choice = *g_config->speed;
  g_list_box.selected = 0;
  return ScreenOpen(&kEmulatorMenuScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  MainMenuItem items[kNumMainItems];
  const uint8_t num_items = MainItems(items);
  switch (ListBoxHandleKeyEvent(&g_list_box, event, num_items)) {
    case kListBoxActionSelect:
      switch (items[g_list_box.selected]) {
        case kMainFloppyA:
        case kMainFloppyB: {
          FloppyDriveScreenConfig floppy = g_config->floppy;
          floppy.hint = kEmulatorMenuSubmenuHint;
          floppy.browser_hint = kBrowserHint;
          return FloppyDriveScreenOpen(
              &floppy, items[g_list_box.selected] == kMainFloppyA
                           ? kFloppyDriveA
                           : kFloppyDriveB);
        }
        case kMainSpeed:
          g_speed_choice = *g_config->speed;
          g_is_choosing_speed = true;
          return VMSpeedScreenOpen(&(VMSpeedScreenConfig){
              .chosen = &g_speed_choice,
              .hint = kEmulatorMenuSubmenuHint,
          });
        case kMainDisplayBrightness:
          return DisplayBrightnessScreenOpen(&g_config->settings);
        case kMainKeyboardBacklight:
          return KeyboardBacklightScreenOpen(&g_config->settings);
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
        case kMainPowerOff:
          return QuestionScreenOpen(&(QuestionScreenConfig){
              .question = &kPowerOffQuestion,
              .hint = kEmulatorMenuSubmenuHint,
              .is_confirmed = &g_is_power_off_confirmed,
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
  if (g_is_power_off_confirmed) {
    *g_config->exit = kEmulatorMenuExitPowerOff;
    return ScreenClose();
  }
  return ScreenStays();
}

static void OnDraw(Box* box) {
  char speed_row[24];
  snprintf(
      speed_row, sizeof(speed_row), "Speed: %s",
      VMConfigSpeedLabel(*g_config->speed));
  MainMenuItem order[kNumMainItems];
  const uint8_t num_items = MainItems(order);
  BoxItem items[kNumMainItems];
  for (uint8_t i = 0; i < num_items; ++i) {
    switch (order[i]) {
      case kMainFloppyA:
        items[i] = (BoxItem){kVMDriveNames[kVMDriveFD1], true};
        break;
      case kMainFloppyB:
        items[i] = (BoxItem){kVMDriveNames[kVMDriveFD2], true};
        break;
      case kMainSpeed:
        items[i] = (BoxItem){speed_row, true};
        break;
      case kMainDisplayBrightness:
        items[i] = (BoxItem){"Display brightness", true};
        break;
      case kMainKeyboardBacklight:
        items[i] = (BoxItem){"Keyboard backlight", true};
        break;
      case kMainStatus:
        items[i] = (BoxItem){"Status", true};
        break;
      case kMainCtrlAltDel:
        items[i] = (BoxItem){"Send Ctrl+Alt+Del", false};
        break;
      case kMainReset:
        items[i] = (BoxItem){"Reset", false};
        break;
      case kMainPowerOff:
        items[i] = (BoxItem){"Power off", false};
        break;
      default:
        items[i] = (BoxItem){"", false};
        break;
    }
  }
  ListBoxDrawItems(
      box, "Menu", NULL, 0, items, num_items, g_list_box.selected, false);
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
