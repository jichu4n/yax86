// Debug command polling, common commands (ping, key, backlight, screenshot),
// and common report groups shared between the T-Deck's launcher mode and
// emulator mode.
#ifndef YAX86_TDECK_DEBUG_COMMAND_H
#define YAX86_TDECK_DEBUG_COMMAND_H

#include <stdbool.h>

#include "battery.h"
#include "core/util.h"
#include "shared/debug/debug_protocol.h"

// Read available bytes from the USB console into the shared command reader.
// Returns true once a complete command has been parsed into *command.
bool DebugCommandPollTDeck(YLogger* logger, DebugCommand* command);

// Handle commands common to both launcher and emulator modes (ping, key,
// backlight, screenshot), replying unknown_command for anything else.
void DebugCommandRunCommon(YLogger* logger, const DebugCommand* command);

// Emit the `system` report group.
void DebugCommandReportSystem(YLogger* logger, const DebugCommand* command);

// Emit the `backlight`, `keyboard`, `speaker`, and `battery` report groups.
void DebugCommandReportPeripherals(
    YLogger* logger, const DebugCommand* command,
    const BatteryReading* battery);

// Emit the `sdcard` report group, optionally including the 1MB read test
// fields.
void DebugCommandReportSdcard(
    YLogger* logger, const DebugCommand* command, bool include_read_test);

#endif  // YAX86_TDECK_DEBUG_COMMAND_H
