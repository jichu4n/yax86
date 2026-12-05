#include "shared/debug/debug_protocol.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum {
  kBytesPerTextCell = 2,
  kMaxTextColumns = 80,
};

static const char kScreenshotCommand[] = "screenshot";

// Answer a line that is not a command. Its id is unknown, so the reply has
// none (id=0).
static void ReplyToBadLine(YLogger* logger, const char* error) {
  Y_LOG_REPLY(
      logger, 0, "", Y_LOG_STRING("status", "error"),
      Y_LOG_STRING("error", error));
}

void DebugCommandReaderReset(DebugCommandReader* reader) {
  reader->length = 0;
  reader->is_too_long = false;
}

bool DebugCommandParse(char* line, YLogger* logger, DebugCommand* command) {
  if (!YLogfmtParse(
          line, command->pairs, kDebugCommandMaxPairs, &command->num_pairs)) {
    ReplyToBadLine(logger, "malformed_line");
    return false;
  }
  if (command->num_pairs == 0) {
    return false;
  }
  command->id = 0;
  const char* id = YLogfmtFind(command->pairs, command->num_pairs, "id");
  uint64_t number = 0;
  if (id != NULL) {
    if (!YLogfmtParseUInt(id, &number) || number > UINT32_MAX) {
      ReplyToBadLine(logger, "bad_id");
      return false;
    }
    command->id = (uint32_t)number;
  }
  command->name = YLogfmtFind(command->pairs, command->num_pairs, "cmd");
  if (command->name == NULL) {
    command->name = "";
    DebugCommandReplyError(logger, command, "missing_cmd");
    return false;
  }
  return true;
}

bool DebugCommandFeedByte(
    DebugCommandReader* reader, uint8_t byte, YLogger* logger,
    DebugCommand* command) {
  if (byte == '\r') {
    return false;
  }
  if (byte != '\n') {
    if (reader->length + 1 < kDebugCommandMaxLineLength) {
      reader->line[reader->length++] = (char)byte;
    } else {
      reader->is_too_long = true;
    }
    return false;
  }
  reader->line[reader->length] = '\0';
  const bool is_too_long = reader->is_too_long;
  reader->length = 0;
  reader->is_too_long = false;
  if (is_too_long) {
    ReplyToBadLine(logger, "line_too_long");
    return false;
  }
  return DebugCommandParse(reader->line, logger, command);
}

bool DebugCommandIs(const DebugCommand* command, const char* name) {
  return strcmp(command->name, name) == 0;
}

const char* DebugCommandArgument(const DebugCommand* command, const char* key) {
  return YLogfmtFind(command->pairs, command->num_pairs, key);
}

void DebugCommandReplyOk(YLogger* logger, const DebugCommand* command) {
  Y_LOG_REPLY(logger, command->id, command->name, Y_LOG_STRING("status", "ok"));
}

void DebugCommandReplyError(
    YLogger* logger, const DebugCommand* command, const char* error) {
  Y_LOG_REPLY(
      logger, command->id, command->name, Y_LOG_STRING("status", "error"),
      Y_LOG_STRING("error", error));
}

// Press, release or, by default, tap a key by name. The reply comes once the
// key is queued, not once the guest has seen it. A host sending keys faster
// than the board drains them gets queue_full with nothing queued, which
// shared/debug/client.ts relies on to retry the key without duplicating it.
void DebugCommandRunKey(
    YLogger* logger, const DebugCommand* command, DebugKeyHandler handler,
    void* context) {
  const char* name = DebugCommandArgument(command, "name");
  if (name == NULL) {
    DebugCommandReplyError(logger, command, "missing_name");
    return;
  }
  const char* state = DebugCommandArgument(command, "state");
  DebugKeyAction action = kDebugKeyTap;
  if (state != NULL) {
    if (strcmp(state, "press") == 0) {
      action = kDebugKeyPress;
    } else if (strcmp(state, "release") == 0) {
      action = kDebugKeyRelease;
    } else {
      DebugCommandReplyError(logger, command, "bad_state");
      return;
    }
  }
  switch (handler(context, name, action)) {
    case kDebugKeyQueued:
      DebugCommandReplyOk(logger, command);
      break;
    case kDebugKeyUnknown:
      DebugCommandReplyError(logger, command, "unknown_key");
      break;
    case kDebugKeyQueueFull:
      DebugCommandReplyError(logger, command, "queue_full");
      break;
  }
}

// The guest's text screen: the mode, the cursor, then a line for each row of
// the screen with its characters as hex, as the guest's code page has them,
// and with attrs=true another with their attributes. Hex is used because a row
// of box-drawing characters escaped as logfmt text would not fit on a 256-byte
// line.
void DebugCommandRunScreen(
    YLogger* logger, const DebugCommand* command, const YVideoState* video) {
  const YVideoModeMetadata* mode = YVideoGetModeMetadata(video);
  if (mode->type != Y_VIDEO_MODE_TEXT || mode->columns > kMaxTextColumns ||
      video->config.vram == NULL) {
    DebugCommandReplyError(logger, command, "not_text_mode");
    return;
  }
  const char* attrs = DebugCommandArgument(command, "attrs");
  const bool has_attributes = attrs != NULL && attrs[0] == 't';
  const uint8_t* registers = video->registers;
  const uint32_t start =
      ((uint32_t)registers[Y_VIDEO_CRTC_REGISTER_START_ADDRESS_H] << 8) |
      registers[Y_VIDEO_CRTC_REGISTER_START_ADDRESS_L];
  const uint32_t cursor =
      ((uint32_t)registers[Y_VIDEO_CRTC_REGISTER_CURSOR_H] << 8) |
      registers[Y_VIDEO_CRTC_REGISTER_CURSOR_L];
  const uint32_t num_cells = (uint32_t)mode->columns * mode->rows;
  const uint32_t vram_size = YVideoGetAdapterMetadata(video)->vram_size;
  // Where the cursor is on the screen, if it is on it at all.
  const uint32_t cursor_cell = cursor - start;
  if (cursor >= start && cursor_cell < num_cells) {
    Y_LOG_REPLY(
        logger, command->id, command->name, Y_LOG_HEX8("mode", mode->mode),
        Y_LOG_UINT("columns", mode->columns), Y_LOG_UINT("rows", mode->rows),
        Y_LOG_UINT("cursor_row", cursor_cell / mode->columns),
        Y_LOG_UINT("cursor_column", cursor_cell % mode->columns));
  } else {
    Y_LOG_REPLY(
        logger, command->id, command->name, Y_LOG_HEX8("mode", mode->mode),
        Y_LOG_UINT("columns", mode->columns), Y_LOG_UINT("rows", mode->rows));
  }
  const uint8_t* vram = video->config.vram;
  for (uint8_t row = 0; row < mode->rows; ++row) {
    // Two hex digits a byte, plus room for the null byte snprintf() writes
    // after the last pair.
    char hex[kMaxTextColumns * 2 + 1];
    for (uint8_t pass = 0; pass < (has_attributes ? 2 : 1); ++pass) {
      for (uint8_t column = 0; column < mode->columns; ++column) {
        // The screen can start anywhere, and wraps at the end of video memory.
        const uint32_t cell = start + (uint32_t)row * mode->columns + column;
        const uint32_t offset = (cell * kBytesPerTextCell + pass) % vram_size;
        snprintf(&hex[column * 2], 3, "%02X", vram[offset]);
      }
      Y_LOG_REPLY(
          logger, command->id, command->name, Y_LOG_UINT("row", row),
          Y_LOG_STRING(pass == 0 ? "chars" : "attrs", hex));
    }
  }
  DebugCommandReplyOk(logger, command);
}

// A screenshot is sent as runs of one color: RGB565 and how many pixels it
// covers, less one, as six hex digits. A screen is a few colors in long runs -
// a 320x320 text screen comes to about 10,000 runs for its 102,400 pixels - so
// this is about a seventh of the pixels in hex, and what is left of the time on
// a panel read-back is reading the panel.
static void FlushScreenshotRuns(DebugScreenshotEncoder* encoder) {
  if (encoder->num_runs == 0) {
    return;
  }
  Y_LOG_REPLY(
      encoder->logger, encoder->id, kScreenshotCommand,
      Y_LOG_STRING("runs", encoder->runs));
  encoder->num_runs = 0;
}

static void AddScreenshotRun(
    DebugScreenshotEncoder* encoder, uint16_t color, uint16_t length) {
  // Room for the null byte snprintf() writes after the six digits.
  snprintf(
      &encoder->runs[encoder->num_runs * kDebugScreenshotDigitsPerRun],
      kDebugScreenshotDigitsPerRun + 1, "%04X%02X", color,
      (uint8_t)(length - 1));
  if (++encoder->num_runs == kDebugScreenshotRunsPerLine) {
    FlushScreenshotRuns(encoder);
  }
}

void DebugScreenshotBegin(
    DebugScreenshotEncoder* encoder, YLogger* logger, uint32_t id,
    uint16_t width, uint16_t height, const char* source) {
  encoder->logger = logger;
  encoder->id = id;
  encoder->num_runs = 0;
  encoder->current_color = 0;
  encoder->current_length = 0;
  if (source != NULL) {
    Y_LOG_REPLY(
        logger, id, kScreenshotCommand, Y_LOG_UINT("width", width),
        Y_LOG_UINT("height", height), Y_LOG_STRING("format", "rgb565_runs"),
        Y_LOG_STRING("source", source));
  } else {
    Y_LOG_REPLY(
        logger, id, kScreenshotCommand, Y_LOG_UINT("width", width),
        Y_LOG_UINT("height", height), Y_LOG_STRING("format", "rgb565_runs"));
  }
}

void DebugScreenshotAddPixel(DebugScreenshotEncoder* encoder, uint16_t rgb565) {
  if (encoder->current_length > 0 &&
      (rgb565 != encoder->current_color ||
       encoder->current_length == kDebugScreenshotMaxRun)) {
    AddScreenshotRun(encoder, encoder->current_color, encoder->current_length);
    encoder->current_length = 0;
  }
  encoder->current_color = rgb565;
  ++encoder->current_length;
}

void DebugScreenshotEnd(DebugScreenshotEncoder* encoder) {
  if (encoder->current_length > 0) {
    AddScreenshotRun(encoder, encoder->current_color, encoder->current_length);
    encoder->current_length = 0;
  }
  FlushScreenshotRuns(encoder);
  Y_LOG_REPLY(
      encoder->logger, encoder->id, kScreenshotCommand,
      Y_LOG_STRING("status", "ok"));
}
