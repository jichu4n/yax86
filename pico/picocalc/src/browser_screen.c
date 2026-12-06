#include "browser_screen.h"

#include <stdbool.h>
#include <stddef.h>

#include "disk_image.h"
#include "display.h"
#include "floppy.h"
#include "list_box.h"

extern const Screen kBrowserScreen;

static FileBrowser g_browser;
// The list box: the entry selected, and whether it is out of date.
static ListBox g_list_box;
// Where the image selected goes, the parent's.
static char* g_path;
static uint32_t* g_size;

static bool EnsureCardMounted(void) {
  return DiskImageMountCard() == kDiskImageOpen;
}

ScreenResult BrowserScreenOpen(
    FileBrowserImages images, const char* folder, const char* current,
    const char* const in_drives[kNumFloppyDrives], char path[kFSMaxPath + 1],
    uint32_t* size) {
  g_browser.images = images;
  g_browser.current = current;
  g_browser.ensure_mounted = EnsureCardMounted;
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    g_browser.in_drives[drive] = in_drives != NULL ? in_drives[drive] : NULL;
  }
  g_path = path;
  g_size = size;
  g_path[0] = '\0';
  g_list_box.selected = FileBrowserOpen(&g_browser, folder);
  return ScreenOpen(&kBrowserScreen);
}

ScreenResult BrowserScreenReopen(void) {
  g_path[0] = '\0';
  return ScreenOpen(&kBrowserScreen);
}

// Open the selected entry: a folder to look in, or an image, which is the
// parent's.
static ScreenResult OpenEntry(void) {
  uint8_t selected = g_list_box.selected;
  char path[kFSMaxPath + 1];
  uint32_t size = 0;
  switch (FileBrowserSelect(&g_browser, &selected, path, &size)) {
    case kFileBrowserNothing:
      return ScreenStays();
    case kFileBrowserOpenedFolder:
      g_list_box.selected = selected;
      g_list_box.is_dirty = true;
      return ScreenStays();
    case kFileBrowserSelectedImage:
      break;
  }
  FSCopyPath(path, g_path);
  *g_size = size;
  return ScreenBack();
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(
      &g_list_box, event, FileBrowserNumEntries(&g_browser))) {
    case kListBoxActionMoved:
      FileBrowserScrollTo(&g_browser, g_list_box.selected);
      return ScreenStays();
    case kListBoxActionSelect:
      return OpenEntry();
    case kListBoxActionBack:
      // Backspace goes up a folder, until the card's root.
      if (event.key == kUIKeyBackspace && !FileBrowserIsAtRoot(&g_browser)) {
        g_list_box.selected = FileBrowserUp(&g_browser);
        g_list_box.is_dirty = true;
        return ScreenStays();
      }
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void OnDraw(DisplayBox* box) {
  FileBrowserDraw(&g_browser, box, g_list_box.selected);
}

static const char* Hint(void) {
  return "\x18\x19=Move  Enter=Open  Backspace=Up a folder  Esc=Back";
}

static const char* PageName(void) { return "browse"; }

const Screen kBrowserScreen = {
    .on_key = OnKey,
    .on_draw = OnDraw,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
