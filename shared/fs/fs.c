#include "shared/fs/fs.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum {
  // How deep a folder copy or delete goes: folders in folders.
  kMaxDepth = 4,
};

bool FSExists(const char* path) {
  FILINFO info;
  return f_stat(path, &info) == FR_OK;
}

bool FSFileSize(const char* path, uint32_t* size) {
  FILINFO info;
  if (f_stat(path, &info) != FR_OK || (info.fattrib & AM_DIR)) {
    return false;
  }
  *size = (uint32_t)info.fsize;
  return true;
}

FRESULT FSFreeSpace(uint64_t* free_bytes, uint32_t* cluster_size) {
  DWORD free_clusters = 0;
  FATFS* fs = NULL;
  const FRESULT result = f_getfree("", &free_clusters, &fs);
  if (result != FR_OK) {
    return result;
  }
  const uint32_t bytes_per_cluster = (uint32_t)fs->csize * FF_MIN_SS;
  if (cluster_size != NULL) {
    *cluster_size = bytes_per_cluster;
  }
  if (free_bytes != NULL) {
    *free_bytes = (uint64_t)free_clusters * bytes_per_cluster;
  }
  return FR_OK;
}

const char* FSDescribeResult(FRESULT result) {
  switch (result) {
    case FR_DENIED:
      return "the card is full";
    case FR_EXIST:
      return "it is already there";
    case FR_NO_FILE:
    case FR_NO_PATH:
      return "it is not there";
    case FR_WRITE_PROTECTED:
      return "the card is locked";
    case FR_INVALID_NAME:
      return "a path would be too long";
    default:
      return "the card failed";
  }
}

static FRESULT ListFolderWithInfo(
    const char* path, FILINFO* info, FSVisit visit, void* context) {
  DIR dir;
  FRESULT result = f_opendir(&dir, path);
  if (result != FR_OK) {
    return result;
  }
  while ((result = f_readdir(&dir, info)) == FR_OK && info->fname[0] != '\0') {
    if (strcmp(info->fname, ".") == 0 || strcmp(info->fname, "..") == 0) {
      continue;
    }
    if (!visit(info, context)) {
      break;
    }
  }
  f_closedir(&dir);
  return result;
}

FRESULT FSListFolder(const char* path, FSVisit visit, void* context) {
  FILINFO info;
  return ListFolderWithInfo(path, &info, visit, context);
}

// ============================================================================
// Whole folders
// ============================================================================

// A walk over a folder, at any depth: one at a time. Its paths are added to as
// it goes down a folder and put back as it comes up, so a level costs the
// stack only its lengths - the paths are too long to keep a pair of each.
typedef struct Walk {
  // Current source path (or target path for size/delete).
  char from[kFSMaxPath + 1];
  // Current destination path for folder copies.
  char to[kFSMaxPath + 1];
  // Transfer buffer and progress state for folder copies.
  FSTransfer* transfer;
  // A file directly in the folder deleted last, or NULL.
  const char* last;
  // The first failure, which stops the walk.
  FRESULT result;
  // Accumulated byte count for FSFolderSize() / FSFolderAllocatedSize().
  uint64_t size;
  // Cluster size for FSFolderAllocatedSize(), or 0 for raw byte totals.
  uint32_t cluster_size;
  // Shared directory entry buffer so recursive walks keep FILINFO off the
  // stack; each visitor consumes info before recursing.
  FILINFO info;
} Walk;

static Walk g_walk;

// A level of the walk: the folder's paths are g_walk's, this long.
typedef struct Level {
  // Length of g_walk.from at this directory level.
  uint16_t from_length;
  // Length of g_walk.to at this directory level.
  uint16_t to_length;
  // Current nesting depth (0 at the starting folder).
  uint8_t depth;
} Level;

// Add a name to the end of a path, after a slash, returning the new length, or
// 0 if it would not fit.
static uint16_t Append(char* path, uint16_t length, const char* name) {
  const int written =
      snprintf(&path[length], kFSMaxPath + 1 - length, "/%s", name);
  if (written < 0 || length + written > kFSMaxPath) {
    path[length] = '\0';
    return 0;
  }
  return (uint16_t)(length + written);
}

static uint64_t RoundUpToCluster(uint64_t bytes, uint32_t cluster_size) {
  if (cluster_size == 0 || bytes == 0) {
    return bytes;
  }
  return ((bytes + cluster_size - 1) / cluster_size) * cluster_size;
}

static bool AddSize(const FILINFO* info, void* context) {
  const Level* level = context;
  if (!(info->fattrib & AM_DIR)) {
    g_walk.size += RoundUpToCluster(info->fsize, g_walk.cluster_size);
    return true;
  }
  g_walk.size += g_walk.cluster_size;
  Level below = {
      .from_length = Append(g_walk.from, level->from_length, info->fname),
      .depth = (uint8_t)(level->depth + 1),
  };
  if (below.from_length != 0 && below.depth <= kMaxDepth) {
    ListFolderWithInfo(g_walk.from, &g_walk.info, AddSize, &below);
  }
  g_walk.from[level->from_length] = '\0';
  return true;
}

uint64_t FSFolderSize(const char* path) {
  g_walk = (Walk){0};
  FSCopyPath(path, g_walk.from);
  Level top = {.from_length = (uint16_t)strlen(g_walk.from)};
  ListFolderWithInfo(g_walk.from, &g_walk.info, AddSize, &top);
  return g_walk.size;
}

uint64_t FSFolderAllocatedSize(const char* path, uint32_t cluster_size) {
  g_walk = (Walk){.size = cluster_size, .cluster_size = cluster_size};
  FSCopyPath(path, g_walk.from);
  Level top = {.from_length = (uint16_t)strlen(g_walk.from)};
  ListFolderWithInfo(g_walk.from, &g_walk.info, AddSize, &top);
  return g_walk.size;
}

static FRESULT CopyFile(
    const char* from, const char* to, FSTransfer* transfer) {
  FIL in;
  FIL out;
  FRESULT result = f_open(&in, from, FA_READ);
  if (result != FR_OK) {
    return result;
  }
  result = f_open(&out, to, FA_WRITE | FA_CREATE_NEW);
  if (result != FR_OK) {
    f_close(&in);
    return result;
  }
  for (;;) {
    UINT read = 0;
    result = f_read(&in, transfer->buffer, transfer->buffer_size, &read);
    if (result != FR_OK || read == 0) {
      break;
    }
    UINT written = 0;
    result = f_write(&out, transfer->buffer, read, &written);
    if (result == FR_OK && written < read) {
      // FatFs writes short when the card is full.
      result = FR_DENIED;
    }
    if (result != FR_OK) {
      break;
    }
    transfer->done += read;
    if (transfer->progress != NULL) {
      transfer->progress(transfer->done, transfer->total);
    }
  }
  f_close(&in);
  const FRESULT closed = f_close(&out);
  return result != FR_OK ? result : closed;
}

static FRESULT WriteZeroBytes(FIL* out, uint32_t size, FSTransfer* transfer) {
  FRESULT result = FR_OK;
  uint32_t done = 0;
  while (result == FR_OK && done < size) {
    const uint32_t left = size - done;
    const UINT length =
        left < transfer->buffer_size ? left : transfer->buffer_size;
    UINT written = 0;
    result = f_write(out, transfer->buffer, length, &written);
    if (result == FR_OK && written < length) {
      // FatFs writes short when the card is full.
      result = FR_DENIED;
    }
    done += written;
    transfer->done += written;
    if (transfer->progress != NULL) {
      transfer->progress(transfer->done, transfer->total);
    }
  }
  return result;
}

FRESULT FSWriteZeros(const char* path, uint32_t size, FSTransfer* transfer) {
  memset(transfer->buffer, 0, transfer->buffer_size);
  FIL out;
  FRESULT result = f_open(&out, path, FA_WRITE | FA_CREATE_NEW);
  if (result != FR_OK) {
    return result;
  }
  result = WriteZeroBytes(&out, size, transfer);
  const FRESULT closed = f_close(&out);
  return result != FR_OK ? result : closed;
}

FRESULT FSAllocateBlankFile(
    const char* path, uint32_t size, uint32_t zero_bytes,
    FSTransfer* transfer) {
  memset(transfer->buffer, 0, transfer->buffer_size);
  FIL out;
  FRESULT result = f_open(&out, path, FA_WRITE | FA_CREATE_NEW);
  if (result != FR_OK) {
    return result;
  }
  result = f_expand(&out, size, 1);
  if (result == FR_OK) {
    const uint32_t to_zero = zero_bytes < size ? zero_bytes : size;
    result = WriteZeroBytes(&out, to_zero, transfer);
    if (result == FR_OK && to_zero < size) {
      transfer->done += size - to_zero;
      if (transfer->progress != NULL) {
        transfer->progress(transfer->done, transfer->total);
      }
    }
  } else if (result == FR_DENIED) {
    // No contiguous run large enough; fall back to writing zeros the whole way.
    result = WriteZeroBytes(&out, size, transfer);
  }
  const FRESULT closed = f_close(&out);
  return result != FR_OK ? result : closed;
}

static bool CopyEntry(const FILINFO* info, void* context) {
  const Level* level = context;
  Level below = {
      .from_length = Append(g_walk.from, level->from_length, info->fname),
      .to_length = Append(g_walk.to, level->to_length, info->fname),
      .depth = (uint8_t)(level->depth + 1),
  };
  if (below.from_length == 0 || below.to_length == 0 ||
      below.depth > kMaxDepth) {
    g_walk.result = FR_INVALID_NAME;
  } else if (info->fattrib & AM_DIR) {
    g_walk.result = f_mkdir(g_walk.to);
    if (g_walk.result == FR_OK) {
      const FRESULT listed =
          ListFolderWithInfo(g_walk.from, &g_walk.info, CopyEntry, &below);
      if (g_walk.result == FR_OK) {
        g_walk.result = listed;
      }
    }
  } else {
    g_walk.result = CopyFile(g_walk.from, g_walk.to, g_walk.transfer);
  }
  g_walk.from[level->from_length] = '\0';
  g_walk.to[level->to_length] = '\0';
  return g_walk.result == FR_OK;
}

static bool DeleteEntry(const FILINFO* info, void* context) {
  const Level* level = context;
  if (level->depth == 0 && g_walk.last != NULL &&
      FSIsSamePath(info->fname, g_walk.last)) {
    return true;
  }
  Level below = {
      .from_length = Append(g_walk.from, level->from_length, info->fname),
      .depth = (uint8_t)(level->depth + 1),
  };
  if (below.from_length == 0 || below.depth > kMaxDepth) {
    g_walk.result = FR_INVALID_NAME;
  } else {
    if (info->fattrib & AM_DIR) {
      const FRESULT listed =
          ListFolderWithInfo(g_walk.from, &g_walk.info, DeleteEntry, &below);
      if (g_walk.result == FR_OK) {
        g_walk.result = listed;
      }
    }
    if (g_walk.result == FR_OK) {
      g_walk.result = f_unlink(g_walk.from);
    }
  }
  g_walk.from[level->from_length] = '\0';
  return g_walk.result == FR_OK;
}

FRESULT FSDeleteFolder(const char* path, const char* last) {
  g_walk = (Walk){.last = last};
  FSCopyPath(path, g_walk.from);
  Level top = {.from_length = (uint16_t)strlen(g_walk.from)};
  FRESULT result =
      ListFolderWithInfo(g_walk.from, &g_walk.info, DeleteEntry, &top);
  if (g_walk.result != FR_OK) {
    return g_walk.result;
  }
  if (result == FR_OK && last != NULL &&
      Append(g_walk.from, top.from_length, last) != 0 &&
      FSExists(g_walk.from)) {
    result = f_unlink(g_walk.from);
  }
  g_walk.from[top.from_length] = '\0';
  if (result == FR_OK) {
    result = f_unlink(g_walk.from);
  }
  return result;
}

FRESULT FSCopyFolder(const char* from, const char* to, FSTransfer* transfer) {
  g_walk = (Walk){.transfer = transfer};
  FSCopyPath(from, g_walk.from);
  FSCopyPath(to, g_walk.to);
  FRESULT result = f_mkdir(g_walk.to);
  if (result != FR_OK) {
    return result;
  }
  Level top = {
      .from_length = (uint16_t)strlen(g_walk.from),
      .to_length = (uint16_t)strlen(g_walk.to),
  };
  result = ListFolderWithInfo(g_walk.from, &g_walk.info, CopyEntry, &top);
  if (g_walk.result != FR_OK) {
    result = g_walk.result;
  }
  if (result != FR_OK) {
    FSDeleteFolder(to, NULL);
  }
  return result;
}
