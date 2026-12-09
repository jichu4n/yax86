#include "shared/ui/vm_hard_disk_size_screen.h"

#include <stddef.h>
#include <stdio.h>

#include "shared/disk/hard_disk_geometry.h"
#include "shared/ui/box.h"
#include "shared/ui/list_box.h"
#include "shared/ui/ui_hints.h"

enum {
  // Maximum digits in kHardDiskMaxBlankMB (504).
  kMaxSizeDigits = 3,
};

extern const Screen kVMHardDiskSizeScreen;

static const VMManager* g_vm_manager;
// The list box, for whether it is out of date. It has no items to select.
static ListBox g_list_box;
// Output pointers owned by the parent drive configuration screen.
static uint32_t* g_size_bytes;
static bool* g_did_confirm;
// The size being typed, as decimal digits.
static char g_digits[kMaxSizeDigits + 1];
static uint8_t g_digits_length;

ScreenResult VMHardDiskSizeScreenOpen(
    const VMManager* vm_manager, uint32_t* size_bytes, bool* did_confirm) {
  g_vm_manager = vm_manager;
  g_size_bytes = size_bytes;
  g_did_confirm = did_confirm;
  *g_did_confirm = false;
  uint16_t initial_mb = kHardDiskDefaultBlankMB;
  if (*size_bytes != 0) {
    const uint16_t current_mb = HardDiskGeometryMegabytes(*size_bytes);
    if (current_mb >= kHardDiskMinBlankMB &&
        current_mb <= kHardDiskMaxBlankMB) {
      initial_mb = current_mb;
    }
  }
  const int length =
      snprintf(g_digits, sizeof(g_digits), "%u", (unsigned)initial_mb);
  g_digits_length =
      length > 0 && length <= kMaxSizeDigits ? (uint8_t)length : 0;
  return ScreenOpen(&kVMHardDiskSizeScreen);
}

static ScreenResult Confirm(void) {
  uint16_t megabytes = 0;
  for (uint8_t i = 0; i < g_digits_length; ++i) {
    megabytes = (uint16_t)(megabytes * 10 + (uint16_t)(g_digits[i] - '0'));
  }
  const uint32_t size_bytes = HardDiskGeometryBlankSizeForMB(megabytes);
  if (g_digits_length == 0 || size_bytes == 0) {
    char problem[kBoxMaxColumns + 1];
    snprintf(
        problem, sizeof(problem), "Enter a size from %u to %u MB",
        (unsigned)kHardDiskMinBlankMB, (unsigned)kHardDiskMaxBlankMB);
    VMManagerSetProblem(g_vm_manager, problem);
    return ScreenStays();
  }
  *g_size_bytes = size_bytes;
  *g_did_confirm = true;
  return ScreenBack();
}

static ScreenResult OnKey(UIKeyEvent event) {
  if (!event.is_pressed) {
    return ScreenStays();
  }
  switch (event.key) {
    case kUIKeyEnter:
      return Confirm();
    case kUIKeyEsc:
      return ScreenBack();
    case kUIKeyBackspace:
      if (g_digits_length > 0) {
        g_digits[--g_digits_length] = '\0';
        g_list_box.is_dirty = true;
      }
      return ScreenStays();
    case kUIKeyChar:
      if (event.character >= '0' && event.character <= '9' &&
          g_digits_length < kMaxSizeDigits) {
        g_digits[g_digits_length++] = event.character;
        g_digits[g_digits_length] = '\0';
        g_list_box.is_dirty = true;
      }
      return ScreenStays();
    default:
      return ScreenStays();
  }
}

// The size being typed, in a field marked as the item selected is, with a
// cursor after it while there is room.
static void OnDraw(Box* box) {
  char range_line[kListBoxNarrowColumns];
  snprintf(
      range_line, sizeof(range_line), "%u to %u MB.",
      (unsigned)kHardDiskMinBlankMB, (unsigned)kHardDiskMaxBlankMB);
  const char* const lines[] = {
      "Size in MB:",
      "",
      "",
      range_line,
  };
  ListBoxDrawItems(
      box, "New disk image", lines, sizeof(lines) / sizeof(lines[0]), NULL, 0,
      0, true);
  // The field, on the blank line: the box's edge, a blank row, then the
  // first line.
  BoxTextRow* row = &box->text[3];
  char field[kMaxSizeDigits + 1];
  for (uint8_t i = 0; i < kMaxSizeDigits; ++i) {
    field[i] = i < g_digits_length ? g_digits[i] : ' ';
  }
  if (g_digits_length < kMaxSizeDigits) {
    field[g_digits_length] = '_';
  }
  field[kMaxSizeDigits] = '\0';
  BoxPutText(row, box->columns, 3, field, kBoxAttrSelected);
  BoxPutText(row, box->columns, 3 + kMaxSizeDigits + 1, "MB", kBoxAttrText);
}

static const char* Hint(void) { return UIHintText(kUIHintConfirm); }

static const char* PageName(void) { return "vm_hard_disk_size"; }

const Screen kVMHardDiskSizeScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
