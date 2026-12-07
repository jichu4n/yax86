#include "shared/ui/launcher_menu_screen.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

enum {
  kMicrosecondsPerMillisecond = 1000,
  kMicrosecondsPerSecond = 1000 * 1000,
};

static const char kDefaultLauncherHint[] = "\x18\x19=Move  Enter=Select";

extern const Screen kLauncherMenuScreen;

static LauncherMenuScreenConfig g_config;
static ListBox g_list_box;
// The row shown at the top of the box, past which the menu has scrolled.
static uint8_t g_top_row;
// The countdown: when the selected VM starts by itself, whether it is still
// counting, and the seconds left that the bottom edge shows. A key stops it.
static uint64_t g_start_at_us;
static bool g_is_counting;
static uint8_t g_countdown;
// The action index below the VMs whose screen is open over the menu.
static uint8_t g_opened_action;

// How many selectable items the menu has, and how many visual rows (separator
// included).
static uint8_t NumItems(void) {
  return (uint8_t)(g_config.vms->num_vms + g_config.num_actions);
}

static uint8_t NumRows(void) {
  const uint8_t num_vms = g_config.vms->num_vms;
  const bool has_separator = num_vms > 0 && g_config.num_actions > 0;
  return (uint8_t)(NumItems() + (has_separator ? 1 : 0));
}

// The item index of action row action_index below the VMs.
static uint8_t ActionItem(uint8_t action_index) {
  return (uint8_t)(g_config.vms->num_vms + action_index);
}

// Scroll the menu, if it has to, so the selected item's row shows.
static void ScrollToSelected(void) {
  uint8_t row = g_list_box.selected;
  if (g_config.vms->num_vms > 0 &&
      g_list_box.selected >= g_config.vms->num_vms) {
    ++row;
  }
  ListBoxScrollTo(row, &g_top_row);
}

// Select item, scrolling the menu to it if it must.
static void SetSelected(uint8_t item) {
  const uint8_t num_items = NumItems();
  if (num_items == 0) {
    g_list_box.selected = 0;
  } else if (item >= num_items) {
    g_list_box.selected = (uint8_t)(num_items - 1);
  } else {
    g_list_box.selected = item;
  }
  g_list_box.is_dirty = true;
  ScrollToSelected();
}

// Show the seconds left before the selected VM starts by itself on the bottom
// edge, or with 0, nothing there.
static void SetCountdown(uint8_t seconds) {
  if (seconds != g_countdown) {
    g_countdown = seconds;
    g_list_box.is_dirty = true;
  }
}

ScreenResult LauncherMenuScreenOpen(const LauncherMenuScreenConfig* config) {
  g_config = *config;
  if (g_config.hint == NULL) {
    g_config.hint = kDefaultLauncherHint;
  }
  g_top_row = 0;
  g_countdown = 0;
  SetSelected(g_config.selected);
  g_is_counting = g_config.countdown_ms > 0 && g_config.now_us != NULL &&
                  g_config.vms->num_vms > 0 &&
                  g_list_box.selected < g_config.vms->num_vms;
  if (g_is_counting) {
    g_start_at_us = g_config.now_us() + (uint64_t)g_config.countdown_ms *
                                            kMicrosecondsPerMillisecond;
    g_countdown = (uint8_t)(((uint64_t)g_config.countdown_ms + 999) / 1000);
  }
  return ScreenOpen(&kLauncherMenuScreen);
}

bool LauncherMenuScreenIsCounting(void) { return g_is_counting; }

// Close the menu to start the selected VM.
static ScreenResult StartSelected(void) {
  *g_config.exit = (LauncherMenuExit){
      .reason = kLauncherMenuExitStartVM,
      .vm = g_list_box.selected,
      .action = 0,
  };
  return ScreenClose();
}

// Enter or Space: start the selected VM, or open the selected action's screen
// over the menu.
static ScreenResult OnSelect(void) {
  if (g_list_box.selected < g_config.vms->num_vms) {
    return StartSelected();
  }
  const uint8_t action = (uint8_t)(g_list_box.selected - g_config.vms->num_vms);
  if (action >= g_config.num_actions ||
      g_config.actions[action].on_select == NULL) {
    return ScreenStays();
  }
  g_opened_action = action;
  return g_config.actions[action].on_select(g_config.context);
}

// Any key stops the countdown. Up and Down move the selection, and Enter or
// Space acts on it.
static ScreenResult OnKey(UIKeyEvent event) {
  g_is_counting = false;
  SetCountdown(0);
  // Esc and Backspace do nothing: the menu is the first screen, with nothing
  // under it to go back to.
  if (event.key == kUIKeyEsc || event.key == kUIKeyBackspace) {
    return ScreenStays();
  }
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (ListBoxHandleKey(&g_list_box, event.key, NumItems())) {
    case kListBoxActionMoved:
      ScrollToSelected();
      return ScreenStays();
    case kListBoxActionSelect:
      return OnSelect();
    default:
      return ScreenStays();
  }
}

// Run the countdown, showing the seconds left, and start the selected VM once
// they run out.
static ScreenResult OnTick(void) {
  if (!g_is_counting) {
    return ScreenStays();
  }
  const uint64_t now_us = g_config.now_us();
  if (now_us >= g_start_at_us) {
    g_is_counting = false;
    SetCountdown(0);
    return StartSelected();
  }
  const uint64_t left_us = g_start_at_us - now_us;
  SetCountdown((uint8_t)((left_us + kMicrosecondsPerSecond - 1) /
                         kMicrosecondsPerSecond));
  return ScreenStays();
}

// A screen opened over the menu has closed. Ask should_close_on_resume whether
// to close the launcher menu (e.g. after USB mass storage); otherwise re-select
// the action row, since Manage VMs may have changed how many VMs there are.
static ScreenResult OnResume(void) {
  if (g_config.should_close_on_resume != NULL &&
      g_config.should_close_on_resume(g_config.context, g_opened_action)) {
    *g_config.exit = (LauncherMenuExit){
        .reason = kLauncherMenuExitAction,
        .vm = 0,
        .action = g_opened_action,
    };
    return ScreenClose();
  }
  SetSelected(ActionItem(g_opened_action));
  return ScreenStays();
}

// Draw the rows that fit in the box from g_top_row, with arrows on its border
// where there are more rows above or below, and the countdown on its bottom
// edge.
static void OnDraw(Box* box) {
  BoxPlace(box, kListBoxNarrowColumns, kListBoxRows + 2);
  BoxEdgeRow(&box->text[0], box->columns, true, "YAX86");
  const uint8_t num_vms = g_config.vms->num_vms;
  for (uint8_t i = 0; i < kListBoxRows; ++i) {
    BoxTextRow* row = &box->text[1 + i];
    const uint8_t index = (uint8_t)(g_top_row + i);
    if (index >= NumRows()) {
      BoxBlankRow(row, box->columns);
    } else if (index < num_vms) {
      BoxItemTextRow(
          row, box->columns, g_config.vms->vms[index].name,
          index == g_list_box.selected);
    } else if (num_vms > 0 && index == num_vms) {
      BoxSeparatorRow(row, box->columns);
    } else {
      const uint8_t item = num_vms > 0 ? (uint8_t)(index - 1) : index;
      const uint8_t action = (uint8_t)(item - num_vms);
      const BoxItem entry = {g_config.actions[action].label, true};
      BoxItemRow(row, box->columns, &entry, item == g_list_box.selected);
    }
  }
  char countdown[kListBoxNarrowColumns];
  if (g_countdown > 0) {
    snprintf(
        countdown, sizeof(countdown), "starting in %u s",
        (unsigned)g_countdown);
  }
  BoxEdgeRow(
      &box->text[kListBoxRows + 1], box->columns, false,
      g_countdown > 0 ? countdown : NULL);
  ListBoxDrawScrollArrows(box, g_top_row, NumRows());
}

static const char* Hint(void) { return g_config.hint; }

static const char* PageName(void) { return "vms"; }

const Screen kLauncherMenuScreen = {
    .on_key = OnKey,
    .on_tick = OnTick,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
