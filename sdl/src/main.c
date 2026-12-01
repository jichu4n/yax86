#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "app_log.h"
#include "audio.h"
#include "core/platform.h"
#include "core/video.h"
#include "display.h"
#include "floppy.h"
#include "harddisk.h"
#include "input.h"

// 1MB of internal address space (covers conventional memory + video RAM + BIOS)
#define INTERNAL_RAM_SIZE (1024 * 1024)
static uint8_t g_memory[INTERNAL_RAM_SIZE];
static YPlatformState g_platform;
static bool g_running = true;
// Set once the emulated machine can no longer make progress. The window stays
// open and keeps rendering, but the platform is no longer ticked.
static bool g_cpu_stopped = false;

const YLogModule kAppLogModule = {
    .id = Y_LOG_FIRST_HOST_MODULE_ID,
    .name = "sdl",
};
YLogger g_app_logger;

static YLoggerConfig g_logger_config;

// Log sink. Under Emscripten, stdout is routed to the browser console.
static void MainWriteLogLine(
    Y_UNUSED void* context, Y_UNUSED YLogKind kind,
    Y_UNUSED const YLogModule* module, Y_UNUSED YLogLevel level,
    const char* line, Y_UNUSED size_t length) {
  printf("%s\n", line);
}

enum {
  // Nanoseconds in a second, for turning elapsed real time into guest cycles.
  kNanosecondsPerSecond = 1000000000,

  // The most guest time one pass may run, in nanoseconds. A gap longer than
  // this - a backgrounded tab, a stall - is dropped rather than made up, so
  // that coming back does not turn into a burst of catch-up emulation.
  kMaxCatchUpNs = kNanosecondsPerSecond / 10,

  // The least time that must have passed before there is anything worth doing.
  //
  // The emulated display refreshes sixty times a second, so stepping the
  // machine faster than that draws nothing new - and it is not free. With idle
  // skipping on, a pass costs about one trip round the guest's idle loop
  // whether it was handed a sixtieth of a second of guest time or a
  // two-hundredth, so an idle machine's cost tracks how often we are called
  // rather than how much time we run. requestAnimationFrame is meant to be the
  // display's rate, but on a machine whose compositor has no vsync to lock to
  // it can fire three times as often.
  //
  // Slightly under a sixtieth of a second, so that a callback arriving a hair
  // early is trimmed rather than deferred to the next one - deferring would
  // halve the rate instead of capping it.
  kMinStepNs = kNanosecondsPerSecond / 70,

  // Wall-clock window over which --speed max measures sustained throughput.
  kMaxSpeedWindowNs = kNanosecondsPerSecond / 4,
  // Default upper cap for --speed max, matching the fastest fixed preset.
  kMaxSpeedDefaultCapCyclesPerPITTick = 16 * Y_PLATFORM_CYCLES_PER_PIT_TICK,
  // Target host utilization and window step-down threshold (in percent) for
  // --speed max. The deadband between them avoids oscillating on small timing
  // jitter while leaving headroom for rendering.
  kMaxSpeedTargetUtilizationPercent = 80,
  kMaxSpeedStepDownUtilizationPercent = 85,
  // Batches averaging more than this many CPU cycles per retired instruction
  // are dominated by HLT waits or bulk REP runs, so --speed max excludes them
  // from throughput window measurements (per-frame overruns still step down
  // immediately regardless of instruction mix).
  kMaxCyclesPerBusyInstruction = 64,
};

// Whether --speed max is active, its configured upper cap, and its throughput
// window state.
static bool g_is_max_speed = false;
static uint32_t g_max_speed_cap = kMaxSpeedDefaultCapCyclesPerPITTick;
static uint64_t g_max_speed_window_wall_ns = 0;
static uint64_t g_max_speed_window_busy_ns = 0;
static uint64_t g_max_speed_window_cycles = 0;

// The video adapter installed in the emulated machine, and its metadata.
static YVideoAdapter g_video_adapter = Y_VIDEO_ADAPTER_CGA;
static const YVideoAdapterMetadata* g_video_adapter_metadata = NULL;

static void MainWritePixels(
    Y_UNUSED struct YVideoState* video, YVideoPosition origin,
    const YVideoRGB* pixels, uint8_t num_pixels) {
  DisplayPutPixels(origin.x, origin.y, pixels, num_pixels);
}

static void MainBeginRenderRegion(
    Y_UNUSED struct YVideoState* video, YVideoRegion region) {
  DisplayBeginRegion(
      region.origin.x, region.origin.y, region.width, region.height);
}

static void MainEndRenderRegion(Y_UNUSED struct YVideoState* video) {
  DisplayEndRegion();
}

static void MainSetPCSpeakerFrequency(
    Y_UNUSED YPlatformState* platform, uint32_t frequency_hz) {
  AudioSetFrequency(frequency_hz);
}

static void MainResetMaxSpeedWindow(void) {
  g_max_speed_window_wall_ns = 0;
  g_max_speed_window_busy_ns = 0;
  g_max_speed_window_cycles = 0;
}

static void MainSetMaxSpeedRatio(
    uint32_t new_ratio, const char* reason, uint32_t measured_ratio) {
  if (new_ratio < Y_PLATFORM_CYCLES_PER_PIT_TICK) {
    new_ratio = Y_PLATFORM_CYCLES_PER_PIT_TICK;
  } else if (new_ratio > g_max_speed_cap) {
    new_ratio = g_max_speed_cap;
  }
  const uint32_t old_ratio = g_platform.cycles_per_pit_tick;
  if (new_ratio == old_ratio) {
    return;
  }
  YPlatformSetCyclesPerPITTick(&g_platform, new_ratio);
  APP_DEBUG(
      "speed_ratio_changed", Y_LOG_UINT("old", old_ratio),
      Y_LOG_UINT("new", g_platform.cycles_per_pit_tick),
      Y_LOG_UINT("measured", measured_ratio), Y_LOG_STRING("reason", reason));
}

// Adjust cycles_per_pit_tick under --speed max from recent non-idle throughput,
// leaving headroom for rendering and capping at g_max_speed_cap (defaulting to
// kMaxSpeedDefaultCapCyclesPerPITTick). Stepping up jumps directly to the
// measured target in one window; on a desktop that is harmless because the
// per-frame overrun check catches any overshoot on the very next frame,
// regardless of instruction mix.
static void MainUpdateMaxSpeed(
    uint64_t wall_ns, uint64_t busy_ns, uint32_t run_cycles,
    uint32_t active_cycles, uint64_t run_instructions) {
  if (active_cycles == 0 || busy_ns == 0) {
    return;
  }
  const uint32_t current = g_platform.cycles_per_pit_tick;
  // Step down immediately whenever a frame's emulation time exceeds its
  // wall-clock slice, regardless of instruction mix (so REP-heavy or slow
  // frames react before guest time falls behind). A single host hiccup (such
  // as OS preemption during a frame) also triggers this and temporarily drops
  // the ratio until the next kMaxSpeedWindowNs window recovers it, which is
  // harmless on a desktop.
  if (busy_ns > wall_ns && current > Y_PLATFORM_CYCLES_PER_PIT_TICK) {
    const uint32_t measured = (uint32_t)((uint64_t)current * wall_ns / busy_ns);
    uint32_t reduced = measured * kMaxSpeedTargetUtilizationPercent / 100;
    if (reduced >= current) {
      reduced = current - 1;
    }
    MainSetMaxSpeedRatio(reduced, "overrun", measured);
    MainResetMaxSpeedWindow();
    return;
  }
  // Ignore mostly-idle frames (where idle-skip sync overhead dominates busy_ns)
  // and HLT/bulk-REP frames whose cycle rate does not reflect sustained CPU
  // execution.
  if (active_cycles < run_cycles / 2 ||
      run_instructions * kMaxCyclesPerBusyInstruction < active_cycles) {
    return;
  }
  g_max_speed_window_wall_ns += wall_ns;
  g_max_speed_window_busy_ns += busy_ns;
  g_max_speed_window_cycles += active_cycles;
  if (g_max_speed_window_wall_ns < kMaxSpeedWindowNs) {
    return;
  }
  // Target kMaxSpeedTargetUtilizationPercent of measured host throughput so
  // frame pacing and rendering stay smooth.
  const double measured_ratio =
      (double)g_max_speed_window_cycles * Y_PLATFORM_CYCLES_PER_PIT_TICK *
      kNanosecondsPerSecond /
      ((double)g_max_speed_window_busy_ns * Y_PLATFORM_CPU_CYCLES_PER_SECOND);
  const double target_double =
      measured_ratio * kMaxSpeedTargetUtilizationPercent / 100.0;
  const uint32_t target = target_double >= g_max_speed_cap ? g_max_speed_cap
                          : target_double <= Y_PLATFORM_CYCLES_PER_PIT_TICK
                              ? Y_PLATFORM_CYCLES_PER_PIT_TICK
                              : (uint32_t)target_double;
  const uint32_t measured_uint = measured_ratio >= (double)UINT32_MAX
                                     ? UINT32_MAX
                                     : (uint32_t)measured_ratio;
  if (target > current) {
    MainSetMaxSpeedRatio(target, "throughput", measured_uint);
  } else if (
      target < current &&
      g_max_speed_window_busy_ns * 100 >
          g_max_speed_window_wall_ns * kMaxSpeedStepDownUtilizationPercent) {
    MainSetMaxSpeedRatio(target, "utilization", measured_uint);
  }
  MainResetMaxSpeedWindow();
}

void MainTick(void) {
  SDL_Event event;

  // 1. Process Events
  while (SDL_PollEvent(&event)) {
    if (event.type == SDL_EVENT_QUIT) {
      g_running = false;
#ifdef __EMSCRIPTEN__
      emscripten_cancel_main_loop();
#endif
    } else {
      // Browsers refuse to start audio until the user has interacted with the
      // page, so a beep during POST would be dropped and the device would stay
      // suspended. Any input is the gesture that lets it start.
      AudioResume();
      InputHandleEvent(&event, &g_platform);
    }
  }

  if (!g_running) return;

  // 2. Run CPU Instructions
  //
  // How much guest time to run comes from the wall clock, not from how often
  // the host calls us. Under Emscripten that is requestAnimationFrame, which
  // runs at whatever the display does - sixty times a second on one machine
  // and a hundred and forty on another - so a fixed budget per callback would
  // run the machine at whatever multiple of real time the display happens to
  // be, and the guest's clock along with it.
  static uint64_t last_ns = 0;
  const uint64_t now_ns = SDL_GetTicksNS();
  // Called again before there is a step's worth of time to run. Events have
  // been pumped, which is what keeps input responsive; there is nothing else
  // to do until the clock catches up.
  if (last_ns != 0 && now_ns - last_ns < kMinStepNs) {
    return;
  }
  uint64_t elapsed_ns = last_ns == 0 ? 0 : now_ns - last_ns;
  last_ns = now_ns;
  if (elapsed_ns > kMaxCatchUpNs) {
    elapsed_ns = kMaxCatchUpNs;
  }
  uint32_t remaining_ticks =
      (uint32_t)(elapsed_ns * YPlatformGetCPUCyclesPerSecond(&g_platform) /
                 kNanosecondsPerSecond);
  const uint32_t run_start_ticks = g_platform.ticks;
  const uint32_t run_start_idle_skipped = g_platform.idle_skipped_cycles;
  const uint64_t run_start_instructions =
      YCPUNumInstructionsRetired(&g_platform.cpu);
  const uint64_t run_start_ns = SDL_GetTicksNS();
  while (!g_cpu_stopped && remaining_ticks > 0) {
    const uint32_t start_tick = g_platform.ticks;
    const YPlatformRunStatus status =
        YPlatformRun(&g_platform, remaining_ticks);
    // Unsigned subtraction, so this stays correct across a tick counter wrap.
    const uint32_t consumed_ticks = g_platform.ticks - start_tick;
    remaining_ticks -=
        consumed_ticks < remaining_ticks ? consumed_ticks : remaining_ticks;

    if (status == Y_PLATFORM_RUNNING) {
      // Ran the frame's full budget without stopping.
      break;
    }
    if (status == Y_PLATFORM_INVALID) {
      // Not fatal here. The 8088 has no invalid opcode exception, so a real
      // machine would keep going, and YCPUTick() has already logged it. The
      // offending tick was counted, so resuming makes progress.
      continue;
    }
    // Anything else means the machine cannot make progress. Stop ticking it,
    // but keep rendering so the final screen stays up.
    // Through the platform's logger, which adds where the CPU stopped.
    Y_LOG(
        &g_platform.logger, &kAppLogModule, Y_LOG_LEVEL_ERROR,
        "execution_stopped", Y_LOG_INT("status", status));
    g_cpu_stopped = true;
  }
  if (g_is_max_speed && !g_cpu_stopped && elapsed_ns > 0) {
    const uint64_t run_ns = SDL_GetTicksNS() - run_start_ns;
    const uint32_t run_cycles = g_platform.ticks - run_start_ticks;
    const uint32_t skipped_cycles =
        g_platform.idle_skipped_cycles - run_start_idle_skipped;
    const uint32_t active_cycles =
        run_cycles > skipped_cycles ? run_cycles - skipped_cycles : 0;
    const uint64_t run_instructions =
        YCPUNumInstructionsRetired(&g_platform.cpu) - run_start_instructions;
    MainUpdateMaxSpeed(
        elapsed_ns, run_ns, run_cycles, active_cycles, run_instructions);
  }

  // 3. Render
  // Bring the CRT beam up to the current cycle before drawing from it. The
  // platform advances devices only when they have something to do, so without
  // this the blink phase would lag by however long the frame took.
  YPlatformSync(&g_platform);
  YVideoRender(&g_platform.video);  // Update virtual buffer
  DisplayRender();                  // Update screen
}

static const struct {
  const char* name;
  uint32_t multiplier;
} kSpeeds[] = {
    {"1x", 1}, {"2x", 2}, {"4x", 4}, {"8x", 8}, {"16x", 16},
};

static bool MainParseFixedSpeed(
    const char* value, uint32_t* cycles_per_pit_tick) {
  for (size_t i = 0; i < sizeof(kSpeeds) / sizeof(kSpeeds[0]); ++i) {
    if (strcasecmp(value, kSpeeds[i].name) == 0) {
      *cycles_per_pit_tick =
          kSpeeds[i].multiplier * Y_PLATFORM_CYCLES_PER_PIT_TICK;
      return true;
    }
  }
  return false;
}

static bool MainParseSpeed(
    const char* value, uint32_t* cycles_per_pit_tick, bool* is_max_speed,
    uint32_t* max_speed_cap) {
  if (strcasecmp(value, "max") == 0) {
    *cycles_per_pit_tick = Y_PLATFORM_CYCLES_PER_PIT_TICK;
    *is_max_speed = true;
    *max_speed_cap = kMaxSpeedDefaultCapCyclesPerPITTick;
    return true;
  }
  if (strncasecmp(value, "max:", 4) == 0) {
    uint32_t cap = 0;
    if (!MainParseFixedSpeed(value + 4, &cap)) {
      return false;
    }
    *cycles_per_pit_tick = Y_PLATFORM_CYCLES_PER_PIT_TICK;
    *is_max_speed = true;
    *max_speed_cap = cap;
    return true;
  }
  if (MainParseFixedSpeed(value, cycles_per_pit_tick)) {
    *is_max_speed = false;
    return true;
  }
  return false;
}

static void MainPrintUsage(const char* program_name) {
  fprintf(
      stderr,
      "Usage: %s [floppy image] [--fd-type 360k|720k|1.2m|1.44m (default: "
      "360k)] [--speed 1x|2x|4x|8x|16x|max[:cap] (default: 1x, max cap: "
      "16x)] [--mda|--cga] [--hdd [image]] [--no-hdd]\n",
      program_name);
}

int main(int argc, char* argv[]) {
  // Logging comes first, so that anything after it can log. All modules are
  // enabled, but only errors are shown by default - raise min_level to
  // Y_LOG_LEVEL_WARN, Y_LOG_LEVEL_INFO or Y_LOG_LEVEL_DEBUG to see more, or
  // narrow enabled_modules to a specific module.
  g_logger_config.write_line = MainWriteLogLine;
  g_logger_config.enabled_modules = 0xFFFFFFFF;
  g_logger_config.min_level = Y_LOG_LEVEL_ERROR;
  YLoggerInit(&g_app_logger, &g_logger_config);

  const char* floppy_path = kDefaultFloppyImagePath;
  YFDCDriveType floppy_drive_type = Y_FDC_DRIVE_TYPE_360KB;
  uint32_t cycles_per_pit_tick = Y_PLATFORM_CYCLES_PER_PIT_TICK;
  // The machine has a hard disk unless asked otherwise. Under Emscripten there
  // is no command line at all, so anything gated behind a flag would be
  // unreachable in the browser.
  bool attach_hard_disk = true;
  // NULL means a blank disk, which is what the default gives.
  const char* hard_disk_path = NULL;
  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "--cga") == 0) {
      g_video_adapter = Y_VIDEO_ADAPTER_CGA;
    } else if (strcmp(argv[i], "--mda") == 0) {
      g_video_adapter = Y_VIDEO_ADAPTER_MDA;
    } else if (strcmp(argv[i], "--fd-type") == 0 && i + 1 < argc) {
      const char* value = argv[++i];
      if (!FloppyParseDriveType(value, &floppy_drive_type)) {
        APP_ERROR("invalid_floppy_drive_type", Y_LOG_STRING("type", value));
        MainPrintUsage(argv[0]);
        return 1;
      }
    } else if (strcmp(argv[i], "--speed") == 0 && i + 1 < argc) {
      const char* value = argv[++i];
      if (!MainParseSpeed(
              value, &cycles_per_pit_tick, &g_is_max_speed, &g_max_speed_cap)) {
        APP_ERROR("invalid_speed", Y_LOG_STRING("speed", value));
        MainPrintUsage(argv[0]);
        return 1;
      }
    } else if (strcmp(argv[i], "--hdd") == 0) {
      attach_hard_disk = true;
      // An image path may follow, but --hdd on its own is a blank disk.
      if (i + 1 < argc && argv[i + 1][0] != '-') {
        hard_disk_path = argv[++i];
      }
    } else if (strcmp(argv[i], "--no-hdd") == 0) {
      attach_hard_disk = false;
    } else if (argv[i][0] == '-') {
      APP_ERROR("unknown_option", Y_LOG_STRING("option", argv[i]));
      MainPrintUsage(argv[0]);
      return 1;
    } else {
      floppy_path = argv[i];
    }
  }
  g_video_adapter_metadata = &YVideoAdapterMetadataTable[g_video_adapter];

  if (!DisplayInit(
          g_video_adapter_metadata->frame_buffer_width,
          g_video_adapter_metadata->frame_buffer_height)) {
    APP_ERROR("display_init_failed");
    return 1;
  }

  // A machine with no sound card still boots, so audio failing is not fatal.
  const bool audio_available = AudioInit();

  // Initialize Memory
  memset(g_memory, 0, INTERNAL_RAM_SIZE);

  // Initialize Platform. The caller zeroes the state and fills in its config;
  // nothing inside zeroes anything, because every module's state is a field of
  // this one.
  static const YPlatformState kEmptyPlatform = {0};
  g_platform = kEmptyPlatform;
  YPlatformConfig* config = &g_platform.config;
  config->logger_config = &g_logger_config;
  config->direct_memory_size =
      640 * 1024;  // Use max allowed conventional memory
  config->direct_memory = g_memory;
  // Video memory is a window into the same array, above conventional memory.
  config->vram = g_memory + g_video_adapter_metadata->vram_address;
  if (audio_available) {
    config->set_pc_speaker_frequency = MainSetPCSpeakerFrequency;
  }
  config->video_adapter = g_video_adapter;
  config->floppy_drive_types[0] = floppy_drive_type;

  if (!YPlatformInit(&g_platform)) {
    APP_ERROR("platform_init_failed");
    AudioQuit();
    DisplayQuit();
    return 1;
  }
  YPlatformSetCyclesPerPITTick(&g_platform, cycles_per_pit_tick);
  // An idle DOS prompt otherwise costs a full frame's worth of emulation to
  // produce nothing, because DOS waits for a keystroke by polling rather than
  // halting. This machine has a host to be a good citizen on - in the browser
  // it is a background tab's share of a laptop - so it takes the skip.
  YPlatformSetDOSIdleSkip(&g_platform, true);

  APP_DEBUG(
      "started", Y_LOG_UINT("memory_kb", config->direct_memory_size / 1024),
      Y_LOG_UINT("cycles_per_pit_tick", g_platform.cycles_per_pit_tick),
      Y_LOG_BOOL("max_speed", g_is_max_speed),
      Y_LOG_UINT(
          "max_cycles_per_pit_tick",
          g_is_max_speed ? g_max_speed_cap : g_platform.cycles_per_pit_tick));

  // Mount the boot floppy. Without one the BIOS still runs, so a failure here
  // is reported but not fatal.
  if (FloppyMount(&g_platform, floppy_path)) {
    APP_DEBUG("floppy_mounted", Y_LOG_STRING("path", floppy_path));
  }

  if (attach_hard_disk) {
    if (HardDiskAttach(&g_platform, hard_disk_path)) {
      APP_DEBUG(
          "hard_disk_attached",
          Y_LOG_STRING("path", hard_disk_path ? hard_disk_path : ""),
          Y_LOG_BOOL("blank", hard_disk_path == NULL));
    }
  }

  // YPlatformInit initializes sub-modules, including video. Video memory comes
  // from the config, but the display is ours, so hook up the pixel sink here.
  g_platform.video.config.write_pixels = MainWritePixels;
  g_platform.video.config.begin_render_region = MainBeginRenderRegion;
  g_platform.video.config.end_render_region = MainEndRenderRegion;

#ifdef __EMSCRIPTEN__
  emscripten_set_main_loop(MainTick, 0, 1);
#else
  while (g_running) {
    MainTick();
    // 4. Delay
    SDL_Delay(16);  // ~60 FPS cap
  }
#endif

  AudioQuit();
  DisplayQuit();
  return 0;
}
