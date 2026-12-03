#include "keyboard.h"

#include "board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

enum {
  // The controller's commands: raw mode answers each read with the whole
  // matrix, a byte a column and a bit a row, set while held.
  kControllerRawModeCommand = 0x03,
  // The backlight, its level the next byte. The controller's handler for it
  // falls through into the next command's and reads one more byte, which
  // missing reads as -1 and changes nothing.
  kControllerBacklightCommand = 0x01,
  kControllerI2cHz = 100000,
  kControllerTimeoutMs = 50,
  // Raw mode is asked for again now and then, in case the controller has
  // restarted and come back in key mode, whose reads look the same at rest.
  kRawModeRefreshMs = 2000,

  // The controller scans the matrix in about 35ms, a millisecond a key, so
  // reading more often than this only reads the same scan again.
  kPollMs = 10,

  // Trackball edges, counted on both edges of each direction's pulses, a
  // step takes. Two pulses: one alone moves too readily.
  kTrackballEdgesPerStep = 4,

  kQueueLength = 64,
  kTaskStackSize = 4096,
  kTaskPriority = 4,
  kTaskCore = 0,
};

static const char* const kKeyNames[kKeyNumKeys] = {
    "q", "w", "sym", "a", "alt", "space", "mic",
    "e", "s", "d", "p", "x", "z", "lshift",
    "r", "g", "t", "rshift", "v", "c", "f",
    "u", "h", "y", "enter", "b", "n", "j",
    "o", "l", "i", "backspace", "dollar", "m", "k",
    "trackball_up", "trackball_down", "trackball_left", "trackball_right",
    "trackball_click",
};

static const uint8_t kTrackballPins[4] = {
    kBoardTrackballUpPin, kBoardTrackballDownPin, kBoardTrackballLeftPin,
    kBoardTrackballRightPin};

static QueueHandle_t g_queue;
static StaticQueue_t g_queue_storage;
static uint8_t g_queue_buffer[kQueueLength * sizeof(KeyboardEvent)];
static i2c_master_dev_handle_t g_controller;

static portMUX_TYPE g_stats_lock = portMUX_INITIALIZER_UNLOCKED;
static KeyboardStats g_stats;

static volatile uint32_t g_trackball_edges[4];

// A backlight level asked for and not yet sent, or kNoBacklightRequest.
enum { kNoBacklightRequest = -1 };
static volatile int16_t g_backlight_request = kNoBacklightRequest;

static void IRAM_ATTR OnTrackballEdge(void* argument) {
  ++g_trackball_edges[(uintptr_t)argument];
}

static void Queue(uint8_t key, bool is_pressed) {
  const KeyboardEvent event = {.key = key, .is_pressed = is_pressed};
  const bool did_queue = xQueueSend(g_queue, &event, 0) == pdTRUE;
  taskENTER_CRITICAL(&g_stats_lock);
  if (did_queue) {
    ++g_stats.num_events;
  } else {
    ++g_stats.num_dropped;
  }
  taskEXIT_CRITICAL(&g_stats_lock);
}

static bool IsHeld(const uint8_t matrix[kKeyboardNumColumns], uint8_t column,
                   uint8_t row) {
  return (matrix[column] >> row) & 1;
}

// Whether the key at column, row is a corner of a rectangle all four of whose
// corners read as held.
static bool IsInRectangle(
    const uint8_t matrix[kKeyboardNumColumns], uint8_t column, uint8_t row) {
  for (uint8_t other_column = 0; other_column < kKeyboardNumColumns;
       ++other_column) {
    if (other_column == column || !IsHeld(matrix, other_column, row)) {
      continue;
    }
    // Rows held in both columns, other than this one.
    const uint8_t shared =
        (uint8_t)(matrix[column] & matrix[other_column] & ~(1u << row));
    if (shared != 0) {
      return true;
    }
  }
  return false;
}

// Take a scan, queueing what changed against what was accepted before.
static void TakeScan(
    const uint8_t scan[kKeyboardNumColumns],
    uint8_t accepted[kKeyboardNumColumns]) {
  for (uint8_t column = 0; column < kKeyboardNumColumns; ++column) {
    for (uint8_t row = 0; row < kKeyboardNumRows; ++row) {
      const bool was_held = IsHeld(accepted, column, row);
      const bool is_held = IsHeld(scan, column, row);
      const uint8_t key = (uint8_t)(column * kKeyboardNumRows + row);
      if (was_held && !is_held) {
        accepted[column] &= (uint8_t)~(1u << row);
        Queue(key, false);
      } else if (!was_held && is_held) {
        if (IsInRectangle(scan, column, row)) {
          taskENTER_CRITICAL(&g_stats_lock);
          ++g_stats.num_ghost_holds;
          taskEXIT_CRITICAL(&g_stats_lock);
          continue;
        }
        accepted[column] |= (uint8_t)(1u << row);
        Queue(key, true);
      }
    }
  }
}

static void TakeTrackball(uint32_t consumed[4], bool* was_click_held) {
  for (uint8_t i = 0; i < 4; ++i) {
    while (g_trackball_edges[i] - consumed[i] >= kTrackballEdgesPerStep) {
      consumed[i] += kTrackballEdgesPerStep;
      Queue((uint8_t)(kKeyTrackballUp + i), true);
      Queue((uint8_t)(kKeyTrackballUp + i), false);
    }
  }
  const bool is_click_held = gpio_get_level(kBoardTrackballClickPin) == 0;
  if (is_click_held != *was_click_held) {
    *was_click_held = is_click_held;
    Queue(kKeyTrackballClick, is_click_held);
  }
}

static void SetRawMode(void) {
  const uint8_t command = kControllerRawModeCommand;
  const bool is_ok = i2c_master_transmit(
                         g_controller, &command, 1, kControllerTimeoutMs) ==
                     ESP_OK;
  taskENTER_CRITICAL(&g_stats_lock);
  g_stats.is_raw_mode = is_ok;
  taskEXIT_CRITICAL(&g_stats_lock);
}

static void SendBacklight(void) {
  const int16_t request = __atomic_exchange_n(
      &g_backlight_request, kNoBacklightRequest, __ATOMIC_ACQ_REL);
  if (request == kNoBacklightRequest) {
    return;
  }
  const uint8_t level = (uint8_t)request;
  const uint8_t command[] = {kControllerBacklightCommand, level};
  if (i2c_master_transmit(
          g_controller, command, sizeof(command), kControllerTimeoutMs) ==
      ESP_OK) {
    taskENTER_CRITICAL(&g_stats_lock);
    g_stats.backlight = level;
    taskEXIT_CRITICAL(&g_stats_lock);
  }
}

static void KeyboardTask(void* argument) {
  (void)argument;
  uint8_t accepted[kKeyboardNumColumns] = {0};
  uint32_t consumed[4] = {0};
  bool was_click_held = false;
  TickType_t last_raw_mode = xTaskGetTickCount();
  SetRawMode();
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
    if (xTaskGetTickCount() - last_raw_mode >= pdMS_TO_TICKS(kRawModeRefreshMs)) {
      last_raw_mode = xTaskGetTickCount();
      SetRawMode();
    }
    uint8_t scan[kKeyboardNumColumns];
    const bool is_ok = i2c_master_receive(g_controller, scan, sizeof(scan),
                                          kControllerTimeoutMs) == ESP_OK;
    taskENTER_CRITICAL(&g_stats_lock);
    ++g_stats.num_scans;
    if (!is_ok) {
      ++g_stats.num_read_errors;
    }
    taskEXIT_CRITICAL(&g_stats_lock);
    if (is_ok) {
      TakeScan(scan, accepted);
    }
    TakeTrackball(consumed, &was_click_held);
    SendBacklight();
  }
}

void KeyboardStart(void) {
  g_queue = xQueueCreateStatic(
      kQueueLength, sizeof(KeyboardEvent), g_queue_buffer, &g_queue_storage);

  const i2c_master_bus_config_t bus_config = {
      .i2c_port = -1,
      .sda_io_num = kBoardI2cSdaPin,
      .scl_io_num = kBoardI2cSclPin,
      .clk_source = I2C_CLK_SRC_DEFAULT,
      .glitch_ignore_cnt = 7,
      .flags.enable_internal_pullup = 1,
  };
  i2c_master_bus_handle_t bus;
  ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &bus));
  const i2c_device_config_t device_config = {
      .dev_addr_length = I2C_ADDR_BIT_LEN_7,
      .device_address = kBoardKeyboardAddress,
      .scl_speed_hz = kControllerI2cHz,
  };
  ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &device_config, &g_controller));

  const gpio_config_t click = {
      .pin_bit_mask = 1ull << kBoardTrackballClickPin,
      .mode = GPIO_MODE_INPUT,
      .pull_up_en = GPIO_PULLUP_ENABLE,
  };
  gpio_config(&click);
  gpio_install_isr_service(0);
  for (uintptr_t i = 0; i < 4; ++i) {
    const gpio_config_t direction = {
        .pin_bit_mask = 1ull << kTrackballPins[i],
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    gpio_config(&direction);
    gpio_isr_handler_add(kTrackballPins[i], OnTrackballEdge, (void*)i);
  }

  static StaticTask_t task;
  static StackType_t stack[kTaskStackSize];
  xTaskCreateStaticPinnedToCore(
      KeyboardTask, "keyboard", kTaskStackSize, NULL, kTaskPriority, stack,
      &task, kTaskCore);
}

void KeyboardSetBacklight(uint8_t level) {
  __atomic_store_n(&g_backlight_request, (int16_t)level, __ATOMIC_RELEASE);
}

bool KeyboardNextEvent(KeyboardEvent* event) {
  return xQueueReceive(g_queue, event, 0) == pdTRUE;
}

KeyboardStats KeyboardGetStats(void) {
  taskENTER_CRITICAL(&g_stats_lock);
  const KeyboardStats stats = g_stats;
  taskEXIT_CRITICAL(&g_stats_lock);
  return stats;
}

const char* KeyboardKeyName(uint8_t key) {
  return key < kKeyNumKeys ? kKeyNames[key] : "unknown";
}
