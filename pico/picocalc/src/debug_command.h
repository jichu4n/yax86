// PicoCalc debug command integration: polls USB serial for commands using the
// shared debug protocol (shared/debug/debug_protocol.h), answers the commands
// common to every mode (ping, key, screenshot), and emits the system groups of
// a report. Each mode answers its own commands (report and screen) and passes
// any other to DebugCommandRunCommon().
#ifndef YAX86_PICOCALC_DEBUG_COMMAND_H
#define YAX86_PICOCALC_DEBUG_COMMAND_H

#include <stdbool.h>

#include "init.h"
#include "runtime_log.h"
#include "shared/debug/debug_protocol.h"

// Keep init_status, what initializing the system found, for the report's
// system groups. It must outlive the commands.
void DebugCommandInit(const InitStatus* init_status);

// Read what the host has sent since the last call, a few bytes at most so
// that a call costs next to nothing. Returns true with a command once a
// whole line of one is in. A line that is not a command is answered with an
// error here.
bool DebugCommandPoll(DebugCommand* command);

// Reply with the system's groups of a report: the system, PSRAM, stacks, USB
// storage, keyboard and speaker. A mode's report gives these, then its own,
// and ends the reply.
void DebugCommandReportSystem(const DebugCommand* command);

// Answer a command common to every mode, ping, key or screenshot, or reply
// that the command is unknown.
void DebugCommandRunCommon(const DebugCommand* command);

#endif  // YAX86_PICOCALC_DEBUG_COMMAND_H
