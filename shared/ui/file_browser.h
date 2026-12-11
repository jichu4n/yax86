// The file browser: the folders and disk images on a FatFs volume, a page of
// the menu for finding an image. It shows a folder, goes into folders and up
// out of them, and says which image was selected; what to do with it is its
// user's. Floppy drives, VM drive configuration and USB mass storage use it.
#ifndef YAX86_SHARED_UI_FILE_BROWSER_H
#define YAX86_SHARED_UI_FILE_BROWSER_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/disk/floppy.h"
#include "shared/fs/file_list.h"
#include "shared/fs/fs_path.h"
#include "shared/ui/box.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

// The images a browser lists: a floppy drive takes a floppy, a hard disk
// drive a hard disk, and USB either. Folders are listed whatever it is.
typedef enum FileBrowserImages {
  kFileBrowserFloppies = 0,
  kFileBrowserHardDisks,
  kFileBrowserEither,
} FileBrowserImages;

typedef struct FileBrowser {
  // The folder showing, holding one screen's window of entries.
  FileList list;
  FileBrowserImages images;
  // The image selected when a folder that holds it opens: the one in the
  // drive, or selected for it before. NULL or empty for none. The string is
  // its user's, and must stay as it is while the browser shows.
  const char* current;
  // The images in the floppy drives, which their rows say: in FD1, in FD2.
  // NULL for an empty drive, or when the browser is not finding a floppy for
  // a drive.
  const char* in_drives[kNumFloppyDrives];
  // Directory positions of in_drives[] found during the latest scan of the
  // current folder, so FileBrowserDraw() can label them without full names.
  uint16_t in_drive_dir_index[kNumFloppyDrives];
  bool has_in_drive[kNumFloppyDrives];
  // Optional callback called before each folder read to ensure the FatFs
  // volume is mounted and ready. NULL means the volume is already mounted.
  bool (*ensure_mounted)(void);
} FileBrowser;

// What selecting an entry did.
typedef enum FileBrowserSelection {
  // Nothing: no entry was selected.
  kFileBrowserNothing = 0,
  // A folder, or the folder above, opened, and *selected is now the entry
  // to select in it.
  kFileBrowserOpenedFolder,
  // The folder changed under the window before the entry could be resolved;
  // the window was reread and *selected kept in bounds.
  kFileBrowserRefreshed,
  // An image was selected: path is where it is, and *size how long.
  kFileBrowserSelectedImage,
} FileBrowserSelection;

// Show folder, with the browser's current image selected if it is there.
// Returns the entry selected.
uint16_t FileBrowserOpen(FileBrowser* browser, const char* folder);

// Whether the browser is at the card's root, with no folder above.
bool FileBrowserIsAtRoot(const FileBrowser* browser);

// Show the folder above, with the folder just left selected. Returns that
// entry.
uint16_t FileBrowserUp(FileBrowser* browser);

// How many entries the folder showing has in all.
uint16_t FileBrowserNumEntries(const FileBrowser* browser);

// Open the entry at selected: a folder to look in, or an image, which is
// returned in path and size.
FileBrowserSelection FileBrowserSelect(
    FileBrowser* browser, uint16_t* selected, char path[kFSMaxPath + 1],
    uint32_t* size);

// Keep the entry at *selected among the browser's rows, rereading the folder
// when *selected moves past the current window and clamping *selected if the
// folder changed between scans.
void FileBrowserScrollTo(FileBrowser* browser, uint16_t* selected);

// The browser: the folder as the title, and a row for each entry that
// shows, with arrows on the border where there is more above or below.
void FileBrowserDraw(const FileBrowser* browser, Box* box, uint16_t selected);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_UI_FILE_BROWSER_H
