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

// Ask question, clearing *is_confirmed on open and setting it to true if the
// action is selected before going back. question (along with its strings) and
// is_confirmed must outlive the screen.
ScreenResult QuestionScreenOpen(const Question* question, bool* is_confirmed);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_QUESTION_SCREEN_H
