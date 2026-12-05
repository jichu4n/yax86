#include "shared/fs/fs_path.h"

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

// Names DOS gives its devices.
static const char* const kDeviceNames[] = {
    "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
    "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
    "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
};

// Case-insensitive ASCII prefix comparison using only ISO C99 libc
// (strncasecmp is POSIX and unavailable under strict -std=c99).
static bool EqualsIgnoreCaseN(const char* a, const char* b, size_t n) {
  for (size_t i = 0; i < n; ++i) {
    const unsigned char ca = (unsigned char)a[i];
    const unsigned char cb = (unsigned char)b[i];
    if (tolower(ca) != tolower(cb)) {
      return false;
    }
    if (ca == '\0') {
      return true;
    }
  }
  return true;
}

void FSCopyPath(const char* from, char to[kFSMaxPath + 1]) {
  snprintf(to, kFSMaxPath + 1, "%s", from);
}

bool FSIsSamePath(const char* a, const char* b) {
  for (; *a != '\0' && *b != '\0'; ++a, ++b) {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
      return false;
    }
  }
  return *a == *b;
}

bool FSIsInFolder(const char* path, const char* folder) {
  const size_t length = strlen(folder);
  return EqualsIgnoreCaseN(path, folder, length) && path[length] == '/';
}

void FSFolderOf(const char* path, char folder[kFSMaxPath + 1]) {
  FSCopyPath(path, folder);
  char* last_slash = strrchr(folder, '/');
  *(last_slash != NULL ? last_slash : folder) = '\0';
}

bool FSJoin(const char* folder, const char* name, char path[kFSMaxPath + 1]) {
  const int length =
      folder[0] == '\0' ? snprintf(path, kFSMaxPath + 1, "%s", name)
                        : snprintf(path, kFSMaxPath + 1, "%s/%s", folder, name);
  return length >= 0 && length <= kFSMaxPath;
}

bool FSResolvePath(
    const char* folder, const char* path, char resolved[kFSMaxPath + 1]) {
  uint16_t length = 0;
  if (path[0] == '/') {
    ++path;
  } else {
    for (const char* c = folder; *c != '\0'; ++c) {
      if (length == kFSMaxPath) {
        return false;
      }
      resolved[length++] = *c;
    }
  }
  while (*path != '\0') {
    const char* segment = path;
    uint16_t segment_length = 0;
    while (path[segment_length] != '\0' && path[segment_length] != '/') {
      ++segment_length;
    }
    path += segment_length;
    if (*path == '/') {
      ++path;
    }
    if (segment_length == 0 || (segment_length == 1 && segment[0] == '.')) {
      continue;
    }
    if (segment_length == 2 && segment[0] == '.' && segment[1] == '.') {
      if (length == 0) {
        return false;
      }
      while (length > 0 && resolved[length - 1] != '/') {
        --length;
      }
      if (length > 0) {
        // The slash before the segment taken off.
        --length;
      }
      continue;
    }
    if (length > 0) {
      if (length == kFSMaxPath) {
        return false;
      }
      resolved[length++] = '/';
    }
    for (uint16_t i = 0; i < segment_length; ++i) {
      if (length == kFSMaxPath) {
        return false;
      }
      resolved[length++] = segment[i];
    }
  }
  resolved[length] = '\0';
  return true;
}

static bool PutChar(char out[kFSMaxPath + 2], uint16_t* length, char c) {
  if (*length == kFSMaxPath + 1) {
    return false;
  }
  out[(*length)++] = c;
  return true;
}

bool FSRelativePath(
    const char* folder, const char* path, char out[kFSMaxPath + 2]) {
  // The folders the two have in common, from the root: path's last segment is
  // its file, never one of them.
  const char* f = folder;
  const char* p = path;
  uint8_t common = 0;
  while (*f != '\0') {
    uint16_t folder_length = 0;
    while (f[folder_length] != '\0' && f[folder_length] != '/') {
      ++folder_length;
    }
    uint16_t path_length = 0;
    while (p[path_length] != '\0' && p[path_length] != '/') {
      ++path_length;
    }
    if (p[path_length] != '/' || folder_length != path_length) {
      break;
    }
    uint16_t i = 0;
    while (i < folder_length &&
           toupper((unsigned char)f[i]) == toupper((unsigned char)p[i])) {
      ++i;
    }
    if (i < folder_length) {
      break;
    }
    ++common;
    f += folder_length;
    if (*f == '/') {
      ++f;
    }
    p += path_length + 1;
  }
  uint16_t length = 0;
  if (common == 0) {
    // Nothing in common: from the root.
    p = path;
    PutChar(out, &length, '/');
  } else if (*f != '\0') {
    // Up out of each of folder's segments left.
    for (const char* c = f;; ++c) {
      if (*c == '/' || *c == '\0') {
        if (!PutChar(out, &length, '.') || !PutChar(out, &length, '.') ||
            !PutChar(out, &length, '/')) {
          return false;
        }
      }
      if (*c == '\0') {
        break;
      }
    }
  }
  for (; *p != '\0'; ++p) {
    if (!PutChar(out, &length, (char)tolower((unsigned char)*p))) {
      return false;
    }
  }
  out[length] = '\0';
  return true;
}

bool FSIsFolderNameCharacter(char c) {
  return isalnum((unsigned char)c) || c == '-' || c == '_';
}

bool FSIsDeviceName(const char* name) {
  for (size_t i = 0; i < sizeof(kDeviceNames) / sizeof(kDeviceNames[0]); ++i) {
    if (FSIsSamePath(name, kDeviceNames[i])) {
      return true;
    }
  }
  return false;
}
