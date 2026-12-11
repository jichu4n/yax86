#include "settings_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "console.h"
#include "display.h"
#include "display_power.h"
#include "keyboard.h"
#include "shared/fonts/font_4x9.h"
#include "shared/ui/boot_delay_screen.h"
#include "shared/ui/box.h"
#include "shared/ui/display_timeout_screen.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"
#include "speaker.h"

typedef enum SettingsItem {
  kSettingsItemDisplayBrightness = 0,
  kSettingsItemVolume,
  kSettingsItemKeyboardBacklight,
  kSettingsItemFont,
  kSettingsItemDisplayTimeout,
  kSettingsItemBootDelay,
  kNumSettingsItems,
} SettingsItem;

static const BoxItem kSettingsItems[kNumSettingsItems] = {
    [kSettingsItemDisplayBrightness] = {"Display brightness", true},
    [kSettingsItemVolume] = {"Volume", true},
    [kSettingsItemKeyboardBacklight] = {"Keyboard backlight", true},
    [kSettingsItemFont] = {"Font", true},
    [kSettingsItemDisplayTimeout] = {"Display timeout", true},
    [kSettingsItemBootDelay] = {"Boot delay", true},
};

typedef struct LevelPreset {
  const char* label;
  uint8_t value;
} LevelPreset;

static const LevelPreset kDisplayBrightnessPresets[] = {
    {"Minimum", 1}, {"25%", 4}, {"50%", 8}, {"75%", 12}, {"100%", 16},
};

static const LevelPreset kVolumePresets[] = {
    {"Mute", 0}, {"25%", 25}, {"50%", 50}, {"75%", 75}, {"100%", 100},
};

static const LevelPreset kKeyboardBacklightPresets[] = {
    {"Off", 0}, {"Low", 32}, {"Medium", 96}, {"High", 176}, {"Max", 255},
};

enum {
  kNumDisplayBrightnessPresets = sizeof(kDisplayBrightnessPresets) /
      sizeof(kDisplayBrightnessPresets[0]),
  kNumVolumePresets = sizeof(kVolumePresets) / sizeof(kVolumePresets[0]),
  kNumKeyboardBacklightPresets = sizeof(kKeyboardBacklightPresets) /
      sizeof(kKeyboardBacklightPresets[0]),
};

extern const Screen kSettingsScreen;
extern const Screen kFontScreen;
extern const Screen kDisplayBrightnessScreen;
extern const Screen kVolumeScreen;
extern const Screen kKeyboardBacklightScreen;

typedef enum LevelPreviewKind {
  kLevelPreviewNone = 0,
  kLevelPreviewDisplay,
  kLevelPreviewVolume,
  kLevelPreviewKeyboard,
} LevelPreviewKind;

static SettingsScreenConfig g_config;
static ListBox g_list_box;
static ListBox g_sub_list_box;

static uint16_t g_timeout_choice;
static bool g_is_choosing_timeout;
static uint8_t g_boot_delay_choice;
static bool g_is_choosing_boot_delay;
static LevelPreviewKind g_preview_kind;
static uint8_t g_initial_level;

#define SETTINGS_INFO(...)                                                     \
  do {                                                                         \
    if (g_config.logger != NULL) {                                             \
      Y_LOG(                                                                   \
          g_config.logger, &kRuntimeLogModule, Y_LOG_LEVEL_INFO, __VA_ARGS__); \
    }                                                                          \
  } while (0)

#define SETTINGS_WARN(...)                                                     \
  do {                                                                         \
    if (g_config.logger != NULL) {                                             \
      Y_LOG(                                                                   \
          g_config.logger, &kRuntimeLogModule, Y_LOG_LEVEL_WARN, __VA_ARGS__); \
    }                                                                          \
  } while (0)

static bool CanSave(void) {
  return g_config.can_save == NULL || g_config.can_save();
}

static void ReportProblem(const char* message) {
  if (g_config.on_problem != NULL) {
    g_config.on_problem(g_config.context, message);
  }
}

void SettingsScreenCancelPreview(void) {
  if (g_preview_kind == kLevelPreviewDisplay) {
    DisplayPowerSetDisplayBacklight(g_initial_level);
  } else if (g_preview_kind == kLevelPreviewVolume) {
    SpeakerStopPreviewBeep();
    SpeakerSetVolume(g_initial_level);
  } else if (g_preview_kind == kLevelPreviewKeyboard) {
    DisplayPowerSetKeyboardBacklight(g_initial_level);
  }
  g_preview_kind = kLevelPreviewNone;
}

static uint8_t ClosestPreset(
    const LevelPreset* presets, uint8_t num_presets, uint8_t value) {
  uint8_t best = 0;
  uint16_t best_distance = UINT16_MAX;
  for (uint8_t i = 0; i < num_presets; ++i) {
    const uint16_t distance = presets[i].value > value
                                  ? (uint16_t)(presets[i].value - value)
                                  : (uint16_t)(value - presets[i].value);
    if (distance < best_distance) {
      best_distance = distance;
      best = i;
    }
  }
  return best;
}

static const char* SubmenuHint(void) { return UIHintText(kUIHintList); }

// ============================================================================
// Font chooser
// ============================================================================

static ScreenResult FontOnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_sub_list_box, event, kFont4x9NumFonts)) {
    case kListBoxActionSelect: {
      const Font4x9 font = (Font4x9)g_sub_list_box.selected;
      DisplaySetFont(font);
      if (font != g_config.settings->font) {
        char problem[kConfigFileProblemLength + 1];
        if (SettingsSaveFont(g_config.settings, font, problem)) {
          SETTINGS_INFO("font_saved", Y_LOG_STRING("font", Font4x9Name(font)));
        } else {
          char message[kDisplayColumns + 1];
          snprintf(
              message, sizeof(message), "Could not save font: %.45s", problem);
          ReportProblem(message);
          SETTINGS_WARN("font_not_saved", Y_LOG_STRING("problem", problem));
        }
      }
      return ScreenBack();
    }
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static const char* const kFontLabels[kFont4x9NumFonts] = {
    [kFont4x9Ymini] = "Ymini",
    [kFont4x9Atari800] = "Atari800",
    [kFont4x9Miniwi] = "Miniwi-8",
};

static void FontOnDraw(Box* box) {
  BoxItem items[kFont4x9NumFonts];
  for (uint8_t i = 0; i < kFont4x9NumFonts; ++i) {
    items[i] = (BoxItem){kFontLabels[i], false};
  }
  ListBoxDrawItems(
      box, "Font", NULL, 0, items, kFont4x9NumFonts, g_sub_list_box.selected,
      true);
}

static const char* FontPageName(void) { return "font"; }

const Screen kFontScreen = {
    .on_key = FontOnKey,
    .on_tick = NULL,
    .on_draw = FontOnDraw,
    .on_resume = NULL,
    .hint = SubmenuHint,
    .page_name = FontPageName,
    .is_dirty = &g_sub_list_box.is_dirty,
};

// ============================================================================
// Display brightness chooser
// ============================================================================

static ScreenResult OpenDisplayBrightness(void) {
  g_initial_level = DisplayPowerGetDisplayBacklight();
  g_preview_kind = kLevelPreviewDisplay;
  g_sub_list_box.selected = ClosestPreset(
      kDisplayBrightnessPresets, kNumDisplayBrightnessPresets, g_initial_level);
  return ScreenOpen(&kDisplayBrightnessScreen);
}

ScreenResult DisplayBrightnessScreenOpen(const SettingsScreenConfig* config) {
  g_config = *config;
  return OpenDisplayBrightness();
}

static ScreenResult DisplayBrightnessOnKey(UIKeyEvent event) {
  const uint16_t previous = g_sub_list_box.selected;
  switch (ListBoxHandleKeyEvent(
      &g_sub_list_box, event, kNumDisplayBrightnessPresets)) {
    case kListBoxActionSelect: {
      const uint8_t level =
          kDisplayBrightnessPresets[g_sub_list_box.selected].value;
      g_preview_kind = kLevelPreviewNone;
      DisplayPowerSetDisplayBacklight(level);
      if (!CanSave()) {
        g_config.settings->display_backlight = level;
        g_config.settings->has_display_backlight = true;
      } else if (level != g_config.settings->display_backlight) {
        char problem[kConfigFileProblemLength + 1];
        if (SettingsSaveDisplayBacklight(g_config.settings, level, problem)) {
          SETTINGS_INFO("display_brightness_saved", Y_LOG_UINT("level", level));
        } else {
          char message[kDisplayColumns + 1];
          snprintf(
              message, sizeof(message),
              "Could not save display_brightness: %.35s", problem);
          ReportProblem(message);
          SETTINGS_WARN(
              "display_brightness_not_saved", Y_LOG_STRING("problem", problem));
        }
      }
      return ScreenBack();
    }
    case kListBoxActionBack:
      SettingsScreenCancelPreview();
      return ScreenBack();
    default:
      if (g_sub_list_box.selected != previous) {
        DisplayPowerSetDisplayBacklight(
            kDisplayBrightnessPresets[g_sub_list_box.selected].value);
      }
      return ScreenStays();
  }
}

static void DisplayBrightnessOnDraw(Box* box) {
  BoxItem items[kNumDisplayBrightnessPresets];
  for (uint8_t i = 0; i < kNumDisplayBrightnessPresets; ++i) {
    items[i] = (BoxItem){kDisplayBrightnessPresets[i].label, false};
  }
  ListBoxDrawItems(
      box, "Display brightness", NULL, 0, items, kNumDisplayBrightnessPresets,
      g_sub_list_box.selected, g_config.is_list_sized);
}

static const char* DisplayBrightnessPageName(void) {
  return "display_brightness";
}

const Screen kDisplayBrightnessScreen = {
    .on_key = DisplayBrightnessOnKey,
    .on_tick = NULL,
    .on_draw = DisplayBrightnessOnDraw,
    .on_resume = NULL,
    .hint = SubmenuHint,
    .page_name = DisplayBrightnessPageName,
    .is_dirty = &g_sub_list_box.is_dirty,
};

// ============================================================================
// Volume chooser
// ============================================================================

static ScreenResult OpenVolume(void) {
  g_initial_level = SpeakerGetVolume();
  g_preview_kind = kLevelPreviewVolume;
  g_sub_list_box.selected =
      ClosestPreset(kVolumePresets, kNumVolumePresets, g_initial_level);
  return ScreenOpen(&kVolumeScreen);
}

ScreenResult VolumeScreenOpen(const SettingsScreenConfig* config) {
  g_config = *config;
  return OpenVolume();
}

static ScreenResult VolumeOnKey(UIKeyEvent event) {
  const uint16_t previous = g_sub_list_box.selected;
  switch (ListBoxHandleKeyEvent(&g_sub_list_box, event, kNumVolumePresets)) {
    case kListBoxActionSelect: {
      const uint8_t level = kVolumePresets[g_sub_list_box.selected].value;
      g_preview_kind = kLevelPreviewNone;
      SpeakerStopPreviewBeep();
      SpeakerSetVolume(level);
      if (!CanSave()) {
        g_config.settings->volume = level;
      } else if (level != g_config.settings->volume) {
        char problem[kConfigFileProblemLength + 1];
        if (SettingsSaveVolume(g_config.settings, level, problem)) {
          SETTINGS_INFO("volume_saved", Y_LOG_UINT("level", level));
        } else {
          char message[kDisplayColumns + 1];
          snprintf(
              message, sizeof(message), "Could not save volume: %.44s",
              problem);
          ReportProblem(message);
          SETTINGS_WARN("volume_not_saved", Y_LOG_STRING("problem", problem));
        }
      }
      return ScreenBack();
    }
    case kListBoxActionBack:
      SettingsScreenCancelPreview();
      return ScreenBack();
    default:
      if (g_sub_list_box.selected != previous) {
        const uint8_t level = kVolumePresets[g_sub_list_box.selected].value;
        SpeakerSetVolume(level);
        if (level > 0) {
          SpeakerPlayPreviewBeep();
        } else {
          SpeakerStopPreviewBeep();
        }
      }
      return ScreenStays();
  }
}

static void VolumeOnDraw(Box* box) {
  BoxItem items[kNumVolumePresets];
  for (uint8_t i = 0; i < kNumVolumePresets; ++i) {
    items[i] = (BoxItem){kVolumePresets[i].label, false};
  }
  ListBoxDrawItems(
      box, "Volume", NULL, 0, items, kNumVolumePresets, g_sub_list_box.selected,
      g_config.is_list_sized);
}

static const char* VolumePageName(void) { return "volume"; }

const Screen kVolumeScreen = {
    .on_key = VolumeOnKey,
    .on_tick = NULL,
    .on_draw = VolumeOnDraw,
    .on_resume = NULL,
    .hint = SubmenuHint,
    .page_name = VolumePageName,
    .is_dirty = &g_sub_list_box.is_dirty,
};

// ============================================================================
// Keyboard backlight chooser
// ============================================================================

static ScreenResult OpenKeyboardBacklight(void) {
  g_initial_level = DisplayPowerGetKeyboardBacklight();
  g_preview_kind = kLevelPreviewKeyboard;
  g_sub_list_box.selected = ClosestPreset(
      kKeyboardBacklightPresets, kNumKeyboardBacklightPresets, g_initial_level);
  return ScreenOpen(&kKeyboardBacklightScreen);
}

ScreenResult KeyboardBacklightScreenOpen(const SettingsScreenConfig* config) {
  g_config = *config;
  return OpenKeyboardBacklight();
}

static ScreenResult KeyboardBacklightOnKey(UIKeyEvent event) {
  const uint16_t previous = g_sub_list_box.selected;
  switch (ListBoxHandleKeyEvent(
      &g_sub_list_box, event, kNumKeyboardBacklightPresets)) {
    case kListBoxActionSelect: {
      const uint8_t level =
          kKeyboardBacklightPresets[g_sub_list_box.selected].value;
      g_preview_kind = kLevelPreviewNone;
      DisplayPowerSetKeyboardBacklight(level);
      if (!CanSave()) {
        g_config.settings->keyboard_backlight = level;
        g_config.settings->has_keyboard_backlight = true;
      } else if (level != g_config.settings->keyboard_backlight) {
        char problem[kConfigFileProblemLength + 1];
        if (SettingsSaveKeyboardBacklight(g_config.settings, level, problem)) {
          SETTINGS_INFO(
              "keyboard_brightness_saved", Y_LOG_UINT("level", level));
        } else {
          char message[kDisplayColumns + 1];
          snprintf(
              message, sizeof(message),
              "Could not save keyboard_brightness: %.34s", problem);
          ReportProblem(message);
          SETTINGS_WARN(
              "keyboard_brightness_not_saved",
              Y_LOG_STRING("problem", problem));
        }
      }
      return ScreenBack();
    }
    case kListBoxActionBack:
      SettingsScreenCancelPreview();
      return ScreenBack();
    default:
      if (g_sub_list_box.selected != previous) {
        DisplayPowerSetKeyboardBacklight(
            kKeyboardBacklightPresets[g_sub_list_box.selected].value);
      }
      return ScreenStays();
  }
}

static void KeyboardBacklightOnDraw(Box* box) {
  BoxItem items[kNumKeyboardBacklightPresets];
  for (uint8_t i = 0; i < kNumKeyboardBacklightPresets; ++i) {
    items[i] = (BoxItem){kKeyboardBacklightPresets[i].label, false};
  }
  ListBoxDrawItems(
      box, "Keyboard backlight", NULL, 0, items, kNumKeyboardBacklightPresets,
      g_sub_list_box.selected, g_config.is_list_sized);
}

static const char* KeyboardBacklightPageName(void) {
  return "keyboard_backlight";
}

const Screen kKeyboardBacklightScreen = {
    .on_key = KeyboardBacklightOnKey,
    .on_tick = NULL,
    .on_draw = KeyboardBacklightOnDraw,
    .on_resume = NULL,
    .hint = SubmenuHint,
    .page_name = KeyboardBacklightPageName,
    .is_dirty = &g_sub_list_box.is_dirty,
};

// ============================================================================
// Settings menu
// ============================================================================

ScreenResult SettingsScreenOpen(const SettingsScreenConfig* config) {
  g_config = *config;
  g_list_box.selected = 0;
  g_is_choosing_timeout = false;
  g_is_choosing_boot_delay = false;
  return ScreenOpen(&kSettingsScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumSettingsItems)) {
    case kListBoxActionSelect:
      switch ((SettingsItem)g_list_box.selected) {
        case kSettingsItemDisplayBrightness:
          return OpenDisplayBrightness();
        case kSettingsItemVolume:
          return OpenVolume();
        case kSettingsItemKeyboardBacklight:
          return OpenKeyboardBacklight();
        case kSettingsItemFont:
          g_sub_list_box.selected = (uint8_t)g_config.settings->font;
          return ScreenOpen(&kFontScreen);
        case kSettingsItemDisplayTimeout:
          g_timeout_choice = g_config.settings->display_timeout;
          g_is_choosing_timeout = true;
          return DisplayTimeoutScreenOpen(&g_timeout_choice);
        case kSettingsItemBootDelay:
        default:
          g_boot_delay_choice = g_config.settings->boot_delay;
          g_is_choosing_boot_delay = true;
          return BootDelayScreenOpen(&g_boot_delay_choice);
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
    if (g_timeout_choice != g_config.settings->display_timeout) {
      DisplayPowerSetTimeout(g_timeout_choice);
      char problem[kConfigFileProblemLength + 1];
      if (SettingsSaveDisplayTimeout(
              g_config.settings, g_timeout_choice, problem)) {
        SETTINGS_INFO(
            "display_timeout_saved", Y_LOG_UINT("seconds", g_timeout_choice));
      } else {
        char message[kDisplayColumns + 1];
        snprintf(
            message, sizeof(message), "Could not save display_timeout: %.38s",
            problem);
        ReportProblem(message);
        SETTINGS_WARN(
            "display_timeout_not_saved", Y_LOG_STRING("problem", problem));
      }
    }
  }
  if (g_is_choosing_boot_delay) {
    g_is_choosing_boot_delay = false;
    if (g_boot_delay_choice != g_config.settings->boot_delay) {
      char problem[kConfigFileProblemLength + 1];
      if (SettingsSaveBootDelay(
              g_config.settings, g_boot_delay_choice, problem)) {
        SETTINGS_INFO(
            "boot_delay_saved",
            g_boot_delay_choice == kCardSettingsBootDelayNever
                ? Y_LOG_STRING("value", "never")
                : Y_LOG_UINT("value", g_boot_delay_choice));
      } else {
        char message[kDisplayColumns + 1];
        snprintf(
            message, sizeof(message), "Could not save boot_delay: %.42s",
            problem);
        ReportProblem(message);
        SETTINGS_WARN("boot_delay_not_saved", Y_LOG_STRING("problem", problem));
      }
    }
  }
  return ScreenStays();
}

static void OnDraw(Box* box) {
  ListBoxDrawItems(
      box, "Settings", NULL, 0, kSettingsItems, kNumSettingsItems,
      g_list_box.selected, true);
}

static const char* PageName(void) { return "settings"; }

const Screen kSettingsScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = SubmenuHint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
