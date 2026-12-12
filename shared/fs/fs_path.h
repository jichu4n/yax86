// Pure path and filename helpers for FAT paths on an SD card, with no storage
// or FatFs dependency.
//
// Paths are FatFs's, without a leading slash: "" is the card's root, and
// "yax86/vm/DOS330" a folder two down. Long filenames are supported up to 255
// characters (CP437) and paths up to 259 characters (matching Windows MAX_PATH
// with its terminator). FAT ignores case, so two paths differing only in ASCII
// case name the same file.
#ifndef YAX86_SHARED_FS_FS_PATH_H
#define YAX86_SHARED_FS_FS_PATH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  kFSMaxName = 255,
  kFSMaxPath = 259,
  // The longest name the runtime gives a VM folder it makes: 8.3's name, with
  // no extension.
  kFSMaxFolderName = 8,
};

// Copy a path, cut to kFSMaxPath.
void FSCopyPath(const char* from, char to[kFSMaxPath + 1]);

// Whether two paths name the same file (case-insensitive ASCII).
bool FSIsSamePath(const char* a, const char* b);

// Whether path is a file or folder inside folder, at any depth.
bool FSIsInFolder(const char* path, const char* folder);

// The folder a path is in: "yax86/vm/dos330" for "yax86/vm/dos330/hd1.img",
// "" for a file at the root.
void FSFolderOf(const char* path, char folder[kFSMaxPath + 1]);

// A name in a folder, "" being the root. Returns false if it would not fit.
bool FSJoin(const char* folder, const char* name, char path[kFSMaxPath + 1]);

// Write path, from the card's root, as a file in folder would name it - a
// configuration file, say: relative to folder, climbing out with "..", when
// the two share a folder from the root, and from the root with a leading /
// when they share none - a path under `yax86` stays relative when the file
// moves within it. Original case is preserved. Returns false if it would not
// fit.
bool FSRelativePath(
    const char* folder, const char* path, char out[kFSMaxPath + 2]);

// Resolve path against folder, both without a leading slash, into resolved: a
// path with a leading / starts at the card's root instead, and "." and ".."
// are followed. Returns false if the result would not fit, or climbs above the
// root.
bool FSResolvePath(
    const char* folder, const char* path, char resolved[kFSMaxPath + 1]);

// Shorten name to at most max_chars characters into out (which must hold at
// least max_chars + 1 bytes), preserving its case. When name is longer than
// max_chars, cuts in the middle with '~', keeping its start and end so names
// differing near the end stay distinct.
void FSShortenName(const char* name, char* out, uint8_t max_chars);

// Whether c can be in the name of a folder the runtime makes: a letter, a
// digit, - or _. Other characters FAT allows are left out, so that a name
// typed on the keyboard is one a computer takes as well.
bool FSIsFolderNameCharacter(char c);

// Whether name is one DOS gives a device - CON, LPT1 and the rest - which DOS
// cannot open a file or folder as.
bool FSIsDeviceName(const char* name);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_FS_FS_PATH_H
