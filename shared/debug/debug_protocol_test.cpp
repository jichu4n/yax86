#include "shared/debug/debug_protocol.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

namespace {

struct CapturedLogger {
  YLoggerConfig config = {};
  YLogger logger = {};
  std::vector<std::string> lines;

  CapturedLogger() {
    config.context = this;
    config.write_line = WriteLine;
    config.enabled_modules = 0xFFFFFFFFu;
    config.min_level = Y_LOG_LEVEL_DEBUG;
    YLoggerInit(&logger, &config);
  }

  static void WriteLine(
      void* context, YLogKind kind, const YLogModule* module, YLogLevel level,
      const char* line, size_t length) {
    (void)kind;
    (void)module;
    (void)level;
    auto* self = static_cast<CapturedLogger*>(context);
    self->lines.emplace_back(line, length);
  }
};

struct KeyRecorder {
  std::string last_name;
  DebugKeyAction last_action = kDebugKeyTap;
  DebugKeyResult result = kDebugKeyQueued;
  int calls = 0;

  static DebugKeyResult Handle(
      void* context, const char* name, DebugKeyAction action) {
    auto* self = static_cast<KeyRecorder*>(context);
    ++self->calls;
    self->last_name = name;
    self->last_action = action;
    return self->result;
  }
};

bool FeedString(
    DebugCommandReader* reader, const std::string& input, YLogger* logger,
    DebugCommand* command) {
  for (char c : input) {
    if (DebugCommandFeedByte(
            reader, static_cast<uint8_t>(c), logger, command)) {
      return true;
    }
  }
  return false;
}

TEST(DebugProtocolTest, ParsesValidCommandAndIgnoresCRAndEmptyLines) {
  CapturedLogger log;
  DebugCommandReader reader = {};
  DebugCommand command = {};

  // Leading blank lines and CR are ignored without replying.
  EXPECT_FALSE(FeedString(&reader, "\r\n\n", &log.logger, &command));
  EXPECT_TRUE(log.lines.empty());

  EXPECT_TRUE(FeedString(
      &reader, "id=42 cmd=screen attrs=true\r\n", &log.logger, &command));
  EXPECT_EQ(command.id, 42u);
  EXPECT_TRUE(DebugCommandIs(&command, "screen"));
  EXPECT_FALSE(DebugCommandIs(&command, "ping"));
  EXPECT_STREQ(DebugCommandArgument(&command, "attrs"), "true");
  EXPECT_EQ(DebugCommandArgument(&command, "missing"), nullptr);
  EXPECT_TRUE(log.lines.empty());
}

TEST(DebugProtocolTest, RejectsMalformedMissingCmdBadIdAndOverlongLines) {
  CapturedLogger log;
  DebugCommandReader reader = {};
  DebugCommand command = {};

  EXPECT_FALSE(FeedString(&reader, "not_a_pair\n", &log.logger, &command));
  ASSERT_EQ(log.lines.size(), 1u);
  EXPECT_EQ(
      log.lines[0],
      "kind=reply id=0 cmd=\"\" status=error error=malformed_line");

  log.lines.clear();
  EXPECT_FALSE(FeedString(&reader, "id=abc cmd=ping\n", &log.logger, &command));
  ASSERT_EQ(log.lines.size(), 1u);
  EXPECT_EQ(log.lines[0], "kind=reply id=0 cmd=\"\" status=error error=bad_id");

  log.lines.clear();
  EXPECT_FALSE(FeedString(&reader, "id=9 foo=bar\n", &log.logger, &command));
  ASSERT_EQ(log.lines.size(), 1u);
  EXPECT_EQ(
      log.lines[0], "kind=reply id=9 cmd=\"\" status=error error=missing_cmd");

  log.lines.clear();
  std::string overlong(kDebugCommandMaxLineLength + 10, 'a');
  overlong.push_back('\n');
  EXPECT_FALSE(FeedString(&reader, overlong, &log.logger, &command));
  ASSERT_EQ(log.lines.size(), 1u);
  EXPECT_EQ(
      log.lines[0],
      "kind=reply id=0 cmd=\"\" status=error error=line_too_long");

  // Reader recovers cleanly for the next line.
  log.lines.clear();
  EXPECT_TRUE(FeedString(&reader, "id=10 cmd=ping\n", &log.logger, &command));
  EXPECT_EQ(command.id, 10u);
  EXPECT_TRUE(DebugCommandIs(&command, "ping"));
}

TEST(DebugProtocolTest, RepliesOkErrorAndReportGroup) {
  CapturedLogger log;
  DebugCommand command = {};
  command.id = 7;
  command.name = "report";

  DEBUG_COMMAND_REPLY_GROUP(
      &log.logger, &command, "system", Y_LOG_STRING("runtime", "test"),
      Y_LOG_UINT("mhz", 250));
  DebugCommandReplyOk(&log.logger, &command);
  DebugCommandReplyError(&log.logger, &command, "busy");

  ASSERT_EQ(log.lines.size(), 3u);
  EXPECT_EQ(
      log.lines[0],
      "kind=reply id=7 cmd=report group=system runtime=test mhz=250");
  EXPECT_EQ(log.lines[1], "kind=reply id=7 cmd=report status=ok");
  EXPECT_EQ(log.lines[2], "kind=reply id=7 cmd=report status=error error=busy");
}

TEST(DebugProtocolTest, KeyCommandParsesStateAndMapsHandlerResults) {
  CapturedLogger log;
  DebugCommandReader reader = {};
  DebugCommand command = {};
  KeyRecorder recorder;

  ASSERT_TRUE(
      FeedString(&reader, "id=1 cmd=key name=enter\n", &log.logger, &command));
  DebugCommandRunKey(&log.logger, &command, KeyRecorder::Handle, &recorder);
  EXPECT_EQ(recorder.calls, 1);
  EXPECT_EQ(recorder.last_name, "enter");
  EXPECT_EQ(recorder.last_action, kDebugKeyTap);
  ASSERT_EQ(log.lines.size(), 1u);
  EXPECT_EQ(log.lines[0], "kind=reply id=1 cmd=key status=ok");

  log.lines.clear();
  ASSERT_TRUE(FeedString(
      &reader, "id=2 cmd=key name=shift state=press\n", &log.logger, &command));
  DebugCommandRunKey(&log.logger, &command, KeyRecorder::Handle, &recorder);
  EXPECT_EQ(recorder.last_action, kDebugKeyPress);
  EXPECT_EQ(log.lines[0], "kind=reply id=2 cmd=key status=ok");

  log.lines.clear();
  ASSERT_TRUE(FeedString(
      &reader, "id=3 cmd=key name=shift state=release\n", &log.logger,
      &command));
  recorder.result = kDebugKeyQueueFull;
  DebugCommandRunKey(&log.logger, &command, KeyRecorder::Handle, &recorder);
  EXPECT_EQ(recorder.last_action, kDebugKeyRelease);
  EXPECT_EQ(
      log.lines[0], "kind=reply id=3 cmd=key status=error error=queue_full");

  log.lines.clear();
  ASSERT_TRUE(
      FeedString(&reader, "id=4 cmd=key name=bogus\n", &log.logger, &command));
  recorder.result = kDebugKeyUnknown;
  DebugCommandRunKey(&log.logger, &command, KeyRecorder::Handle, &recorder);
  EXPECT_EQ(
      log.lines[0], "kind=reply id=4 cmd=key status=error error=unknown_key");

  log.lines.clear();
  ASSERT_TRUE(FeedString(&reader, "id=5 cmd=key\n", &log.logger, &command));
  DebugCommandRunKey(&log.logger, &command, KeyRecorder::Handle, &recorder);
  EXPECT_EQ(
      log.lines[0], "kind=reply id=5 cmd=key status=error error=missing_name");

  log.lines.clear();
  ASSERT_TRUE(FeedString(
      &reader, "id=6 cmd=key name=a state=hold\n", &log.logger, &command));
  DebugCommandRunKey(&log.logger, &command, KeyRecorder::Handle, &recorder);
  EXPECT_EQ(
      log.lines[0], "kind=reply id=6 cmd=key status=error error=bad_state");
}

TEST(DebugProtocolTest, ScreenEncodesTextModeWithCursorAndAttributes) {
  CapturedLogger log;
  uint8_t vram[Y_VIDEO_CGA_VRAM_SIZE] = {};
  YVideoState video = {};
  video.config = YVideoDefaultConfig;
  video.config.adapter = Y_VIDEO_ADAPTER_CGA;
  video.config.vram = vram;
  YVideoInit(&video);
  // Set CGA 40x25 color text mode (mode 0x01) by clearing the 80-col bit and
  // enabling video output on port 0x3D8.
  YVideoWritePort(
      &video, Y_VIDEO_CGA_PORT_CONTROL, Y_VIDEO_CONTROL_VIDEO_ENABLE);
  // Place cursor at cell 41 (row 1, col 1).
  video.registers[Y_VIDEO_CRTC_REGISTER_START_ADDRESS_H] = 0;
  video.registers[Y_VIDEO_CRTC_REGISTER_START_ADDRESS_L] = 0;
  video.registers[Y_VIDEO_CRTC_REGISTER_CURSOR_H] = 0;
  video.registers[Y_VIDEO_CRTC_REGISTER_CURSOR_L] = 41;
  // Write 'A' (0x41) attr 0x07 at (0,0) and '>' (0x3E) attr 0x0F at (0,1).
  vram[0] = 'A';
  vram[1] = 0x07;
  vram[2] = '>';
  vram[3] = 0x0F;

  DebugCommandReader reader = {};
  DebugCommand command = {};
  ASSERT_TRUE(FeedString(
      &reader, "id=11 cmd=screen attrs=true\n", &log.logger, &command));
  DebugCommandRunScreen(&log.logger, &command, &video);

  // 1 header + 25*(chars+attrs) + 1 status=ok = 52 lines.
  ASSERT_EQ(log.lines.size(), 52u);
  EXPECT_EQ(
      log.lines[0],
      "kind=reply id=11 cmd=screen mode=0x01 columns=40 rows=25 "
      "cursor_row=1 cursor_column=1");
  EXPECT_EQ(
      log.lines[1].substr(0, 40), "kind=reply id=11 cmd=screen row=0 chars=");
  EXPECT_EQ(log.lines[1].substr(40, 4), "413E");
  EXPECT_EQ(
      log.lines[2].substr(0, 40), "kind=reply id=11 cmd=screen row=0 attrs=");
  EXPECT_EQ(log.lines[2].substr(40, 4), "070F");
  EXPECT_EQ(log.lines.back(), "kind=reply id=11 cmd=screen status=ok");

  // Graphics mode replies not_text_mode.
  log.lines.clear();
  YVideoWritePort(
      &video, Y_VIDEO_CGA_PORT_CONTROL,
      Y_VIDEO_CONTROL_VIDEO_ENABLE | Y_VIDEO_CONTROL_GRAPHICS);
  DebugCommandRunScreen(&log.logger, &command, &video);
  ASSERT_EQ(log.lines.size(), 1u);
  EXPECT_EQ(
      log.lines[0],
      "kind=reply id=11 cmd=screen status=error error=not_text_mode");
}

TEST(DebugProtocolTest, ScreenshotEncodesRunsAndSplitsAtMaxRunAndLineLimit) {
  CapturedLogger log;
  DebugScreenshotEncoder encoder = {};

  DebugScreenshotBegin(&encoder, &log.logger, 5, 2, 2, "frame_buffer");
  DebugScreenshotAddPixel(&encoder, 0xF800);
  DebugScreenshotAddPixel(&encoder, 0xF800);
  DebugScreenshotAddPixel(&encoder, 0x07E0);
  DebugScreenshotAddPixel(&encoder, 0x001F);
  DebugScreenshotEnd(&encoder);

  ASSERT_EQ(log.lines.size(), 3u);
  EXPECT_EQ(
      log.lines[0],
      "kind=reply id=5 cmd=screenshot width=2 height=2 "
      "format=rgb565_runs source=frame_buffer");
  EXPECT_EQ(
      log.lines[1], "kind=reply id=5 cmd=screenshot runs=F8000107E000001F00");
  EXPECT_EQ(log.lines[2], "kind=reply id=5 cmd=screenshot status=ok");

  // Run longer than kDebugScreenshotMaxRun (256) splits into 256 + remainder,
  // and NULL source omits source= field.
  log.lines.clear();
  DebugScreenshotBegin(&encoder, &log.logger, 6, 260, 1, nullptr);
  for (int i = 0; i < 260; ++i) {
    DebugScreenshotAddPixel(&encoder, 0x1234);
  }
  DebugScreenshotEnd(&encoder);

  ASSERT_EQ(log.lines.size(), 3u);
  EXPECT_EQ(
      log.lines[0],
      "kind=reply id=6 cmd=screenshot width=260 height=1 "
      "format=rgb565_runs");
  EXPECT_EQ(log.lines[1], "kind=reply id=6 cmd=screenshot runs=1234FF123403");
  EXPECT_EQ(log.lines[2], "kind=reply id=6 cmd=screenshot status=ok");

  // More than kDebugScreenshotRunsPerLine (26) distinct runs flushes across
  // multiple runs= lines.
  log.lines.clear();
  DebugScreenshotBegin(&encoder, &log.logger, 7, 27, 1, nullptr);
  for (uint16_t i = 0; i < 27; ++i) {
    DebugScreenshotAddPixel(&encoder, i);
  }
  DebugScreenshotEnd(&encoder);

  // Header + 2 runs lines (26 runs + 1 run) + status=ok = 4 lines.
  ASSERT_EQ(log.lines.size(), 4u);
  EXPECT_EQ(log.lines[2], "kind=reply id=7 cmd=screenshot runs=001A00");
  EXPECT_EQ(log.lines[3], "kind=reply id=7 cmd=screenshot status=ok");
}

}  // namespace
