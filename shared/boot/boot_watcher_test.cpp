#include "shared/boot/boot_watcher.h"

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

namespace {

constexpr uint8_t kEnterScancode = 0x1C;
constexpr uint16_t kScreenColumns = 80;
constexpr uint16_t kScreenRows = 25;
constexpr uint32_t kVramSize = kScreenColumns * kScreenRows * 2;

void WriteTextToVram(
    uint8_t* vram, uint16_t row, uint16_t col, const char* text) {
  uint16_t cell = static_cast<uint16_t>(row * kScreenColumns + col);
  for (const char* p = text; *p != '\0' && cell < kScreenColumns * kScreenRows;
       ++p, ++cell) {
    vram[cell * 2] = static_cast<uint8_t>(*p);
    vram[cell * 2 + 1] = 0x07;
  }
}

void RecordScancode(void* context, uint8_t scancode) {
  auto* scancodes = static_cast<std::vector<uint8_t>*>(context);
  scancodes->push_back(scancode);
}

void IgnoreIrq1(void* context) { (void)context; }

void InitTestKeyboard(
    YKeyboardState* keyboard, std::vector<uint8_t>* scancodes) {
  *keyboard = {};
  keyboard->config.context = scancodes;
  keyboard->config.send_scancode = RecordScancode;
  keyboard->config.raise_irq1 = IgnoreIrq1;
  YKeyboardInit(keyboard);
  // Put keyboard in normal enabled state (enable_clear=false, clock_low=true).
  YKeyboardHandleControl(keyboard, false, true);
}

TEST(BootWatcherTest, AdvancesThroughDosBootAndSendsEnter) {
  uint8_t vram[kVramSize] = {};
  std::vector<uint8_t> scancodes;
  YKeyboardState keyboard;
  InitTestKeyboard(&keyboard, &scancodes);

  BootWatcher watcher;
  BootWatcherInit(&watcher);
  EXPECT_EQ(watcher.stage, kBootStagePowerOn);
  EXPECT_FALSE(BootWatcherIsOver(&watcher));

  // Before the first poll cycle nothing changes even if text is already there.
  WriteTextToVram(vram, 0, 0, "Current date is Tue 1-01-1980");
  WriteTextToVram(vram, 1, 0, "Enter new date (mm-dd-yy): ");
  EXPECT_FALSE(
      BootWatcherPoll(&watcher, vram, &keyboard, kBootWatcherPollCycles - 1));
  EXPECT_EQ(watcher.stage, kBootStagePowerOn);
  EXPECT_TRUE(scancodes.empty());

  // At the poll cycle, date prompt is seen and Enter is sent.
  EXPECT_TRUE(
      BootWatcherPoll(&watcher, vram, &keyboard, kBootWatcherPollCycles));
  EXPECT_EQ(watcher.stage, kBootStageAnsweringDate);
  YKeyboardTickMs(&keyboard);
  ASSERT_EQ(scancodes.size(), 1u);
  EXPECT_EQ(scancodes[0], kEnterScancode);

  // Clear IRQ latch so next scancode can be delivered.
  YKeyboardHandleControl(&keyboard, true, true);
  YKeyboardHandleControl(&keyboard, false, true);

  // Time prompt advances to AnsweringTime and sends Enter.
  WriteTextToVram(vram, 2, 0, "Enter new time: ");
  EXPECT_TRUE(
      BootWatcherPoll(&watcher, vram, &keyboard, kBootWatcherPollCycles * 2));
  EXPECT_EQ(watcher.stage, kBootStageAnsweringTime);
  YKeyboardTickMs(&keyboard);
  ASSERT_EQ(scancodes.size(), 2u);
  EXPECT_EQ(scancodes[1], kEnterScancode);

  // A> prompt completes the boot without sending any extra key.
  WriteTextToVram(vram, 4, 0, "A>");
  EXPECT_TRUE(
      BootWatcherPoll(&watcher, vram, &keyboard, kBootWatcherPollCycles * 3));
  EXPECT_EQ(watcher.stage, kBootStagePrompt);
  EXPECT_TRUE(BootWatcherIsOver(&watcher));
  EXPECT_EQ(scancodes.size(), 2u);

  // Subsequent polls are no-ops.
  EXPECT_FALSE(
      BootWatcherPoll(&watcher, vram, &keyboard, kBootWatcherPollCycles * 4));
  EXPECT_EQ(watcher.stage, kBootStagePrompt);
}

TEST(BootWatcherTest, TimesOutAfterMaxEmulatedSeconds) {
  uint8_t vram[kVramSize] = {};
  BootWatcher watcher;
  BootWatcherInit(&watcher);

  const uint64_t timeout_cycles =
      static_cast<uint64_t>(kBootWatcherMaxEmulatedSeconds) *
      Y_PLATFORM_CPU_CYCLES_PER_SECOND;
  EXPECT_FALSE(BootWatcherPoll(&watcher, vram, nullptr, timeout_cycles - 1));
  EXPECT_EQ(watcher.stage, kBootStagePowerOn);

  EXPECT_TRUE(BootWatcherPoll(&watcher, vram, nullptr, timeout_cycles));
  EXPECT_EQ(watcher.stage, kBootStageFailed);
  EXPECT_TRUE(BootWatcherIsOver(&watcher));
}

TEST(BootWatcherTest, FailTransitionsOnce) {
  BootWatcher watcher;
  BootWatcherInit(&watcher);

  EXPECT_TRUE(BootWatcherFail(&watcher));
  EXPECT_EQ(watcher.stage, kBootStageFailed);
  EXPECT_TRUE(BootWatcherIsOver(&watcher));
  EXPECT_FALSE(BootWatcherFail(&watcher));
}

TEST(BootWatcherTest, IgnoresUnprintableCharacters) {
  uint8_t vram[kVramSize] = {};
  // Fill with non-printable NULs; place "Enter\x00new\x00date" which reads as
  // "Enter new date" because unprintable bytes map to spaces.
  WriteTextToVram(vram, 0, 0, "Enter");
  vram[5 * 2] = 0x00;
  WriteTextToVram(vram, 0, 6, "new");
  vram[9 * 2] = 0xFF;
  WriteTextToVram(vram, 0, 10, "date");

  BootWatcher watcher;
  BootWatcherInit(&watcher);
  EXPECT_TRUE(BootWatcherPoll(&watcher, vram, nullptr, kBootWatcherPollCycles));
  EXPECT_EQ(watcher.stage, kBootStageAnsweringDate);
}

TEST(BootWatcherTest, StageNamesMatchExpectedEvents) {
  EXPECT_STREQ(BootWatcherStageName(kBootStagePowerOn), "power_on");
  EXPECT_STREQ(BootWatcherStageName(kBootStageAnsweringDate), "date_prompt");
  EXPECT_STREQ(BootWatcherStageName(kBootStageAnsweringTime), "time_prompt");
  EXPECT_STREQ(BootWatcherStageName(kBootStagePrompt), "prompt");
  EXPECT_STREQ(BootWatcherStageName(kBootStageFailed), "failed");
}

}  // namespace
