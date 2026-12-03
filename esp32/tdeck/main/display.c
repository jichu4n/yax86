#include "display.h"

#include <stdio.h>

#include "console.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lcd.h"

enum {
  // The status row: the panel's last nine rows, set off from the guest's
  // screen by a dark grey line two rows above it.
  kStatusTop = kLcdHeight - kFont4x9Height,
  kStatusSeparatorY = kStatusTop - 2,
  kStatusSeparatorColor = 8,

  kNumCGAColors = 16,
  // A graphics mode's 640 pixels across are drawn as 320.
  kGraphicsColumnsPerPixel = 2,

  // A screenshot is sent as pico/picocalc sends one, which debug.ts reads:
  // runs of one color, RGB565 then the length less one, six hex digits each,
  // 26 runs a line to keep within the logger's 256 bytes.
  kScreenshotMaxRun = 256,
  kScreenshotDigitsPerRun = 6,
  kScreenshotRunsPerLine = 26,

  kDisplayTaskStackSize = 6 * 1024,
  kDisplayTaskPriority = 5,
  kDisplayTaskCore = 0,
};

// The frame buffer, in internal RAM, which the panel's DMA reads.
static uint16_t g_frame_buffer[kLcdHeight][kLcdWidth];

static YVideoState g_frame;
// In the PSRAM: internal RAM has no room beside the frame buffer, and only
// rendering reads it, through the data cache.
EXT_RAM_BSS_ATTR static uint8_t g_frame_vram[Y_VIDEO_CGA_VRAM_SIZE];
static volatile bool g_is_frame_busy;
static DisplayTextRow g_status;
static volatile bool g_is_status_busy;
// The panel's power, as asked for and as it is: the display task brings the
// one in line with the other.
static volatile bool g_should_be_on = true;
static bool g_is_on = true;
// A backlight level asked for, or 0 for none since the last pass.
static volatile uint8_t g_backlight_request;
static uint32_t g_screenshot_id;
static volatile bool g_is_screenshot_busy;

static portMUX_TYPE g_stats_lock = portMUX_INITIALIZER_UNLOCKED;
static DisplayStats g_stats;

static TaskHandle_t g_task;
static const Font4x9Table* g_font;
static uint16_t g_palette[kNumCGAColors];

// The display task's own while it renders a frame: whether the region being
// rendered is a graphics mode's, and the rows written to.
static bool g_is_region_graphics;
// How many rows the last frame drawn took: 225 for text, 200 for graphics.
static uint16_t g_frame_height;
static uint16_t g_dirty_first_row;
static uint16_t g_dirty_end_row;

// ============================================================================
// The display task
// ============================================================================

static void MarkDirty(uint16_t first_row, uint16_t end_row) {
  if (first_row < g_dirty_first_row) {
    g_dirty_first_row = first_row;
  }
  if (end_row > g_dirty_end_row) {
    g_dirty_end_row = end_row;
  }
}

static void BeginRenderRegion(YVideoState* video, YVideoRegion region) {
  (void)region;
  g_is_region_graphics =
      YVideoGetModeMetadata(video)->type == Y_VIDEO_MODE_GRAPHICS;
}

static void EndRenderRegion(YVideoState* video) { (void)video; }

// Two neighboring pixels of a graphics mode as one. In the 320x200 modes they
// are always the same pixel, doubled; in 640x200 a one-pixel line is kept at
// half its brightness.
static uint16_t GraphicsBlend(YVideoRGB left, YVideoRGB right) {
  return LcdColor(
      (uint8_t)((left.r + right.r) / 2), (uint8_t)((left.g + right.g) / 2),
      (uint8_t)((left.b + right.b) / 2));
}

static void WritePixels(
    YVideoState* video, YVideoPosition origin, const YVideoRGB* pixels,
    uint8_t num_pixels) {
  (void)video;
  // Text is no taller than the status row's top, and graphics 200 rows.
  if (origin.y >= kStatusSeparatorY) {
    return;
  }
  uint16_t* row = g_frame_buffer[origin.y];
  if (g_is_region_graphics) {
    for (uint8_t i = 0; i + 1 < num_pixels; i += kGraphicsColumnsPerPixel) {
      const uint16_t x = (uint16_t)((origin.x + i) / kGraphicsColumnsPerPixel);
      if (x < kLcdWidth) {
        row[x] = GraphicsBlend(pixels[i], pixels[i + 1]);
      }
    }
  } else {
    for (uint8_t i = 0; i < num_pixels && origin.x + i < kLcdWidth; ++i) {
      row[origin.x + i] = LcdColor(pixels[i].r, pixels[i].g, pixels[i].b);
    }
  }
  MarkDirty(origin.y, (uint16_t)(origin.y + 1));
}

static void SendDirtyRows(void) {
  if (g_dirty_end_row <= g_dirty_first_row) {
    return;
  }
  const int64_t start_us = esp_timer_get_time();
  LcdDrawRows(&g_frame_buffer[0][0], g_dirty_first_row, g_dirty_end_row);
  const int64_t send_us = esp_timer_get_time() - start_us;
  taskENTER_CRITICAL(&g_stats_lock);
  g_stats.send_us += (uint64_t)send_us;
  g_stats.num_rows_sent += g_dirty_end_row - g_dirty_first_row;
  taskEXIT_CRITICAL(&g_stats_lock);
  g_dirty_first_row = kLcdHeight;
  g_dirty_end_row = 0;
}

// Clear the rows below a frame shorter than the last, which it would leave
// as they were: going from text, 225 rows, to graphics, 200, the core redraws
// the 200 and nothing else.
static void ClearBelowFrame(void) {
  const uint16_t height = YVideoGetFrameSize(&g_frame).height;
  const uint16_t end =
      (uint16_t)(height < kStatusSeparatorY ? height : kStatusSeparatorY);
  if (end < g_frame_height) {
    for (uint16_t y = end; y < g_frame_height; ++y) {
      for (uint16_t x = 0; x < kLcdWidth; ++x) {
        g_frame_buffer[y][x] = 0;
      }
    }
    MarkDirty(end, g_frame_height);
  }
  g_frame_height = end;
}

static void DrawFrame(void) {
  const int64_t start_us = esp_timer_get_time();
  ClearBelowFrame();
  YVideoRender(&g_frame);
  const int64_t render_us = esp_timer_get_time() - start_us;
  taskENTER_CRITICAL(&g_stats_lock);
  g_stats.render_us += (uint64_t)render_us;
  ++g_stats.num_frames_drawn;
  taskEXIT_CRITICAL(&g_stats_lock);
}

static void DrawStatus(void) {
  for (uint8_t column = 0; column < kDisplayColumns; ++column) {
    const uint8_t attr = g_status.attrs[column];
    const uint16_t fg = g_palette[attr & 0x0F];
    const uint16_t bg = g_palette[attr >> 4];
    const uint8_t* glyph = (*g_font)[g_status.chars[column]];
    for (uint8_t y = 0; y < kFont4x9Height; ++y) {
      uint16_t* pixel = &g_frame_buffer[kStatusTop + y][column * kFont4x9Width];
      for (uint8_t x = 0; x < kFont4x9Width; ++x) {
        pixel[x] = (glyph[y] & (0x8 >> x)) ? fg : bg;
      }
    }
  }
  MarkDirty(kStatusTop, kLcdHeight);
}

static char g_runs[kScreenshotRunsPerLine * kScreenshotDigitsPerRun + 1];
static uint8_t g_num_runs;

static void FlushRuns(uint32_t id) {
  if (g_num_runs == 0) {
    return;
  }
  Y_LOG_REPLY(&g_display_logger, id, "screenshot", Y_LOG_STRING("runs", g_runs));
  g_num_runs = 0;
}

static void AddRun(uint32_t id, uint16_t color, uint16_t length) {
  snprintf(
      &g_runs[g_num_runs * kScreenshotDigitsPerRun],
      kScreenshotDigitsPerRun + 1, "%04X%02X", LcdColorToRGB565(color),
      (uint8_t)(length - 1));
  if (++g_num_runs == kScreenshotRunsPerLine) {
    FlushRuns(id);
  }
}

static void SendScreenshot(uint32_t id) {
  Y_LOG_REPLY(
      &g_display_logger, id, "screenshot", Y_LOG_UINT("width", kLcdWidth),
      Y_LOG_UINT("height", kLcdHeight), Y_LOG_STRING("format", "rgb565_runs"),
      Y_LOG_STRING("source", "frame_buffer"));
  g_num_runs = 0;
  const uint16_t* pixels = &g_frame_buffer[0][0];
  uint16_t color = pixels[0];
  uint16_t length = 0;
  for (uint32_t i = 0; i < (uint32_t)kLcdWidth * kLcdHeight; ++i) {
    if (length > 0 && (pixels[i] != color || length == kScreenshotMaxRun)) {
      AddRun(id, color, length);
      length = 0;
    }
    color = pixels[i];
    ++length;
  }
  AddRun(id, color, length);
  FlushRuns(id);
  Y_LOG_REPLY(&g_display_logger, id, "screenshot", Y_LOG_STRING("status", "ok"));
}

static void DisplayTask(void* argument) {
  (void)argument;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const uint8_t backlight =
        __atomic_exchange_n(&g_backlight_request, 0, __ATOMIC_ACQ_REL);
    if (backlight != 0) {
      LcdSetBacklight(backlight);
    }
    const bool should_be_on = __atomic_load_n(&g_should_be_on, __ATOMIC_ACQUIRE);
    if (should_be_on != g_is_on) {
      g_is_on = should_be_on;
      LcdSetPower(should_be_on);
      if (!should_be_on) {
        taskENTER_CRITICAL(&g_stats_lock);
        ++g_stats.num_blanks;
        taskEXIT_CRITICAL(&g_stats_lock);
      }
    }
    // Only what was handed over before this pass is drawn and given back: a
    // flag set meanwhile is left for the next pass, which its notification
    // brings.
    const bool has_frame = __atomic_load_n(&g_is_frame_busy, __ATOMIC_ACQUIRE);
    const bool has_status =
        __atomic_load_n(&g_is_status_busy, __ATOMIC_ACQUIRE);
    if (has_frame) {
      DrawFrame();
    }
    if (has_status) {
      DrawStatus();
    }
    SendDirtyRows();
    // Given back only once on the panel, so a screenshot is never taken from
    // rows half drawn.
    if (has_frame) {
      __atomic_store_n(&g_is_frame_busy, false, __ATOMIC_RELEASE);
    }
    if (has_status) {
      __atomic_store_n(&g_is_status_busy, false, __ATOMIC_RELEASE);
    }
    if (__atomic_load_n(&g_is_screenshot_busy, __ATOMIC_ACQUIRE)) {
      SendScreenshot(g_screenshot_id);
      __atomic_store_n(&g_is_screenshot_busy, false, __ATOMIC_RELEASE);
    }
  }
}

// ============================================================================
// The emulator's task
// ============================================================================

static void HandOver(volatile bool* is_busy) {
  __atomic_store_n(is_busy, true, __ATOMIC_RELEASE);
  xTaskNotifyGive(g_task);
}

void DisplayStart(Font4x9 font) {
  g_font = Font4x9Glyphs(font);
  for (uint8_t i = 0; i < kNumCGAColors; ++i) {
    const YVideoRGB rgb = YVideoDefaultConfig.cga_palette[i];
    g_palette[i] = LcdColor(rgb.r, rgb.g, rgb.b);
  }
  // The frame buffer is zeros, black, until the first frame.
  LcdInit(&g_frame_buffer[0][0]);
  for (uint16_t x = 0; x < kLcdWidth; ++x) {
    g_frame_buffer[kStatusSeparatorY][x] = g_palette[kStatusSeparatorColor];
  }
  g_dirty_first_row = kStatusSeparatorY;
  g_dirty_end_row = kStatusSeparatorY + 1;
  SendDirtyRows();
  static StaticTask_t task;
  static StackType_t stack[kDisplayTaskStackSize];
  g_task = xTaskCreateStaticPinnedToCore(
      DisplayTask, "display", kDisplayTaskStackSize, NULL,
      kDisplayTaskPriority, stack, &task, kDisplayTaskCore);
}

bool DisplaySendFrame(YVideoState* video) {
  if (video->dirty_state.status == Y_VIDEO_CLEAN) {
    return true;
  }
  if (__atomic_load_n(&g_is_frame_busy, __ATOMIC_ACQUIRE)) {
    taskENTER_CRITICAL(&g_stats_lock);
    ++g_stats.num_frames_late;
    taskEXIT_CRITICAL(&g_stats_lock);
    return false;
  }
  YVideoCopyForRender(video, &g_frame, g_frame_vram);
  // Rendered on the display task, so what it logs goes through that task's
  // logger rather than the machine's.
  g_frame.config.logger = &g_display_logger;
  g_frame.config.begin_render_region = BeginRenderRegion;
  g_frame.config.write_pixels = WritePixels;
  g_frame.config.end_render_region = EndRenderRegion;
  HandOver(&g_is_frame_busy);
  return true;
}

void DisplaySetPower(bool is_on) {
  __atomic_store_n(&g_should_be_on, is_on, __ATOMIC_RELEASE);
  xTaskNotifyGive(g_task);
}

void DisplaySetBacklight(uint8_t level) {
  __atomic_store_n(&g_backlight_request, level, __ATOMIC_RELEASE);
  xTaskNotifyGive(g_task);
}

DisplayTextRow* DisplayBeginStatus(void) {
  return __atomic_load_n(&g_is_status_busy, __ATOMIC_ACQUIRE) ? NULL
                                                              : &g_status;
}

void DisplayEndStatus(void) { HandOver(&g_is_status_busy); }

bool DisplaySendScreenshot(uint32_t id) {
  if (__atomic_load_n(&g_is_screenshot_busy, __ATOMIC_ACQUIRE)) {
    return false;
  }
  g_screenshot_id = id;
  HandOver(&g_is_screenshot_busy);
  return true;
}

DisplayStats DisplayGetStats(void) {
  taskENTER_CRITICAL(&g_stats_lock);
  const DisplayStats stats = g_stats;
  taskEXIT_CRITICAL(&g_stats_lock);
  return stats;
}
