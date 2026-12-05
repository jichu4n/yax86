// Board-side debug protocol: line reading, command parsing, replies, report
// groups, key command argument parsing, guest text screen encoding, and RGB565
// run-length screenshot encoding.
//
// The host-side client lives beside this in shared/debug/client.ts, driven by
// tools/debug.ts. Each command is a logfmt line such as:
//
//   id=7 cmd=screen
//
// and the board answers with kind=reply lines carrying the same id, ending
// with status=ok or status=error and an error code. See "util - logging" in
// core/AGENTS.md for the logfmt reply format.
#ifndef YAX86_SHARED_DEBUG_PROTOCOL_H
#define YAX86_SHARED_DEBUG_PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>

#include "core/platform.h"
#include "core/video.h"

#ifdef __cplusplus
extern "C" {
#endif  // __cplusplus

enum {
  // The longest command line accepted, its terminating null byte included.
  // Longer lines are rejected whole.
  kDebugCommandMaxLineLength = 256,
  // The most pairs a command line may have, its id and name included.
  kDebugCommandMaxPairs = 8,

  // RGB565 run-length encoding for screenshot replies: 6 hex digits per run
  // (4 for RGB565, 2 for length - 1), 26 runs per line to stay under the
  // logger's 256-byte limit.
  kDebugScreenshotMaxRun = 256,
  kDebugScreenshotDigitsPerRun = 6,
  kDebugScreenshotRunsPerLine = 26,
};

// A command read from a line, its pairs pointing into the line buffer.
typedef struct DebugCommand {
  // The id its replies carry, or 0 if the line gave none.
  uint32_t id;
  // The command's name, cmd's value: ping, report, screen and so on.
  const char* name;
  // Every pair on the line, the id and name included, for its arguments.
  YLogfmtPair pairs[kDebugCommandMaxPairs];
  uint8_t num_pairs;
} DebugCommand;

// Incremental line reader for commands arriving a byte at a time.
typedef struct DebugCommandReader {
  // Partial command line accumulated so far (NUL-terminated when complete).
  char line[kDebugCommandMaxLineLength];
  // Number of bytes currently stored in line.
  uint16_t length;
  // True once incoming bytes exceeded kDebugCommandMaxLineLength - 1; the
  // whole line is rejected with line_too_long when '\n' arrives.
  bool is_too_long;
} DebugCommandReader;

typedef enum DebugKeyAction {
  // Press and release.
  kDebugKeyTap = 0,
  kDebugKeyPress,
  kDebugKeyRelease,
} DebugKeyAction;

typedef enum DebugKeyResult {
  // Key event(s) were queued and the reply should be status=ok.
  kDebugKeyQueued = 0,
  // The key name is not recognized by this board; replies error=unknown_key.
  kDebugKeyUnknown,
  // The board's key queue had no room and nothing was queued; replies
  // error=queue_full so the host can retry.
  kDebugKeyQueueFull,
} DebugKeyResult;

// Board callback invoked by DebugCommandRunKey() with its caller-supplied
// context, the parsed key name, and the requested action (tap, press, or
// release). Must not block: it only enqueues the key event(s) and returns
// whether they were queued, unknown, or rejected because the queue was full
// (leaving nothing queued when returning kDebugKeyQueueFull).
typedef DebugKeyResult (*DebugKeyHandler)(
    void* context, const char* name, DebugKeyAction action);

// Streaming RGB565 run-length encoder for screenshot replies.
typedef struct DebugScreenshotEncoder {
  // Logger used to emit screenshot reply lines.
  YLogger* logger;
  // Command id echoed on every reply line.
  uint32_t id;
  // Hex-encoded runs accumulated for the current reply line, plus NUL.
  char runs[kDebugScreenshotRunsPerLine * kDebugScreenshotDigitsPerRun + 1];
  // Number of runs currently buffered in runs.
  uint8_t num_runs;
  // RGB565 color of the pixel run currently being accumulated.
  uint16_t current_color;
  // Number of consecutive pixels of current_color seen so far (0..256).
  uint16_t current_length;
} DebugScreenshotEncoder;

// Reset reader to an empty line.
void DebugCommandReaderReset(DebugCommandReader* reader);

// Feed one incoming byte. Returns true with a parsed command once a complete
// line arrives. Malformed or overlong lines are answered via logger here.
// Returned command pointers reference reader->line and stay valid until the
// next call to DebugCommandFeedByte() or DebugCommandReaderReset().
bool DebugCommandFeedByte(
    DebugCommandReader* reader, uint8_t byte, YLogger* logger,
    DebugCommand* command);

// Parse a complete NUL-terminated command line in place, answering malformed
// lines via logger. Returns true with a parsed command, or false for empty or
// invalid lines.
bool DebugCommandParse(char* line, YLogger* logger, DebugCommand* command);

// Whether command is the one named name.
bool DebugCommandIs(const DebugCommand* command, const char* name);

// The value of the argument named key, or NULL if command has none.
const char* DebugCommandArgument(const DebugCommand* command, const char* key);

// End a command's reply: status=ok, or status=error with what went wrong.
void DebugCommandReplyOk(YLogger* logger, const DebugCommand* command);
void DebugCommandReplyError(
    YLogger* logger, const DebugCommand* command, const char* error);

// Reply with one group of a report: a line with group= the group's name, and
// the log fields after it.
#define DEBUG_COMMAND_REPLY_GROUP(logger, command, group, ...) \
  Y_LOG_REPLY(                                                 \
      (logger), (command)->id, (command)->name,                \
      Y_LOG_STRING("group", (group)), __VA_ARGS__)

// Answer a key command by parsing name and optional state=press|release,
// invoking handler, and replying with status=ok or the corresponding error.
void DebugCommandRunKey(
    YLogger* logger, const DebugCommand* command, DebugKeyHandler handler,
    void* context);

// Answer a screen command for a guest in a text video mode: header with mode,
// dimensions and optional cursor position, each row's characters as hex (and
// attributes when attrs=true), then status=ok. Replies not_text_mode if video
// is not in a supported text mode.
void DebugCommandRunScreen(
    YLogger* logger, const DebugCommand* command, const YVideoState* video);

// Stream a screenshot reply as RGB565 runs. If source is non-NULL, it is
// included in the header line as source=<source>.
void DebugScreenshotBegin(
    DebugScreenshotEncoder* encoder, YLogger* logger, uint32_t id,
    uint16_t width, uint16_t height, const char* source);
void DebugScreenshotAddPixel(DebugScreenshotEncoder* encoder, uint16_t rgb565);
void DebugScreenshotEnd(DebugScreenshotEncoder* encoder);

#ifdef __cplusplus
}
#endif  // __cplusplus

#endif  // YAX86_SHARED_DEBUG_PROTOCOL_H
