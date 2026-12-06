#include "shared/ui/question_screen.h"

#include <stddef.h>

#include "shared/ui/box.h"
#include "shared/ui/list_box.h"

typedef enum QuestionItem {
  kQuestionCancel = 0,
  kQuestionAction,
  kNumQuestionItems,
} QuestionItem;

extern const Screen kQuestionScreen;

static const Question* g_question;
static const char* g_hint;
// Where the answer goes, the parent's.
static bool* g_is_confirmed;
// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;

ScreenResult QuestionScreenOpen(
    const Question* question, const char* hint, bool* is_confirmed) {
  g_question = question;
  g_hint = hint != NULL ? hint : kListBoxHint;
  g_is_confirmed = is_confirmed;
  *g_is_confirmed = false;
  g_list_box.selected = kQuestionCancel;
  return ScreenOpen(&kQuestionScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(&g_list_box, event, kNumQuestionItems)) {
    case kListBoxActionSelect:
      *g_is_confirmed = g_list_box.selected == kQuestionAction;
      return ScreenBack();
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void OnDraw(Box* box) {
  const BoxItem items[kNumQuestionItems] = {
      [kQuestionCancel] = {"Cancel", false},
      [kQuestionAction] = {g_question->action, false},
  };
  ListBoxDrawItems(
      box, g_question->title, &g_question->question, 1, items,
      kNumQuestionItems, g_list_box.selected, false);
}

static const char* Hint(void) { return g_hint; }

static const char* PageName(void) { return g_question->page_name; }

const Screen kQuestionScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = NULL,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
