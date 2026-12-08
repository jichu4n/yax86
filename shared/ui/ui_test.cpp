#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "shared/ui/boot_delay_screen.h"
#include "shared/ui/box.h"
#include "shared/ui/display_timeout_screen.h"
#include "shared/ui/launcher_menu_screen.h"
#include "shared/ui/list_box.h"
#include "shared/ui/question_screen.h"
#include "shared/ui/screen.h"
#include "shared/ui/status_screen.h"
#include "shared/ui/vm_floppy_type_screen.h"
#include "shared/ui/vm_memory_screen.h"
#include "shared/ui/vm_speed_screen.h"
#include "shared/ui/vm_video_adapter_screen.h"

namespace {

std::string RowChars(const BoxTextRow& row, uint8_t columns) {
  return std::string(reinterpret_cast<const char*>(row.chars), columns);
}

TEST(UIBoxTest, PlaceCentersAndClamps) {
  Box box = {};
  BoxPlace(&box, 40, 11);
  EXPECT_EQ(box.columns, 40u);
  EXPECT_EQ(box.rows, 11u);
  EXPECT_EQ(box.column, 20u);
  EXPECT_EQ(box.row, 7u);

  BoxPlace(&box, 120, 40);
  EXPECT_EQ(box.columns, kBoxMaxColumns);
  EXPECT_EQ(box.rows, kBoxMaxRows);
  EXPECT_EQ(box.column, 0u);
  EXPECT_EQ(box.row, 6u);
}

TEST(UIBoxTest, EdgeTitleBlankSeparatorAndItemRows) {
  BoxTextRow row = {};
  BoxEdgeRow(&row, 20, true, "Menu");
  EXPECT_EQ(row.chars[0], 0xC9u);
  EXPECT_EQ(row.chars[19], 0xBBu);
  EXPECT_EQ(RowChars(row, 20).find(" Menu "), 7u);
  EXPECT_EQ(row.attrs[0], kBoxAttrBorder);
  EXPECT_EQ(row.attrs[7], kBoxAttrTitle);

  BoxEdgeRow(&row, 20, false, nullptr);
  EXPECT_EQ(row.chars[0], 0xC8u);
  EXPECT_EQ(row.chars[19], 0xBCu);

  BoxSeparatorRow(&row, 10);
  EXPECT_EQ(row.chars[0], 0xC7u);
  EXPECT_EQ(row.chars[1], 0xC4u);
  EXPECT_EQ(row.chars[9], 0xB6u);

  const BoxItem item = {.text = "Speed", .opens_box = true};
  BoxItemRow(&row, 20, &item, true);
  EXPECT_EQ(row.attrs[1], kBoxAttrSelected);
  EXPECT_EQ(row.chars[17], '>');
  EXPECT_EQ(RowChars(row, 20).substr(3, 5), "Speed");
}

TEST(UIListBoxTest, MoveWrapsAndPages) {
  uint8_t selected = 0;
  EXPECT_FALSE(ListBoxMove(kUIKeyDown, 0, &selected));

  EXPECT_TRUE(ListBoxMove(kUIKeyUp, 5, &selected));
  EXPECT_EQ(selected, 4u);
  EXPECT_TRUE(ListBoxMove(kUIKeyDown, 5, &selected));
  EXPECT_EQ(selected, 0u);

  EXPECT_TRUE(ListBoxMove(kUIKeyPageDown, 20, &selected));
  EXPECT_EQ(selected, kListBoxRows);
  EXPECT_TRUE(ListBoxMove(kUIKeyPageDown, 20, &selected));
  EXPECT_EQ(selected, 19u);
  EXPECT_TRUE(ListBoxMove(kUIKeyPageUp, 20, &selected));
  EXPECT_EQ(selected, 19u - kListBoxRows);
  EXPECT_TRUE(ListBoxMove(kUIKeyPageUp, 20, &selected));
  EXPECT_EQ(selected, 0u);
}

TEST(UIListBoxTest, HandleKeyScrollAndDrawItems) {
  ListBox lb = {.selected = 0, .is_dirty = false};
  EXPECT_EQ(ListBoxHandleKey(&lb, kUIKeyDown, 3), kListBoxActionMoved);
  EXPECT_EQ(lb.selected, 1u);
  EXPECT_TRUE(lb.is_dirty);
  EXPECT_EQ(ListBoxHandleKey(&lb, kUIKeyEnter, 3), kListBoxActionSelect);
  EXPECT_EQ(ListBoxHandleKey(&lb, kUIKeySpace, 3), kListBoxActionSelect);
  EXPECT_EQ(ListBoxHandleKey(&lb, kUIKeyEsc, 3), kListBoxActionBack);
  EXPECT_EQ(ListBoxHandleKey(&lb, kUIKeyBackspace, 3), kListBoxActionBack);
  EXPECT_EQ(ListBoxHandleKey(&lb, kUIKeyLeft, 3), kListBoxActionNone);

  uint8_t top = 0;
  ListBoxScrollTo(kListBoxRows, &top);
  EXPECT_EQ(top, 1u);
  ListBoxScrollTo(0, &top);
  EXPECT_EQ(top, 0u);

  Box box = {};
  const char* lines[1] = {"Reset the VM?"};
  const BoxItem items[2] = {
      {"Cancel", false},
      {"Reset", false},
  };
  ListBoxDrawItems(&box, "Reset", lines, 1, items, 2, 1, false);
  EXPECT_EQ(box.columns, kListBoxNarrowColumns);
  EXPECT_EQ(box.rows, 8u);
  EXPECT_EQ(RowChars(box.text[2], box.columns).substr(3, 13), "Reset the VM?");
  EXPECT_EQ(box.text[5].attrs[3], kBoxAttrSelected);

  ListBoxDrawItems(&box, "Long", nullptr, 0, items, 2, 0, true);
  ListBoxDrawScrollArrows(&box, 1, 20);
  EXPECT_EQ(box.text[1].chars[box.columns - 1], kBoxArrowUp);
  EXPECT_EQ(box.text[kListBoxRows].chars[box.columns - 1], kBoxArrowDown);
}

// ScreenStack test fixtures.
bool g_root_dirty = false;
bool g_child_dirty = false;
int g_root_resumes = 0;
int g_root_draws = 0;
int g_child_draws = 0;
ScreenResult g_next_root_resume = {nullptr};

extern const Screen kChildScreen;
extern const Screen kRootScreen;

ScreenResult RootOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  if (event.key == kUIKeyEnter) {
    return ScreenOpen(&kChildScreen);
  }
  if (event.key == kUIKeyEsc) {
    return ScreenBack();
  }
  return ScreenStays();
}

ScreenResult RootOnResume() {
  ++g_root_resumes;
  return g_next_root_resume;
}

void RootOnDraw(Box* box) {
  ++g_root_draws;
  BoxPlace(box, 20, 5);
}

const char* RootHint() { return "RootHint"; }
const char* RootPageName() { return "root"; }

const Screen kRootScreen = {
    .on_key = RootOnKey,
    .on_tick = nullptr,
    .on_draw = RootOnDraw,
    .on_resume = RootOnResume,
    .hint = RootHint,
    .page_name = RootPageName,
    .is_dirty = &g_root_dirty,
};

ScreenResult ChildOnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  if (event.key == kUIKeyEsc) {
    return ScreenBack();
  }
  if (event.key == kUIKeyEnter) {
    return ScreenClose();
  }
  if (event.key == kUIKeySpace) {
    return ScreenOpen(&kChildScreen);
  }
  return ScreenStays();
}

void ChildOnDraw(Box* box) {
  ++g_child_draws;
  BoxPlace(box, 30, 6);
}

const char* ChildHint() { return "ChildHint"; }
const char* ChildPageName() { return "child"; }

const Screen kChildScreen = {
    .on_key = ChildOnKey,
    .on_tick = nullptr,
    .on_draw = ChildOnDraw,
    .on_resume = nullptr,
    .hint = ChildHint,
    .page_name = ChildPageName,
    .is_dirty = &g_child_dirty,
};

TEST(UIScreenStackTest, PushPopResumeCloseAndOverflow) {
  g_root_dirty = false;
  g_child_dirty = false;
  g_root_resumes = 0;
  g_root_draws = 0;
  g_child_draws = 0;
  g_next_root_resume = ScreenStays();

  ScreenStack stack = {};
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_FALSE(ScreenStackShow(&stack, ScreenStays()));
  EXPECT_FALSE(ScreenStackShow(&stack, ScreenBack()));
  EXPECT_TRUE(ScreenStackShow(&stack, ScreenOpen(&kRootScreen)));
  EXPECT_TRUE(ScreenStackIsOpen(&stack));
  EXPECT_STREQ(ScreenStackPageName(&stack), "root");
  EXPECT_STREQ(ScreenStackHint(&stack), "RootHint");

  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_EQ(g_root_draws, 1);
  EXPECT_FALSE(ScreenStackDraw(&stack, &box));

  // Push child screen.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "child");
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_EQ(g_child_draws, 1);

  // Back pops child and resumes root, marking root dirty again.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEsc, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "root");
  EXPECT_EQ(g_root_resumes, 1);
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_EQ(g_root_draws, 2);

  // ScreenClose closes the whole stack from child.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));

  // Depth overflow returns false instead of overflowing.
  ASSERT_TRUE(ScreenStackShow(&stack, ScreenOpen(&kRootScreen)));
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  for (uint8_t i = 2; i < kScreenStackMax; ++i) {
    ASSERT_TRUE(ScreenStackHandleKey(
        &stack, UIKeyEvent{.key = kUIKeySpace, .is_pressed = true}));
  }
  EXPECT_FALSE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeySpace, .is_pressed = true}));
  ScreenStackHide(&stack);
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
}

TEST(UIQuestionScreenTest, DefaultsToCancelAndConfirmsOnAction) {
  const Question q = {
      .title = "Reset",
      .question = "Reset the VM?",
      .action = "Reset",
      .page_name = "reset",
  };
  bool is_confirmed = true;
  ScreenStack stack = {};
  const QuestionScreenConfig custom_config = {
      .question = &q,
      .hint = "CustomHint",
      .is_confirmed = &is_confirmed,
  };
  ASSERT_TRUE(ScreenStackShow(&stack, QuestionScreenOpen(&custom_config)));
  EXPECT_FALSE(is_confirmed);
  EXPECT_STREQ(ScreenStackPageName(&stack), "reset");
  EXPECT_STREQ(ScreenStackHint(&stack), "CustomHint");

  // Release event is ignored.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = false}));
  EXPECT_TRUE(ScreenStackIsOpen(&stack));

  // Selecting default (Cancel) closes with is_confirmed == false.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_FALSE(is_confirmed);

  // Move down to Reset and select -> is_confirmed == true.
  const QuestionScreenConfig default_config = {
      .question = &q,
      .hint = nullptr,
      .is_confirmed = &is_confirmed,
  };
  ASSERT_TRUE(ScreenStackShow(&stack, QuestionScreenOpen(&default_config)));
  EXPECT_STREQ(ScreenStackHint(&stack), kListBoxHint);
  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(
      RowChars(box.text[2], box.columns).find("Reset the VM?"),
      std::string::npos);
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyDown, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_TRUE(is_confirmed);
}

TEST(UIVMSpeedScreenTest, SelectsInitialSpeedAndWritesChoice) {
  VMSpeed speed = kVMSpeedMax;
  ScreenStack stack = {};
  const VMSpeedScreenConfig config = {
      .chosen = &speed,
      .is_list_sized = false,
      .hint = nullptr,
  };
  ASSERT_TRUE(ScreenStackShow(&stack, VMSpeedScreenOpen(&config)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_speed");
  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(
      RowChars(box.text[2], box.columns).find("4.77MHz"), std::string::npos);
  EXPECT_NE(RowChars(box.text[3], box.columns).find("Max"), std::string::npos);
  EXPECT_EQ(box.text[3].attrs[2], kBoxAttrSelected);

  // Move up to 4.77MHz and select.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyUp, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(speed, kVMSpeed1x);
}

uint64_t g_fake_now_us = 0;
int g_describe_calls = 0;

uint64_t FakeNowUs() { return g_fake_now_us; }

void FakeDescribeStatus(StatusScreenLine lines[kStatusScreenNumLines]) {
  ++g_describe_calls;
  for (uint8_t i = 0; i < kStatusScreenNumLines; ++i) {
    lines[i].label = i == 0 ? "System" : "Line";
    std::snprintf(
        lines[i].value, sizeof(lines[i].value), "call %d", g_describe_calls);
  }
}

TEST(UIStatusScreenTest, DrawsLazilyRefreshesEverySecondAndClosesOnKey) {
  g_fake_now_us = 1000000;
  g_describe_calls = 0;
  StatusScreenLine lines[kStatusScreenNumLines] = {};
  const StatusScreenConfig cfg = {
      .lines = lines,
      .describe = FakeDescribeStatus,
      .now_us = FakeNowUs,
      .hint = "Click/Bksp=Back",
  };
  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, StatusScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "status");
  EXPECT_STREQ(ScreenStackHint(&stack), "Click/Bksp=Back");
  EXPECT_EQ(g_describe_calls, 0);

  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_EQ(g_describe_calls, 1);
  EXPECT_NE(
      RowChars(box.text[2], box.columns).find("call 1"), std::string::npos);

  // Before 1s has elapsed, tick does not dirty the screen.
  g_fake_now_us = 1999999;
  EXPECT_TRUE(ScreenStackTick(&stack));
  EXPECT_FALSE(ScreenStackDraw(&stack, &box));
  EXPECT_EQ(g_describe_calls, 1);

  // At 1s, tick marks dirty and redraw calls describe again.
  g_fake_now_us = 2000000;
  EXPECT_TRUE(ScreenStackTick(&stack));
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_EQ(g_describe_calls, 2);
  EXPECT_NE(
      RowChars(box.text[2], box.columns).find("call 2"), std::string::npos);

  // Enter or Backspace closes.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyBackspace, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
}

TEST(UIDisplayTimeoutScreenTest, MatchesClosestPresetAndWritesChoice) {
  // Hand-edited 250s selects closest preset (5 minutes = 300s).
  uint16_t seconds = 250;
  ScreenStack stack = {};
  const DisplayTimeoutScreenConfig cfg = {
      .chosen = &seconds,
      .hint = nullptr,
  };
  ASSERT_TRUE(ScreenStackShow(&stack, DisplayTimeoutScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "display_timeout");
  EXPECT_STREQ(ScreenStackHint(&stack), kListBoxHint);

  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  // Selecting current item writes 300.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(seconds, 300u);

  // Backspace leaves value unchanged.
  seconds = 0;
  ASSERT_TRUE(ScreenStackShow(&stack, DisplayTimeoutScreenOpen(&cfg)));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyUp, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyBackspace, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(seconds, 0u);
}

TEST(UIBootDelayScreenTest, MatchesClosestPresetAndNever) {
  uint8_t delay = kBootDelayNever;
  ScreenStack stack = {};
  const BootDelayScreenConfig cfg = {
      .chosen = &delay,
      .hint = "CustomHint",
  };
  ASSERT_TRUE(ScreenStackShow(&stack, BootDelayScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "boot_delay");
  EXPECT_STREQ(ScreenStackHint(&stack), "CustomHint");

  // Move up one from Never to 1 minute (60) and select.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyUp, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(delay, 60u);

  // Hand-edited 4s maps to 3s or 5s; 2s maps to 1s (first closest).
  delay = 2;
  ASSERT_TRUE(ScreenStackShow(&stack, BootDelayScreenOpen(&cfg)));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_EQ(delay, 1u);
}

struct LauncherTestContext {
  bool should_close_on_resume = false;
  uint8_t last_resumed_action = UINT8_MAX;
  uint8_t delay_choice = 5;
};

ScreenResult OpenTestAction(void* context) {
  auto* ctx = static_cast<LauncherTestContext*>(context);
  const BootDelayScreenConfig cfg = {
      .chosen = &ctx->delay_choice,
      .hint = nullptr,
  };
  return BootDelayScreenOpen(&cfg);
}

bool TestShouldCloseOnResume(void* context, uint8_t action_index) {
  auto* ctx = static_cast<LauncherTestContext*>(context);
  ctx->last_resumed_action = action_index;
  return ctx->should_close_on_resume;
}

TEST(UILauncherMenuScreenTest, CountsDownCancelsOnKeyAndRunsActions) {
  VMList vms = {};
  vms.num_vms = 2;
  std::strcpy(vms.vms[0].name, "ALPHA");
  std::strcpy(vms.vms[1].name, "BETA");

  LauncherTestContext ctx = {};
  const LauncherMenuAction actions[] = {
      {"Settings", OpenTestAction},
  };
  LauncherMenuExit exit = {};
  g_fake_now_us = 1000000;
  const LauncherMenuScreenConfig cfg = {
      .vms = &vms,
      .actions = actions,
      .num_actions = 1,
      .context = &ctx,
      .should_close_on_resume = TestShouldCloseOnResume,
      .selected = 1,
      .countdown_ms = 3000,
      .now_us = FakeNowUs,
      .hint = nullptr,
      .exit = &exit,
  };

  // Auto-boot countdown fires when time reaches start_at.
  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, LauncherMenuScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vms");
  EXPECT_TRUE(LauncherMenuScreenIsCounting());
  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(
      RowChars(box.text[box.rows - 1], box.columns).find("starting in 3 s"),
      std::string::npos);

  g_fake_now_us = 2500000;
  EXPECT_TRUE(ScreenStackTick(&stack));
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(
      RowChars(box.text[box.rows - 1], box.columns).find("starting in 2 s"),
      std::string::npos);

  g_fake_now_us = 4000000;
  EXPECT_TRUE(ScreenStackTick(&stack));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_FALSE(LauncherMenuScreenIsCounting());
  EXPECT_EQ(exit.reason, kLauncherMenuExitStartVM);
  EXPECT_EQ(exit.vm, 1u);

  // Any key stops countdown; Esc/Backspace do not close launcher; action opens
  // sub-screen and resumes cleanly.
  g_fake_now_us = 1000000;
  ASSERT_TRUE(ScreenStackShow(&stack, LauncherMenuScreenOpen(&cfg)));
  EXPECT_TRUE(LauncherMenuScreenIsCounting());
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEsc, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackIsOpen(&stack));
  EXPECT_FALSE(LauncherMenuScreenIsCounting());

  // Move from BETA (index 1) down to Settings (action 0) and open it.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyDown, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "boot_delay");

  // Back returns to launcher and calls on_action_resume.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyBackspace, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vms");
  EXPECT_EQ(ctx.last_resumed_action, 0u);

  // When on_action_resume returns ScreenClose(), launcher exits with action.
  ctx.should_close_on_resume = true;
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyBackspace, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(exit.reason, kLauncherMenuExitAction);
  EXPECT_EQ(exit.action, 0u);
}

TEST(UIVMMemoryScreenTest, LabelsPagedAboveLimitAndSelectsClosestPreset) {
  char label[kVMMemoryLabelLength + 1] = {};
  VMMemoryFormat(128, 128u * 1024u, label, sizeof(label));
  EXPECT_STREQ(label, "128K");
  VMMemoryFormat(256, 128u * 1024u, label, sizeof(label));
  EXPECT_STREQ(label, "256K (paged)");
  VMMemoryFormat(
      640, Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE, label, sizeof(label));
  EXPECT_STREQ(label, "640K");

  // Hand-edited 300K maps to closest preset (256K).
  uint16_t memory_kb = 300;
  ScreenStack stack = {};
  const VMMemoryScreenConfig cfg = {
      .chosen = &memory_kb,
      .direct_memory_limit_bytes = 128u * 1024u,
      .hint = "MemHint",
  };
  ASSERT_TRUE(ScreenStackShow(&stack, VMMemoryScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_memory");
  EXPECT_STREQ(ScreenStackHint(&stack), "MemHint");
  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_NE(
      RowChars(box.text[2], box.columns).find("256K (paged)"),
      std::string::npos);
  EXPECT_EQ(box.text[2].attrs[2], kBoxAttrSelected);

  // Move down to 384K and select.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyDown, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(memory_kb, 384u);
}

TEST(UIVMVideoAdapterScreenTest, SelectsInitialAdapterAndWritesChoice) {
  YVideoAdapter adapter = Y_VIDEO_ADAPTER_MDA;
  ScreenStack stack = {};
  const VMVideoAdapterScreenConfig cfg = {
      .chosen = &adapter,
      .hint = nullptr,
  };
  ASSERT_TRUE(ScreenStackShow(&stack, VMVideoAdapterScreenOpen(&cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_video_adapter");
  EXPECT_STREQ(ScreenStackHint(&stack), kListBoxHint);
  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  EXPECT_EQ(box.text[2].attrs[2], kBoxAttrSelected);

  // Move up to CGA and select.
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyUp, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(adapter, Y_VIDEO_ADAPTER_CGA);
}

TEST(UIVMFloppyTypeScreenTest, HandlesOptionalDisabledAndDriveTypes) {
  // Without is_present (FD1): no Disabled row.
  YFDCDriveType type = Y_FDC_DRIVE_TYPE_360KB;
  ScreenStack stack = {};
  const VMFloppyTypeScreenConfig fd1_cfg = {
      .chosen = &type,
      .is_present = nullptr,
      .hint = nullptr,
  };
  ASSERT_TRUE(ScreenStackShow(&stack, VMFloppyTypeScreenOpen(&fd1_cfg)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "vm_floppy_type");
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyDown, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_EQ(type, Y_FDC_DRIVE_TYPE_720KB);

  // With is_present (FD2): Disabled row at index 0.
  bool is_present = true;
  const VMFloppyTypeScreenConfig fd2_cfg = {
      .chosen = &type,
      .is_present = &is_present,
      .hint = "FloppyHint",
  };
  ASSERT_TRUE(ScreenStackShow(&stack, VMFloppyTypeScreenOpen(&fd2_cfg)));
  EXPECT_STREQ(ScreenStackHint(&stack), "FloppyHint");
  // Currently at 720KB (row 2): move up twice to Disabled (row 0).
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyUp, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyUp, .is_pressed = true}));
  EXPECT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
  EXPECT_FALSE(is_present);
}

}  // namespace
