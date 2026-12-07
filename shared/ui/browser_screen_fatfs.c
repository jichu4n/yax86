#include "shared/ui/browser_screen_fatfs.h"

#include <stdbool.h>
#include <stddef.h>

#include "shared/ui/list_box.h"

const char kBrowserScreenDefaultHint[] =
    "\x18\x19=Move  Enter=Open  Backspace=Up a folder  Esc=Back";

extern const Screen kBrowserScreen;

// Caller-owned FileBrowser storage configured at startup, plus per-open state.
static FileBrowser* g_browser;
static const char* g_hint;
static ListBox g_list_box;
static char* g_path;
static uint32_t* g_size;

void BrowserScreenSetStorage(
    FileBrowser* browser, bool (*ensure_mounted)(void)) {
  g_browser = browser;
  g_browser->ensure_mounted = ensure_mounted;
}

bool BrowserScreenEnsureMounted(void) {
  if (g_browser == NULL || g_browser->ensure_mounted == NULL) {
    return true;
  }
  return g_browser->ensure_mounted();
}

ScreenResult BrowserScreenOpen(const BrowserScreenConfig* config) {
  g_hint = config->hint != NULL ? config->hint : kBrowserScreenDefaultHint;
  g_path = config->path;
  g_size = config->size;
  g_browser->images = config->images;
  g_browser->current = config->current;
  for (uint8_t drive = 0; drive < kNumFloppyDrives; ++drive) {
    g_browser->in_drives[drive] =
        config->in_drives != NULL ? config->in_drives[drive] : NULL;
  }
  g_path[0] = '\0';
  g_list_box.selected = FileBrowserOpen(g_browser, config->folder);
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
  switch (FileBrowserSelect(g_browser, &selected, path, &size)) {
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
  if (g_size != NULL) {
    *g_size = size;
  }
  return ScreenBack();
}

static ScreenResult OnKey(UIKeyEvent event) {
  switch (ListBoxHandleKeyEvent(
      &g_list_box, event, FileBrowserNumEntries(g_browser))) {
    case kListBoxActionMoved:
      FileBrowserScrollTo(g_browser, g_list_box.selected);
      return ScreenStays();
    case kListBoxActionSelect:
      return OpenEntry();
    case kListBoxActionBack:
      // Backspace goes up a folder, until the card's root.
      if (event.key == kUIKeyBackspace && !FileBrowserIsAtRoot(g_browser)) {
        g_list_box.selected = FileBrowserUp(g_browser);
        g_list_box.is_dirty = true;
        return ScreenStays();
      }
      return ScreenBack();
    default:
      return ScreenStays();
  }
}

static void OnDraw(Box* box) {
  FileBrowserDraw(g_browser, box, g_list_box.selected);
}

static const char* Hint(void) { return g_hint; }

static const char* PageName(void) { return "browse"; }

const Screen kBrowserScreen = {
    .on_key = OnKey,
    .on_tick = NULL,
    .on_draw = OnDraw,
    .on_resume = NULL,
    .hint = Hint,
    .page_name = PageName,
    .is_dirty = &g_list_box.is_dirty,
};
