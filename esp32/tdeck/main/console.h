// The USB Serial/JTAG port: logfmt lines out, from the core's loggers, and
// debug commands in. Both tasks log, each through a logger of its own, since
// a logger builds a line in its own buffer; a line is written whole under a
// lock, so lines from the two never interleave.
#ifndef YAX86_TDECK_CONSOLE_H
#define YAX86_TDECK_CONSOLE_H

#include <stddef.h>

#include "core/platform.h"

// The loggers: the runtime's, used on the emulator's task, the display's,
// used on the display's, the startup task's, used by app_main() and what it
// runs once the emulator has started, and the machine's configuration, at
// error only, as the core's warnings come in numbers during a boot. A logger
// is used from one task only: it builds a line in a buffer of its own.
extern YLogger g_runtime_logger;
extern YLogger g_display_logger;
extern YLogger g_startup_logger;
extern YLoggerConfig g_machine_log_config;

extern const YLogModule kRuntimeLogModule;

#define RUNTIME_ERROR(...) \
  Y_LOG(&g_runtime_logger, &kRuntimeLogModule, Y_LOG_LEVEL_ERROR, __VA_ARGS__)
#define RUNTIME_WARN(...) \
  Y_LOG(&g_runtime_logger, &kRuntimeLogModule, Y_LOG_LEVEL_WARN, __VA_ARGS__)
#define RUNTIME_INFO(...) \
  Y_LOG(&g_runtime_logger, &kRuntimeLogModule, Y_LOG_LEVEL_INFO, __VA_ARGS__)

#define STARTUP_ERROR(...) \
  Y_LOG(&g_startup_logger, &kRuntimeLogModule, Y_LOG_LEVEL_ERROR, __VA_ARGS__)
#define STARTUP_WARN(...) \
  Y_LOG(&g_startup_logger, &kRuntimeLogModule, Y_LOG_LEVEL_WARN, __VA_ARGS__)
#define STARTUP_INFO(...) \
  Y_LOG(&g_startup_logger, &kRuntimeLogModule, Y_LOG_LEVEL_INFO, __VA_ARGS__)

void ConsoleInit(void);

// Alternate console I/O callbacks used while USB OTG mass storage owns the
// internal USB PHY in place of USB Serial/JTAG.
typedef void (*ConsoleWriteLineFn)(const char* line, size_t length);
typedef int (*ConsoleReadByteFn)(void);

// Uninstall USB Serial/JTAG and route console I/O through write/read (either
// may be NULL to drop writes / return no input). Safe across tasks.
void ConsoleSetTransport(ConsoleWriteLineFn write, ConsoleReadByteFn read);

// Restore USB Serial/JTAG as the console transport after returning the USB PHY
// to USB Serial/JTAG.
void ConsoleRestoreSerialJtag(void);

// Read one byte from the active console transport without waiting, returning
// the byte (0..255) or -1 if none is ready. Called from one task only.
int ConsoleReadByte(void);

#endif  // YAX86_TDECK_CONSOLE_H
