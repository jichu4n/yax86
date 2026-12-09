#include "shared/ui/ui_hints.h"

#include <stddef.h>
#include <stdio.h>

static const UIKeyNames kDefaultKeyNames = {
    .select = "Enter",
    .confirm = "Enter",
    .back = "Esc",
    .cancel = "Esc",
    .erase = "Backspace",
    .up = "Backspace",
    .dismiss = "Enter/Esc",
};

static const char* const kDefaultHints[kNumUIHints] = {
    [kUIHintList] = "\x18\x19=Move  Enter=Select  Esc=Back",
    [kUIHintLauncher] = "\x18\x19=Move  Enter=Select",
    [kUIHintMenu] = "\x18\x19=Move  Enter=Select  Esc=Close",
    [kUIHintBrowser] = "\x18\x19=Move  Enter=Open  Backspace=Up  Esc=Cancel",
    [kUIHintDismiss] = "Enter/Esc=Back",
    [kUIHintForm] = "\x18\x19=Move  Enter=Select  Esc=Cancel",
    [kUIHintFormName] = "Type name  \x18\x19=Move  Backspace=Erase  Esc=Cancel",
    [kUIHintRename] = "Enter=Rename  Backspace=Erase  Esc=Cancel",
    [kUIHintClone] = "Enter=Clone  Backspace=Erase  Esc=Cancel",
    [kUIHintConfirm] = "Enter=OK  Backspace=Erase  Esc=Cancel",
    [kUIHintDisconnect] = "Enter=Disconnect",
};

static const UIHints* g_hints;

static const char* KeyOrDefault(const char* name, const char* fallback) {
  return name != NULL ? name : fallback;
}

void UIHintsSetKeyNames(const UIKeyNames* names, UIHints* storage) {
  if (names == NULL || storage == NULL) {
    g_hints = NULL;
    return;
  }
  const char* select = KeyOrDefault(names->select, kDefaultKeyNames.select);
  const char* confirm = KeyOrDefault(names->confirm, kDefaultKeyNames.confirm);
  const char* back = KeyOrDefault(names->back, kDefaultKeyNames.back);
  const char* cancel = KeyOrDefault(names->cancel, kDefaultKeyNames.cancel);
  const char* erase = KeyOrDefault(names->erase, kDefaultKeyNames.erase);
  const char* up = KeyOrDefault(names->up, kDefaultKeyNames.up);
  const char* dismiss = KeyOrDefault(names->dismiss, kDefaultKeyNames.dismiss);

  snprintf(
      storage->text[kUIHintList], sizeof(storage->text[kUIHintList]),
      "\x18\x19=Move  %s=Select  %s=Back", select, back);
  snprintf(
      storage->text[kUIHintLauncher], sizeof(storage->text[kUIHintLauncher]),
      "\x18\x19=Move  %s=Select", select);
  snprintf(
      storage->text[kUIHintMenu], sizeof(storage->text[kUIHintMenu]),
      "\x18\x19=Move  %s=Select  %s=Close", select, back);
  snprintf(
      storage->text[kUIHintBrowser], sizeof(storage->text[kUIHintBrowser]),
      "\x18\x19=Move  %s=Open  %s=Up  %s=Cancel", select, up, cancel);
  snprintf(
      storage->text[kUIHintDismiss], sizeof(storage->text[kUIHintDismiss]),
      "%s=Back", dismiss);
  snprintf(
      storage->text[kUIHintForm], sizeof(storage->text[kUIHintForm]),
      "\x18\x19=Move  %s=Select  %s=Cancel", select, cancel);
  snprintf(
      storage->text[kUIHintFormName], sizeof(storage->text[kUIHintFormName]),
      "Type name  \x18\x19=Move  %s=Erase  %s=Cancel", erase, cancel);
  snprintf(
      storage->text[kUIHintRename], sizeof(storage->text[kUIHintRename]),
      "%s=Rename  %s=Erase  %s=Cancel", confirm, erase, cancel);
  snprintf(
      storage->text[kUIHintClone], sizeof(storage->text[kUIHintClone]),
      "%s=Clone  %s=Erase  %s=Cancel", confirm, erase, cancel);
  snprintf(
      storage->text[kUIHintConfirm], sizeof(storage->text[kUIHintConfirm]),
      "%s=OK  %s=Erase  %s=Cancel", confirm, erase, cancel);
  snprintf(
      storage->text[kUIHintDisconnect],
      sizeof(storage->text[kUIHintDisconnect]), "%s=Disconnect", select);

  g_hints = storage;
}

const char* UIHintText(UIHint hint) {
  const UIHint clamped = hint < kNumUIHints ? hint : kUIHintList;
  return g_hints != NULL ? g_hints->text[clamped] : kDefaultHints[clamped];
}
