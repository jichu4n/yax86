#include "shared/config/config_file.h"

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "shared/fs/fs_path.h"

static const char kNewExtension[] = "new";

static void Describe(
    char problem[kConfigFileProblemLength + 1], const char* text) {
  snprintf(problem, kConfigFileProblemLength + 1, "%s", text);
}

// ============================================================================
// Shared tokenizer
// ============================================================================

static bool IsSpace(char c) { return c == ' ' || c == '\t'; }

static bool ParseHexDigit(char c, uint8_t* digit) {
  if (c >= '0' && c <= '9') {
    *digit = (uint8_t)(c - '0');
  } else if (c >= 'A' && c <= 'F') {
    *digit = (uint8_t)(c - 'A' + 10);
  } else if (c >= 'a' && c <= 'f') {
    *digit = (uint8_t)(c - 'a' + 10);
  } else {
    return false;
  }
  return true;
}

// Strip a leading UTF-8 BOM (EF BB BF) if present.
static const char* SkipUtf8Bom(const char* text) {
  if ((unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
      (unsigned char)text[2] == 0xBF) {
    return text + 3;
  }
  return text;
}

typedef enum NextPairStatus {
  kNextPairEnd = 0,
  kNextPairOk,
  kNextPairMalformed,
} NextPairStatus;

// Byte spans of one tokenized key=value pair inside a line.
typedef struct PairSpan {
  const char* pair_start;
  const char* key_end;
  const char* value_start;
  const char* value_end;
  const char* pair_end;
  bool is_quoted;
} PairSpan;

// Scan the next key=value pair in [*cursor, end), advancing *cursor past it.
// Tabs count as spaces, spaces around '=' are accepted, and '#' starts a
// comment after leading whitespace or after a value. Returns kNextPairEnd at
// end of line or comment, kNextPairOk with spans populated on a valid pair, or
// kNextPairMalformed if the remaining text on the line is not a valid pair.
static NextPairStatus ScanNextPair(
    const char** cursor, const char* end, PairSpan* out) {
  const char* p = *cursor;
  while (p < end && IsSpace(*p)) {
    ++p;
  }
  if (p == end || *p == '#') {
    *cursor = end;
    return kNextPairEnd;
  }
  const char* const pair_start = p;
  while (p < end && *p != '=' && !IsSpace(*p) && *p != '"' && *p != '#') {
    ++p;
  }
  const char* const key_end = p;
  if (key_end == pair_start) {
    return kNextPairMalformed;
  }
  while (p < end && IsSpace(*p)) {
    ++p;
  }
  if (p == end || *p != '=') {
    return kNextPairMalformed;
  }
  const bool has_space_before_eq = p > key_end;
  const char* const eq = p;
  ++p;
  if (has_space_before_eq) {
    while (p < end && IsSpace(*p)) {
      ++p;
    }
  }
  if (p == end || *p == '#' || IsSpace(*p)) {
    // Empty unquoted value at end of line, before a trailing comment, or
    // before another pair (`a= b=c`): leave pair_end right after '=' so
    // updates preserve trailing spaces and following tokens.
    *out = (PairSpan){
        .pair_start = pair_start,
        .key_end = key_end,
        .value_start = eq + 1,
        .value_end = eq + 1,
        .pair_end = eq + 1,
        .is_quoted = false,
    };
    *cursor = p;
    return kNextPairOk;
  }
  if (*p == '"') {
    ++p;
    const char* const value_start = p;
    while (p < end && *p != '"') {
      if (*p == '\\') {
        if (p + 1 >= end) {
          return kNextPairMalformed;
        }
        const char escaped = p[1];
        if (escaped == '"' || escaped == '\\') {
          p += 2;
        } else if (escaped == 'x') {
          uint8_t high = 0;
          uint8_t low = 0;
          if (p + 3 >= end || !ParseHexDigit(p[2], &high) ||
              !ParseHexDigit(p[3], &low)) {
            return kNextPairMalformed;
          }
          p += 4;
        } else {
          return kNextPairMalformed;
        }
      } else {
        ++p;
      }
    }
    if (p == end) {
      return kNextPairMalformed;
    }
    const char* const value_end = p;
    ++p;
    // A quoted value must end at whitespace, comment, or end of line.
    if (p < end && !IsSpace(*p) && *p != '#') {
      return kNextPairMalformed;
    }
    *out = (PairSpan){
        .pair_start = pair_start,
        .key_end = key_end,
        .value_start = value_start,
        .value_end = value_end,
        .pair_end = p,
        .is_quoted = true,
    };
    *cursor = p;
    return kNextPairOk;
  }
  const char* const value_start = p;
  while (p < end && !IsSpace(*p)) {
    ++p;
  }
  *out = (PairSpan){
      .pair_start = pair_start,
      .key_end = key_end,
      .value_start = value_start,
      .value_end = p,
      .pair_end = p,
      .is_quoted = false,
  };
  *cursor = p;
  return kNextPairOk;
}

// ============================================================================
// Parsing
// ============================================================================

// Unescape a validated quoted value in place, returning the end of the written
// bytes. The write never overtakes the read.
static char* UnescapeQuotedInPlace(char* start, const char* end) {
  const char* read = start;
  char* write = start;
  while (read < end) {
    if (*read != '\\') {
      *write++ = *read++;
      continue;
    }
    if (read[1] == '"' || read[1] == '\\') {
      *write++ = read[1];
      read += 2;
    } else {
      uint8_t high = 0;
      uint8_t low = 0;
      ParseHexDigit(read[2], &high);
      ParseHexDigit(read[3], &low);
      *write++ = (char)((high << 4) | low);
      read += 4;
    }
  }
  return write;
}

// Parse one line's pairs, keeping going past rejected pairs and recording only
// the first problem seen across the file.
static void ReadLine(
    char* line, char* end, uint16_t line_number, ConfigFileTakePair take,
    void* context, char problem[kConfigFileProblemLength + 1],
    bool* has_problem) {
  const char* cursor = line;
  for (;;) {
    PairSpan span;
    const NextPairStatus status = ScanNextPair(&cursor, end, &span);
    if (status == kNextPairEnd) {
      return;
    }
    if (status == kNextPairMalformed) {
      if (!*has_problem) {
        snprintf(
            problem, kConfigFileProblemLength + 1,
            "line %u is not key=value pairs", line_number);
        *has_problem = true;
      }
      return;
    }
    // Advance cursor past any separator before NUL-terminating value in place
    // so an unquoted value's terminator never overwrites an unread byte.
    if (!span.is_quoted && cursor < end) {
      if (*cursor == '#') {
        cursor = end;
      } else {
        ++cursor;
      }
    }
    char* const key = line + (span.pair_start - line);
    char* const key_end = line + (span.key_end - line);
    for (char* c = key; c < key_end; ++c) {
      *c = (char)tolower((unsigned char)*c);
    }
    *key_end = '\0';

    char* const value = line + (span.value_start - line);
    char* value_end = line + (span.value_end - line);
    if (span.is_quoted) {
      value_end = UnescapeQuotedInPlace(value, span.value_end);
    }
    *value_end = '\0';

    char what[kConfigFileProblemLength + 1];
    what[0] = '\0';
    if (!take(key, value, context, what) && !*has_problem) {
      // "line 65535: " leaves room for 48 characters of what.
      snprintf(
          problem, kConfigFileProblemLength + 1, "line %u: %.48s", line_number,
          what);
      *has_problem = true;
    }
  }
}

static bool Parse(
    char* text, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  bool has_problem = false;
  char* line = text + (SkipUtf8Bom(text) - text);
  uint16_t line_number = 1;
  while (*line != '\0') {
    char* end = line;
    while (*end != '\0' && *end != '\n') {
      ++end;
    }
    const bool is_last = *end == '\0';
    *end = '\0';
    char* content_end = end;
    if (content_end > line && content_end[-1] == '\r') {
      --content_end;
      *content_end = '\0';
    }
    ReadLine(
        line, content_end, line_number, take, context, problem, &has_problem);
    if (is_last) {
      break;
    }
    line = end + 1;
    ++line_number;
  }
  return !has_problem;
}

// ============================================================================
// Updating
// ============================================================================

// A file being written into caller-owned storage: the text so far, its limit,
// and whether it still fits.
typedef struct Writer {
  // Caller-owned destination buffer.
  char* text;
  // Maximum byte count allowed before the NUL terminator.
  uint16_t max_length;
  // Bytes written so far.
  uint16_t length;
  // False once any write would exceed max_length.
  bool does_fit;
} Writer;

static void Write(Writer* writer, const char* from, const char* end) {
  for (const char* c = from; c < end; ++c) {
    if (writer->length == writer->max_length) {
      writer->does_fit = false;
      return;
    }
    writer->text[writer->length++] = *c;
  }
}

static void WriteText(Writer* writer, const char* text) {
  const char* end = text;
  while (*end != '\0') {
    ++end;
  }
  Write(writer, text, end);
}

// Whether a byte can appear in an unquoted config value. Matches logfmt's bare
// bytes except '#', which ScanNextPair() treats as a comment when it opens a
// value.
static bool IsBareValueByte(uint8_t byte) {
  return byte > ' ' && byte < 0x7F && byte != '"' && byte != '=' &&
         byte != '\\' && byte != '#';
}

static bool IsBareValue(const char* value) {
  if (*value == '\0') {
    return false;
  }
  for (; *value != '\0'; ++value) {
    if (!IsBareValueByte((uint8_t)*value)) {
      return false;
    }
  }
  return true;
}

// A setting as a pair, quoted and escaped so Parse() reads it back. Streams
// directly into writer rather than through a temporary line buffer.
static void WritePair(Writer* writer, const ConfigFileSetting* setting) {
  const char* const value = setting->value != NULL ? setting->value : "";
  WriteText(writer, setting->key);
  if (IsBareValue(value)) {
    WriteText(writer, "=");
    WriteText(writer, value);
    return;
  }
  WriteText(writer, "=\"");
  for (const char* c = value; *c != '\0'; ++c) {
    const uint8_t byte = (uint8_t)*c;
    if (byte == '"' || byte == '\\') {
      const char escaped[2] = {'\\', (char)byte};
      Write(writer, escaped, escaped + 2);
    } else if (byte < ' ' || byte >= 0x7F) {
      char hex[5];
      snprintf(hex, sizeof(hex), "\\x%02x", (unsigned)byte);
      Write(writer, hex, hex + 4);
    } else {
      Write(writer, c, c + 1);
    }
  }
  WriteText(writer, "\"");
}

// The setting whose key matches [start, end) case-insensitively, or
// num_settings if there is none.
static uint8_t SettingFor(
    const ConfigFileSetting* settings, uint8_t num_settings, const char* start,
    const char* end) {
  for (uint8_t i = 0; i < num_settings; ++i) {
    const char* k = settings[i].key;
    const char* t = start;
    while (*k != '\0' && t < end &&
           tolower((unsigned char)*k) == tolower((unsigned char)*t)) {
      ++k;
      ++t;
    }
    if (*k == '\0' && t == end) {
      return i;
    }
  }
  return num_settings;
}

static bool NewPath(const char* path, char new_path[kFSMaxPath + 1]) {
  const char* slash = strrchr(path, '/');
  const char* dot = strrchr(path, '.');
  const int stem = dot != NULL && (slash == NULL || dot > slash)
                       ? (int)(dot - path)
                       : (int)strlen(path);
  const int length =
      snprintf(new_path, kFSMaxPath + 1, "%.*s.%s", stem, path, kNewExtension);
  return length >= 0 && length <= kFSMaxPath;
}

static bool FormatUpdate(
    const char* input, const ConfigFileSetting* settings, uint8_t num_settings,
    char* output, uint16_t output_size, uint16_t* output_length,
    char problem[kConfigFileProblemLength + 1]) {
  problem[0] = '\0';
  if (num_settings > kConfigFileMaxSettings) {
    Describe(problem, "too many settings at once");
    return false;
  }
  const uint16_t capacity = output_size > 0 ? (uint16_t)(output_size - 1) : 0;
  const uint16_t max_length =
      capacity < kConfigFileMaxBytes ? capacity : kConfigFileMaxBytes;
  Writer writer = {
      .text = output,
      .max_length = max_length,
      .length = 0,
      .does_fit = output_size > 0,
  };

  // Which settings have a pair already, each bit a setting.
  uint32_t written = 0;
  bool has_crlf = false;
  const char* line = SkipUtf8Bom(input);
  while (*line != '\0') {
    const char* end = line;
    while (*end != '\0' && *end != '\n') {
      ++end;
    }
    const char* content_end = end;
    if (content_end > line && content_end[-1] == '\r') {
      --content_end;
      has_crlf = true;
    }
    // Where the line starts in the new file, and whether a pair was removed
    // from it, which can leave nothing on it.
    const uint16_t line_start = writer.length;
    bool was_removed = false;
    const char* cursor = line;
    const char* copied = line;
    for (;;) {
      PairSpan span;
      const NextPairStatus status = ScanNextPair(&cursor, content_end, &span);
      if (status != kNextPairOk) {
        break;
      }
      const uint8_t i =
          SettingFor(settings, num_settings, span.pair_start, span.key_end);
      if (i < num_settings) {
        Write(&writer, copied, span.pair_start);
        if (settings[i].value != NULL) {
          WritePair(&writer, &settings[i]);
        } else {
          was_removed = true;
        }
        written |= (uint32_t)1 << i;
        copied = span.pair_end;
      }
    }
    Write(&writer, copied, content_end);
    bool is_blank = was_removed;
    for (uint16_t i = line_start; is_blank && i < writer.length; ++i) {
      is_blank = IsSpace(writer.text[i]);
    }
    if (is_blank) {
      // A line its pairs were all removed from goes with them.
      writer.length = line_start;
    } else {
      Write(&writer, content_end, *end == '\0' ? end : end + 1);
    }
    line = *end == '\0' ? end : end + 1;
  }
  const char* const newline = has_crlf ? "\r\n" : "\n";
  for (uint8_t i = 0; i < num_settings; ++i) {
    if ((written & ((uint32_t)1 << i)) || settings[i].value == NULL) {
      continue;
    }
    if (writer.length > 0 && writer.text[writer.length - 1] != '\n') {
      WriteText(&writer, newline);
    }
    WritePair(&writer, &settings[i]);
    WriteText(&writer, newline);
  }
  if (!writer.does_fit) {
    snprintf(
        problem, kConfigFileProblemLength + 1, "would be longer than %u bytes",
        (unsigned)max_length);
    return false;
  }
  writer.text[writer.length] = '\0';
  if (output_length != NULL) {
    *output_length = writer.length;
  }
  return true;
}

// ============================================================================
// File I/O
// ============================================================================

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

ConfigFileResult ConfigFileRead(
    const char* path, ConfigFileTakePair take, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  const ConfigFileResult loaded = LoadFile(path, problem);
  if (loaded != kConfigFileOk) {
    return loaded;
  }
  return Parse(g_text, take, context, problem) ? kConfigFileOk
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

bool ConfigFileUpdate(
    const char* path, const ConfigFileSetting* settings, uint8_t num_settings,
    char problem[kConfigFileProblemLength + 1]) {
  if (num_settings > kConfigFileMaxSettings) {
    Describe(problem, "too many settings at once");
    return false;
  }
  // Validate the ".new" sibling path before touching disk, reusing g_text as
  // scratch so a kFSMaxPath buffer never sits on the stack under FatFs.
  if (!NewPath(path, g_text)) {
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
  if (!FormatUpdate(
          g_text, settings, num_settings, g_output, sizeof(g_output),
          &output_length, problem)) {
    return false;
  }
  // FormatUpdate() has finished reading g_text, so reuse it for new_path.
  if (!NewPath(path, g_text)) {
    Describe(problem, "path too long");
    return false;
  }
  return Replace(path, g_text, g_output, output_length, problem);
}
