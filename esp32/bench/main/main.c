// On-target benchmark harness for the yax86 core on the ESP32-S3, as in the
// LilyGO T-Deck Plus.
//
// The same workload as pico/bench, dos-boot: power on the machine, let GLaBIOS
// POST, boot MS-DOS 3.30 off a floppy image in flash, and stop when the
// command prompt appears. It is deterministic, so the instruction and cycle
// counts are an invariant shared with pico/bench (pico/bench/AGENTS.md): 640KB
// direct retires exactly what the Pico's 640KB paged layout does, and 128KB
// direct what a bare Pico does. If they move, behaviour changed and the times
// are not comparable.
//
// Guest RAM is either 640KB directly in the octal PSRAM, read and written
// through the data cache with no pager, or 128KB directly in internal SRAM -
// YAX86_ESP32_GUEST_IN_PSRAM.
//
// The machine runs in a task pinned to the second core at the highest
// priority, and the console driver's interrupt is on the first, so nothing
// but the FreeRTOS tick interrupts the run. Nothing is printed during it:
// results wait in RAM.
//
// A run starts when the host sends the line "id=N cmd=run", so the reader is
// attached before the header is written, and the board waits for the next one
// afterwards: one flash serves as many runs as are asked for. Every line about
// the run carries id=N.

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "core/platform.h"
#include "core/video.h"
#include "driver/usb_serial_jtag.h"
#include "esp_attr.h"
#include "esp_chip_info.h"
#include "esp_idf_version.h"
#include "esp_memory_utils.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
// Generated into the build directory rather than the source tree - see
// main/CMakeLists.txt.
#include "generated/dos_floppy_data.h"

#ifndef YAX86_ESP32_OPT
#define YAX86_ESP32_OPT "unknown"
#endif

enum {
#if YAX86_ESP32_GUEST_IN_PSRAM
  kGuestRAMSize = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE,
#else
  // What a bare Pico has, so that the build checks against its invariant.
  kGuestRAMSize = 128 * 1024,
#endif

  // Emulated cycles per pass of the run loop, about ten milliseconds of guest
  // time, as in pico/bench.
  kCyclesPerBatch = 48000,

  // The CGA text screen, which the run watches to know how far DOS has got.
  // Character and attribute alternate, so the characters are the even bytes.
  kTextColumns = 80,
  kTextRows = 25,
  kNumTextCells = kTextColumns * kTextRows,
  kBytesPerTextCell = 2,
  kFirstPrintableCharacter = 0x20,
  kFirstNonPrintableCharacter = 0x7F,

  // Enter, which is what answers DOS's date and time questions.
  kEnterScancode = 0x1C,
  // Emulated cycles between screen polls, at 20 a second.
  kBootPollCycles = Y_PLATFORM_CPU_CYCLES_PER_SECOND / 20,
  // How much emulated time to allow before giving up on the boot. Reaching
  // the prompt takes under six emulated seconds.
  kBootMaxEmulatedSeconds = 30,

  // The bench task's stack, in bytes, and the core it runs on: the second,
  // away from the console driver's interrupt.
  kBenchTaskStackSize = 16 * 1024,
  kBenchTaskCore = 1,
  // The console driver's buffers. Lines are written whole, outside the run.
  kConsoleBufferSize = 1024,
  // The longest line read from the host, and the most pairs in it.
  kMaxHostLineLength = 64,
  kMaxHostLinePairs = 4,
};

// The guest's memory and the CGA adapter's frame buffer, static rather than
// allocated. EXT_RAM_BSS_ATTR puts guest RAM in the PSRAM.
#if YAX86_ESP32_GUEST_IN_PSRAM
EXT_RAM_BSS_ATTR static uint8_t g_guest_ram[kGuestRAMSize];
#else
static uint8_t g_guest_ram[kGuestRAMSize];
#endif
static uint8_t g_vram[Y_VIDEO_CGA_VRAM_SIZE];
static YPlatformState g_platform;
// What the machine logs through: errors only, since the core's warnings come
// in numbers during a boot and would be host I/O in the run.
static YLoggerConfig g_machine_log_config;
// What the harness reports through, down to info, outside the run.
static YLoggerConfig g_bench_log_config;
static YLogger g_bench_logger;
// Runs since power on, so that a capture says which it was.
static uint32_t g_num_runs;
// The id the host asked for the current run with, which every line about the
// run carries.
static uint32_t g_run_id;

static const YLogModule kBenchLogModule = {
    .id = Y_LOG_FIRST_HOST_MODULE_ID,
    .name = "bench",
};

#define BENCH_ERROR(...) \
  Y_LOG(&g_bench_logger, &kBenchLogModule, Y_LOG_LEVEL_ERROR, __VA_ARGS__)
#define BENCH_WARN(...) \
  Y_LOG(&g_bench_logger, &kBenchLogModule, Y_LOG_LEVEL_WARN, __VA_ARGS__)
#define BENCH_INFO(...) \
  Y_LOG(&g_bench_logger, &kBenchLogModule, Y_LOG_LEVEL_INFO, __VA_ARGS__)

// What a run produced, filled in during the run and printed after it.
typedef struct BenchResult {
  // Retired guest instructions.
  uint64_t num_instructions;
  // Emulated CPU cycles at 4.77MHz.
  uint64_t cycles;
  // Host time the run took, in microseconds.
  uint64_t elapsed_us;
  // Whether the command prompt was reached.
  bool did_complete;
  // Why the run stopped, if it stopped before completing.
  YPlatformRunStatus status;
} BenchResult;

static void BenchWriteLogLine(
    Y_UNUSED void* context, Y_UNUSED YLogKind kind,
    Y_UNUSED const YLogModule* module, Y_UNUSED YLogLevel level,
    const char* line, size_t length) {
  usb_serial_jtag_write_bytes(line, length, portMAX_DELAY);
  usb_serial_jtag_write_bytes("\n", 1, portMAX_DELAY);
}

// Serve the boot floppy straight out of flash. Guest writes are discarded;
// nothing on the way to the prompt writes.
static uint8_t FloppyReadByte(
    Y_UNUSED void* context, Y_UNUSED uint8_t drive, uint32_t offset) {
  return offset < kDOSFloppyDataSize ? kDOSFloppyData[offset] : 0xFF;
}

static void FloppyWriteByte(
    Y_UNUSED void* context, Y_UNUSED uint8_t drive, Y_UNUSED uint32_t offset,
    Y_UNUSED uint8_t value) {}

// Bring the machine up as if it had just been switched on, with the boot
// floppy in drive A. Done afresh for each run so that every run in a session
// gives the same answer as the first.
static bool ResetMachine(void) {
  for (uint32_t i = 0; i < kGuestRAMSize; ++i) {
    g_guest_ram[i] = 0;
  }
  for (uint32_t i = 0; i < Y_VIDEO_CGA_VRAM_SIZE; ++i) {
    g_vram[i] = 0;
  }
  static const YPlatformState kEmptyPlatform = {0};
  g_platform = kEmptyPlatform;

  YPlatformConfig* config = &g_platform.config;
  config->logger_config = &g_machine_log_config;
  config->direct_memory_size = kGuestRAMSize;
  config->direct_memory = g_guest_ram;
  config->vram = g_vram;
  config->video_adapter = Y_VIDEO_ADAPTER_CGA;
  // The DOS idle skip is left off, as in pico/bench.
  if (!YPlatformInit(&g_platform)) {
    return false;
  }
  g_platform.fdc.config.read_image_byte = FloppyReadByte;
  g_platform.fdc.config.write_image_byte = FloppyWriteByte;
  YFDCInsertDisk(&g_platform.fdc, 0, &YFDCFormat360KB);
  return true;
}

// How far a boot has got. DOS asks for the date and then the time before it
// gives a prompt.
typedef enum BootPromptState {
  kBootPromptWaitingForDate = 0,
  kBootPromptWaitingForTime,
  kBootPromptWaitingForCommand,
  kBootPromptReached,
} BootPromptState;

static BootPromptState g_boot_prompt_state = kBootPromptWaitingForDate;

// The character in a text screen cell, with anything unprintable read as a
// space so that the screen matches the way it looks.
static char ScreenCharacter(uint16_t cell) {
  const uint8_t value = g_vram[cell * kBytesPerTextCell];
  return (value >= kFirstPrintableCharacter &&
          value < kFirstNonPrintableCharacter)
             ? (char)value
             : ' ';
}

// Whether the text screen shows the given string.
static bool ScreenContains(const char* needle) {
  for (uint16_t start = 0; start < kNumTextCells; ++start) {
    uint16_t i = 0;
    while (needle[i] != '\0' && start + i < kNumTextCells &&
           ScreenCharacter((uint16_t)(start + i)) == needle[i]) {
      ++i;
    }
    if (needle[i] == '\0') {
      return true;
    }
  }
  return false;
}

// Answer whichever question DOS is asking, and report whether the command
// prompt has been reached.
static bool AdvanceBootToPrompt(void) {
  switch (g_boot_prompt_state) {
    case kBootPromptWaitingForDate:
      if (ScreenContains("Enter new date")) {
        YKeyboardHandleKeyPress(&g_platform.keyboard, kEnterScancode);
        g_boot_prompt_state = kBootPromptWaitingForTime;
      }
      break;
    case kBootPromptWaitingForTime:
      if (ScreenContains("Enter new time")) {
        YKeyboardHandleKeyPress(&g_platform.keyboard, kEnterScancode);
        g_boot_prompt_state = kBootPromptWaitingForCommand;
      }
      break;
    case kBootPromptWaitingForCommand:
      if (ScreenContains("A>")) {
        g_boot_prompt_state = kBootPromptReached;
      }
      break;
    case kBootPromptReached:
      break;
  }
  return g_boot_prompt_state == kBootPromptReached;
}

// ============================================================================
// The run
// ============================================================================

static BenchResult RunBenchmark(void) {
  BenchResult result = {0};
  if (!ResetMachine()) {
    result.status = Y_PLATFORM_HUNG;
    return result;
  }
  g_boot_prompt_state = kBootPromptWaitingForDate;

  const uint64_t max_cycles =
      (uint64_t)kBootMaxEmulatedSeconds * Y_PLATFORM_CPU_CYCLES_PER_SECOND;
  uint64_t next_poll_cycles = kBootPollCycles;
  // The platform's cycle counter is 32 bits, so the total is accumulated from
  // per-batch deltas.
  uint32_t last_ticks = g_platform.ticks;

  const int64_t start_us = esp_timer_get_time();
  while (result.cycles < max_cycles) {
    // An invalid opcode is not a stop - an 8088 has no invalid opcode
    // exception. Anything else means the machine can make no progress.
    const uint64_t retired_before = YCPUNumInstructionsRetired(&g_platform.cpu);
    YPlatformRunStatus status = Y_PLATFORM_RUNNING;
    for (uint32_t remaining = kCyclesPerBatch; remaining > 0;) {
      const uint32_t batch_start = g_platform.ticks;
      status = YPlatformRun(&g_platform, remaining);
      const uint32_t consumed = g_platform.ticks - batch_start;
      remaining -= consumed < remaining ? consumed : remaining;
      if (status != Y_PLATFORM_INVALID) {
        break;
      }
    }
    result.num_instructions +=
        YCPUNumInstructionsRetired(&g_platform.cpu) - retired_before;
    result.cycles += (uint32_t)(g_platform.ticks - last_ticks);
    last_ticks = g_platform.ticks;
    if (status != Y_PLATFORM_RUNNING && status != Y_PLATFORM_INVALID) {
      result.status = status;
      break;
    }

    // Screen polls are scheduled from emulated time so that they cost the same
    // however fast the host is.
    if (result.cycles < next_poll_cycles) {
      continue;
    }
    do {
      next_poll_cycles += kBootPollCycles;
    } while (next_poll_cycles <= result.cycles);
    if (AdvanceBootToPrompt()) {
      result.did_complete = true;
      break;
    }
  }
  result.elapsed_us = (uint64_t)(esp_timer_get_time() - start_us);
  result.cycles += (uint32_t)(g_platform.ticks - last_ticks);
  return result;
}

// ============================================================================
// Results
// ============================================================================

// The same fields as pico/bench's header where they mean the same, so that
// run.js reads both. target is the chip, as pico/bench's is the SDK platform.
static Y_NOINLINE void LogHeader(void) {
  esp_chip_info_t chip;
  esp_chip_info(&chip);
  BENCH_INFO(
      "header", Y_LOG_UINT("id", g_run_id),
      Y_LOG_STRING("emulator", "yax86"),
      Y_LOG_STRING("target", CONFIG_IDF_TARGET),
      Y_LOG_STRING("opt", YAX86_ESP32_OPT),
      Y_LOG_UINT("guest_ram_kb", kGuestRAMSize / 1024),
      Y_LOG_BOOL("paging", false),
      Y_LOG_STRING(
          "guest_memory", YAX86_ESP32_GUEST_IN_PSRAM ? "psram" : "sram"),
      Y_LOG_STRING("hot", YAX86_ESP32_HOT_IN_IRAM ? "iram" : "flash"),
      Y_LOG_UINT("sys_clk_khz", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000),
      Y_LOG_UINT("state_bytes", sizeof(YPlatformState)),
      Y_LOG_UINT("run", g_num_runs));
  BENCH_INFO(
      "chip", Y_LOG_UINT("id", g_run_id),
      Y_LOG_UINT("revision", chip.revision),
      Y_LOG_UINT("cores", chip.cores),
      Y_LOG_STRING("idf", esp_get_idf_version()),
      Y_LOG_STRING("compiler", __VERSION__),
      Y_LOG_STRING("flash_freq", CONFIG_ESPTOOLPY_FLASHFREQ),
      Y_LOG_UINT("psram_mhz", CONFIG_SPIRAM_SPEED),
      Y_LOG_UINT("psram_bytes", esp_psram_get_size()),
      // Whether EXT_RAM_BSS_ATTR put guest RAM where it was meant to go.
      Y_LOG_BOOL("guest_ram_external", esp_ptr_external_ram(g_guest_ram)));
}

static Y_NOINLINE void LogResult(const BenchResult* r) {
  BENCH_INFO(
      "result", Y_LOG_UINT("id", g_run_id),
      Y_LOG_STRING("workload", "dos-boot"),
      Y_LOG_BOOL("completed", r->did_complete),
      Y_LOG_UINT("elapsed_us", r->elapsed_us),
      Y_LOG_UINT("instructions", r->num_instructions),
      Y_LOG_UINT("cycles", r->cycles));
  if (!r->did_complete) {
    BENCH_WARN(
        "prompt_not_reached", Y_LOG_UINT("id", g_run_id),
        Y_LOG_INT("status", r->status));
  }
}

// How deep the bench task's stack got. FreeRTOS fills a task's stack with a
// known value on creation and reports how much of it was never touched.
static Y_NOINLINE void LogStackUsage(void) {
  const uint32_t unused = uxTaskGetStackHighWaterMark(NULL);
  BENCH_INFO(
      "stack_peak", Y_LOG_UINT("id", g_run_id),
      Y_LOG_UINT("bytes", kBenchTaskStackSize - unused),
      Y_LOG_UINT("total", kBenchTaskStackSize));
}

// ============================================================================
// Startup
// ============================================================================

// Read one line from the host into line, at most max_length bytes and a NUL.
// Returns false for a line too long to hold, which is skipped whole.
static bool ReadHostLine(char* line, uint32_t max_length) {
  uint32_t length = 0;
  bool is_overlong = false;
  for (;;) {
    uint8_t byte;
    if (usb_serial_jtag_read_bytes(&byte, 1, portMAX_DELAY) != 1) {
      continue;
    }
    if (byte == '\r' || byte == '\n') {
      line[length] = '\0';
      return !is_overlong;
    }
    if (length < max_length) {
      line[length++] = (char)byte;
    } else {
      is_overlong = true;
    }
  }
}

// Wait for the host to ask for a run, with the line "id=N cmd=run", and
// return N. Every line the board writes for the run carries the id, so a
// host can tell its run from one an earlier, abandoned capture asked for,
// which would otherwise still be queued here. Anything else is ignored: a
// line from the host is wrapped in newlines (pico/bench/serial.js), so empty
// lines are expected.
static uint32_t WaitForRunRequest(void) {
  for (;;) {
    char line[kMaxHostLineLength + 1];
    if (!ReadHostLine(line, kMaxHostLineLength)) {
      continue;
    }
    YLogfmtPair pairs[kMaxHostLinePairs];
    uint8_t num_pairs;
    if (!YLogfmtParse(line, pairs, kMaxHostLinePairs, &num_pairs)) {
      continue;
    }
    const char* cmd = YLogfmtFind(pairs, num_pairs, "cmd");
    const char* id = YLogfmtFind(pairs, num_pairs, "id");
    uint64_t number;
    if (cmd != NULL && strcmp(cmd, "run") == 0 && id != NULL &&
        YLogfmtParseUInt(id, &number) && number <= UINT32_MAX) {
      return (uint32_t)number;
    }
  }
}

static void BenchTask(Y_UNUSED void* argument) {
  for (;;) {
    g_run_id = WaitForRunRequest();
    ++g_num_runs;
    LogHeader();
    usb_serial_jtag_wait_tx_done(portMAX_DELAY);

    const BenchResult result = RunBenchmark();

    LogResult(&result);
    LogStackUsage();
    BENCH_INFO("done", Y_LOG_UINT("id", g_run_id));
  }
}

void app_main(void) {
  usb_serial_jtag_driver_config_t console_config =
      USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
  console_config.tx_buffer_size = kConsoleBufferSize;
  console_config.rx_buffer_size = kConsoleBufferSize;
  // Installed from app_main, on the first core, so its interrupt is there.
  usb_serial_jtag_driver_install(&console_config);

  g_machine_log_config.write_line = BenchWriteLogLine;
  g_machine_log_config.enabled_modules = 0xFFFFFFFF;
  g_machine_log_config.min_level = Y_LOG_LEVEL_ERROR;
  g_bench_log_config.write_line = BenchWriteLogLine;
  g_bench_log_config.enabled_modules = 0xFFFFFFFF;
  g_bench_log_config.min_level = Y_LOG_LEVEL_INFO;
  YLoggerInit(&g_bench_logger, &g_bench_log_config);

  xTaskCreatePinnedToCore(
      BenchTask, "bench", kBenchTaskStackSize, NULL, configMAX_PRIORITIES - 1,
      NULL, kBenchTaskCore);
}
