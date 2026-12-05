#include "console.h"

#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

enum {
  kConsoleBufferSize = 8192,
  // How long a write waits for room before the line is dropped. With no host
  // reading, the buffer fills and stays full; nothing the runtime does may
  // wait on a host that is not there.
  kConsoleWriteTimeoutMs = 20,
};

YLogger g_runtime_logger;
YLogger g_display_logger;
YLogger g_startup_logger;
YLoggerConfig g_machine_log_config;

const YLogModule kRuntimeLogModule = {
    .id = Y_LOG_FIRST_HOST_MODULE_ID,
    .name = "tdeck",
};

static YLoggerConfig g_log_config;
static SemaphoreHandle_t g_write_lock;
static StaticSemaphore_t g_write_lock_storage;

static void ConsoleWriteLine(
    Y_UNUSED void* context, Y_UNUSED YLogKind kind,
    Y_UNUSED const YLogModule* module, Y_UNUSED YLogLevel level,
    const char* line, size_t length) {
  const TickType_t timeout = pdMS_TO_TICKS(kConsoleWriteTimeoutMs);
  xSemaphoreTake(g_write_lock, portMAX_DELAY);
  if (usb_serial_jtag_write_bytes(line, length, timeout) == (int)length) {
    usb_serial_jtag_write_bytes("\n", 1, timeout);
  }
  xSemaphoreGive(g_write_lock);
}

void ConsoleInit(void) {
  g_write_lock = xSemaphoreCreateMutexStatic(&g_write_lock_storage);
  usb_serial_jtag_driver_config_t config =
      USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
  config.tx_buffer_size = kConsoleBufferSize;
  config.rx_buffer_size = kConsoleBufferSize;
  usb_serial_jtag_driver_install(&config);

  g_log_config.write_line = ConsoleWriteLine;
  g_log_config.enabled_modules = 0xFFFFFFFF;
  g_log_config.min_level = Y_LOG_LEVEL_INFO;
  YLoggerInit(&g_runtime_logger, &g_log_config);
  YLoggerInit(&g_display_logger, &g_log_config);
  YLoggerInit(&g_startup_logger, &g_log_config);

  g_machine_log_config.write_line = ConsoleWriteLine;
  g_machine_log_config.enabled_modules = 0xFFFFFFFF;
  g_machine_log_config.min_level = Y_LOG_LEVEL_ERROR;
}

int ConsoleReadByte(void) {
  uint8_t byte = 0;
  return usb_serial_jtag_read_bytes(&byte, 1, 0) == 1 ? (int)byte : -1;
}
