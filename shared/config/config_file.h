// Reader and surgical updater for logfmt configuration files on a mounted
// FatFs volume: lines of key=value pairs, any number to a line, with '#'
// starting a comment after leading whitespace or after a value.
//
//   # Settings for the whole card
//   boot_default=DOS330
//   boot_delay=5 # seconds
//
// A file is read whole, handing each pair to a caller callback, and updated
// atomically by setting keys to new values while leaving comments, other pairs
// and line endings as they were. Both reading and updating share one
// tokenizer: tabs count as spaces, a leading UTF-8 BOM is stripped, spaces
// around '=' are accepted, and keys are matched case-insensitively.
#ifndef YAX86_SHARED_CONFIG_CONFIG_FILE_H
#define YAX86_SHARED_CONFIG_CONFIG_FILE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // The longest file read or written.
  kConfigFileMaxBytes = 2048,
  // The longest problem described.
  kConfigFileProblemLength = 60,
  // The most settings one update sets.
  kConfigFileMaxSettings = 32,
};

// What a file's pairs are handed to, one at a time. Returns false, with the
// problem described, at one that is not understood.
typedef bool (*ConfigFileTakePair)(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]);

typedef enum ConfigFileResult {
  kConfigFileOk = 0,
  // No card, or no file at the path: for the caller to take as defaults.
  kConfigFileMissing,
  // The file could not be read, or has a line that is not understood.
  kConfigFileProblem,
} ConfigFileResult;

// A key to set, and its new value, written quoted if logfmt needs it to be -
// or NULL to remove the key's pairs, and with them a line left with nothing
// else on it.
typedef struct ConfigFileSetting {
  // Configuration key name.
  const char* key;
  // Replacement value, or NULL to remove the key's pairs.
  const char* value;
} ConfigFileSetting;

// Read the file at path on the mounted FatFs volume, handing each pair to take
// in the order written (with ASCII uppercase in keys folded to lowercase).
// Malformed lines and rejected pairs are skipped so later valid lines are
// still read; anything but kConfigFileOk comes with problem described - one in
// a line naming the first line that failed, "line 2: ...".
ConfigFileResult ConfigFileRead(
    const char* path, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]);

// Set each key to its value in the file at path on the mounted FatFs volume,
// creating the file if there is none, for up to kConfigFileMaxSettings
// settings. Every existing pair matching a key (case-insensitively) takes the
// new value where it stands, a key with no pair gains a line at the end, and a
// NULL value removes the pair and drops any line left blank. A leading UTF-8
// BOM is stripped; comments, untouched pairs, and CRLF vs LF line endings are
// preserved. The new file is written in full beside the old, with the
// extension ".new", before taking its place, so a write cut short leaves the
// old one. Returns false, with problem described, if the file could not be
// read, would be longer than kConfigFileMaxBytes, or could not be written.
bool ConfigFileUpdate(
    const char* path, const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_CONFIG_CONFIG_FILE_H
