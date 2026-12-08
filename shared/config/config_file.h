// Pure parser and surgical updater for logfmt configuration files: lines of
// key=value pairs, any number to a line, with '#' starting a comment after
// leading whitespace or after a value.
//
//   # Settings for the whole card
//   boot_default=DOS330
//   boot_delay=5 # seconds
//
// A file is parsed whole, handing each pair to a caller callback, and updated
// by setting keys to new values while leaving comments, other pairs and line
// endings as they were. Both reading and updating share one tokenizer: tabs
// count as spaces, a leading UTF-8 BOM is stripped, spaces around '=' are
// accepted, and keys are matched case-insensitively. Storage I/O lives in a
// separate adapter (such as config_file_fatfs.h).
#ifndef YAX86_SHARED_CONFIG_CONFIG_FILE_H
#define YAX86_SHARED_CONFIG_CONFIG_FILE_H

#include <stdbool.h>
#include <stdint.h>

#include "shared/fs/fs_path.h"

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

// Parse NUL-terminated config text in place, handing each key=value pair to
// take in the order written (with ASCII uppercase in keys folded to lowercase).
// Leading UTF-8 BOMs are skipped, tabs count as spaces, spaces around '=' are
// accepted, and '#' starts a comment after leading whitespace or after a value.
// Malformed lines and rejected pairs are skipped so later valid lines are still
// read; returns false with problem describing the first line that failed
// ("line 2: ...").
bool ConfigFileParse(
    char* text, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]);

// Apply settings[0..num_settings) to NUL-terminated input text (or "" for a
// new file) and write the resulting file contents into output (up to
// output_size - 1 bytes, NUL-terminated, at most kConfigFileMaxBytes bytes),
// storing the byte count in *output_length. Every existing pair matching a key
// (case-insensitively) takes the new value where it stands - the last read is
// the one that counts - a key with no pair gains a line at the end, and a NULL
// value removes the pair and drops any line left blank. A leading UTF-8 BOM is
// stripped; comments, untouched pairs, and CRLF vs LF line endings are
// preserved. Returns false, with problem described, if
// num_settings > kConfigFileMaxSettings or the result does not fit.
bool ConfigFileFormatUpdate(
    const char* input, const ConfigFileSetting* settings, uint8_t num_settings,
    char* output, uint16_t output_size, uint16_t* output_length,
    char problem[kConfigFileProblemLength + 1]);

// Write path with its extension (if any, after the last '/') replaced by
// ".new", for atomic file replacement. Returns false if it would not fit in
// kFSMaxPath.
bool ConfigFileNewPath(const char* path, char new_path[kFSMaxPath + 1]);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_CONFIG_CONFIG_FILE_H
