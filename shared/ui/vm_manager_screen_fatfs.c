#include "shared/ui/vm_manager_screen_fatfs.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/util.h"
#include "shared/ui/box.h"
#include "shared/ui/list_box.h"
#include "shared/ui/vm_config_screen_fatfs.h"
#include "shared/ui/vm_screen_fatfs.h"

static const BoxItem kNewVMRow = {"New VM", true};

extern const Screen kVMManagerScreen;

// What the screens under Manage VMs share.
static VMManager g_vm_manager;
// The list box: the item selected, and whether it is out of date.
static ListBox g_list_box;
// The row at the top of the list.
static uint8_t g_top;

// The rows: a VM each, then New VM, after a line if there are any VMs.
static uint8_t NumRows(void) {
  return (uint8_t)(g_vm_manager.config.vms->num_vms +
                   (g_vm_manager.config.vms->num_vms > 0 ? 2 : 1));
}

// Keep the selected item among the rows.
static void ScrollToSelected(void) {
  uint8_t row = g_list_box.selected;
  if (g_vm_manager.config.vms->num_vms > 0 &&
      g_list_box.selected >= g_vm_manager.config.vms->num_vms) {
    ++row;
  }
  ListBoxScrollTo(row, &g_top);
}

// Show the list from its top, with the item at index selected.
static void ShowSelected(uint8_t index) {
  g_top = 0;
  g_list_box.selected = index;
  g_list_box.is_dirty = true;
  ScrollToSelected();
}

ScreenResult VMManagerScreenOpen(const VMManagerConfig* config) {
  g_vm_manager = (VMManager){
      .config = *config,
  };
  ShowSelected(0);
  return ScreenOpen(&kVMManagerScreen);
}

static ScreenResult OnKey(UIKeyEvent event) {
  const uint8_t num_items = (uint8_t)(g_vm_manager.config.vms->num_vms + 1);
  switch (ListBoxHandleKeyEvent(&g_list_box, event, num_items)) {
    case kListBoxActionMoved:
      ScrollToSelected();
      return ScreenStays();
    case kListBoxActionSelect:
      if (g_list_box.selected == g_vm_manager.config.vms->num_vms) {
        return VMConfigScreenOpenNew(&g_vm_manager);
      }
      return VMScreenOpen(&g_vm_manager, g_list_box.selected);
    case kListBoxActionBack:
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

// Back from a VM's page or New VM, with the list shown from its top again
// and the item that opened them selected. After the card changed, read the
// VMs afresh, and select the VM the change named instead, or the first if
// it is not there, showing its page too if it said so. The settings are not
// read again: what changes them, a rename or delete of the default VM,
// updates them as it saves them.
static Y_NOINLINE ScreenResult OnResume(void) {
  if (!g_vm_manager.did_change) {
    ShowSelected(g_list_box.selected);
    return ScreenStays();
  }
  g_vm_manager.did_change = false;
  if (g_vm_manager.config.refresh_vms != NULL) {
    g_vm_manager.config.refresh_vms(
        g_vm_manager.config.vms, g_vm_manager.config.context);
  } else {
    VMListFatFsRead(g_vm_manager.config.vms);
  }
  const uint8_t index =
      VMListFind(g_vm_manager.config.vms, g_vm_manager.to_select);
  const bool was_found = index < g_vm_manager.config.vms->num_vms;
  ShowSelected(was_found ? index : 0);
  if (g_vm_manager.should_show_vm && was_found) {
    return VMScreenOpen(&g_vm_manager, index);
  }
  return ScreenStays();
}

// The VMs in yax86/vm, a row each, then New VM after a line if there are
// any, with arrows on the border where there are more above or below.
static void OnDraw(Box* box) {
  const VMList* vms = g_vm_manager.config.vms;
  BoxPlace(box, kListBoxNarrowColumns, kListBoxRows + 2);
  BoxEdgeRow(&box->text[0], box->columns, true, "Manage VMs");
  for (uint8_t i = 0; i < kListBoxRows; ++i) {
    BoxTextRow* row = &box->text[1 + i];
    const uint8_t index = (uint8_t)(g_top + i);
    if (index >= NumRows()) {
      BoxBlankRow(row, box->columns);
    } else if (index < vms->num_vms) {
      const BoxItem item = {vms->vms[index].name, true};
      BoxItemRow(row, box->columns, &item, index == g_list_box.selected);
    } else if (vms->num_vms > 0 && index == vms->num_vms) {
      BoxSeparatorRow(row, box->columns);
    } else {
      BoxItemRow(
          row, box->columns, &kNewVMRow, g_list_box.selected == vms->num_vms);
    }
  }
  BoxEdgeRow(&box->text[kListBoxRows + 1], box->columns, false, NULL);
  ListBoxDrawScrollArrows(box, g_top, NumRows());
}

static const char* Hint(void) {
  return g_vm_manager.config.list_hint != NULL ? g_vm_manager.config.list_hint
                                               : kListBoxHint;
}

static const char* PageName(void) { return "vm_manager"; }

const Screen kVMManagerScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .on_resume = OnResume,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
