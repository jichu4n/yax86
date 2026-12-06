// A question before doing something that cannot be taken back, such as
// resetting the VM: a box with the question, and two items, Cancel and the
// action. Cancel is selected when it opens.
//
// It only asks. Selecting the action notes the answer and goes back, and the
// screen that opened it carries the action out. Cancel, Esc and Backspace go
// back without noting anything.
#ifndef YAX86_SHARED_UI_QUESTION_SCREEN_H
#define YAX86_SHARED_UI_QUESTION_SCREEN_H

#include <stdbool.h>

#include "shared/ui/screen.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// What a question asks, and how it shows.
typedef struct Question {
  // The box's title, such as "Reset".
  const char* title;
  // The question, such as "Reset the VM?".
  const char* question;
  // The action's item, such as "Reset".
  const char* action;
  // The page's name, as the report gives it, such as "reset".
  const char* page_name;
} Question;

typedef struct QuestionScreenConfig {
  // The question to ask. Must outlive the screen, along with its strings.
  const Question* question;
  // Status-row key legend, or NULL for kListBoxHint. Must outlive the screen
  // if non-NULL.
  const char* hint;
  // Cleared on open, and set to true if the action is selected before going
  // back. Must outlive the screen.
  bool* is_confirmed;
} QuestionScreenConfig;

// Ask config->question (config itself may live on the stack; its pointed-to
// objects must outlive the screen).
ScreenResult QuestionScreenOpen(const QuestionScreenConfig* config);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_QUESTION_SCREEN_H
