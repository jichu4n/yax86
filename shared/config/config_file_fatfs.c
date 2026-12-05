#include "shared/config/config_file_fatfs.h"

#include <stdio.h>

#include "ff.h"

static void Describe(
    char problem[kConfigFileProblemLength + 1], const char* text) {
  snprintf(problem, kConfigFileProblemLength + 1, "%s", text);
}

// A file's text, read whole so that lines can be cut up in place; static, as
// it is more than a core's stack should hold.
static char g_text[kConfigFileMaxBytes + 1];

// Updated file contents assembled before replacing the file on the card;
// static for the same stack reason as g_text.
static char g_output[kConfigFileMaxBytes + 1];

// Read the file at path whole into g_text, ended with a NUL.
static ConfigFileResult LoadFile(
    const char* path, char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  FIL file;
  const FRESULT opened = f_open(&file, path, FA_READ);
  if (opened == FR_NOT_READY || opened == FR_NOT_ENABLED ||
      opened == FR_NO_FILESYSTEM) {
    Describe(problem, "no SD card to read");
    return kConfigFileMissing;
  }
  if (opened == FR_NO_FILE || opened == FR_NO_PATH) {
    Describe(problem, "no such file");
    return kConfigFileMissing;
  }
  if (opened != FR_OK) {
    Describe(problem, "could not open the file");
    return kConfigFileProblem;
  }
  UINT read = 0;
  const FRESULT result = f_read(&file, g_text, kConfigFileMaxBytes, &read);
  const bool is_whole = f_eof(&file);
  f_close(&file);
  if (result != FR_OK) {
    Describe(problem, "could not read the file");
    return kConfigFileProblem;
  }
  if (!is_whole) {
    snprintf(
        problem, kConfigFileProblemLength + 1, "longer than %u bytes",
        (unsigned)kConfigFileMaxBytes);
    return kConfigFileProblem;
  }
  g_text[read] = '\0';
  return kConfigFileOk;
}

ConfigFileResult ConfigFileFatFsRead(
    const char* path, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  const ConfigFileResult loaded = LoadFile(path, problem);
  if (loaded != kConfigFileOk) {
    return loaded;
  }
  return ConfigFileParse(g_text, take, context, problem) ? kConfigFileOk
                                                         : kConfigFileProblem;
}

// Write output's length bytes to path, through a file beside it at new_path.
static bool Replace(
    const char* path, const char* new_path, const char* output, uint16_t length,
    char problem[kConfigFileProblemLength + 1]) {
  FIL file;
  if (f_open(&file, new_path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
    Describe(problem, "could not create the new file");
    return false;
  }
  UINT written = 0;
  const FRESULT wrote = f_write(&file, output, length, &written);
  const FRESULT closed = f_close(&file);
  if (wrote != FR_OK || closed != FR_OK || written != length) {
    f_unlink(new_path);
    Describe(problem, "could not write the new file");
    return false;
  }
  const FRESULT removed = f_unlink(path);
  if (removed != FR_OK && removed != FR_NO_FILE) {
    f_unlink(new_path);
    Describe(problem, "could not remove the old file");
    return false;
  }
  if (f_rename(new_path, path) != FR_OK) {
    Describe(problem, "could not rename the new file");
    return false;
  }
  return true;
}

bool ConfigFileFatFsUpdate(
    const char* path, const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]) {
  if (num_settings > kConfigFileMaxSettings) {
    Describe(problem, "too many settings at once");
    return false;
  }
  char new_path[kFSMaxPath + 1];
  if (!ConfigFileNewPath(path, new_path)) {
    Describe(problem, "path too long");
    return false;
  }
  const ConfigFileResult loaded = LoadFile(path, problem);
  if (loaded == kConfigFileProblem) {
    return false;
  }
  if (loaded == kConfigFileMissing) {
    g_text[0] = '\0';
  }
  problem[0] = '\0';

  uint16_t output_length = 0;
  if (!ConfigFileFormatUpdate(
          g_text, settings, num_settings, g_output, sizeof(g_output),
          &output_length, problem)) {
    return false;
  }
  return Replace(path, new_path, g_output, output_length, problem);
}
