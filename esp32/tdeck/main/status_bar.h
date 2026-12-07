// Status-row drawing helpers and periodic battery sampling shared between the
// T-Deck's launcher mode and emulator mode.
#ifndef YAX86_TDECK_STATUS_BAR_H
#define YAX86_TDECK_STATUS_BAR_H

#include <stdint.h>

#include "battery.h"
#include "display.h"

enum {
  // Status row columns reserved for hints / notifications (1..69), before the
  // battery indicator starts at column 70.
  kStatusBarHintEndColumn = 70,
  kStatusBarBatteryColumn = 70,

  // Text attributes for the status row.
  kStatusBarAttrDim = 0x08,
  kStatusBarAttrNormal = 0x07,
  kStatusBarAttrBright = 0x0F,
  kStatusBarAttrHeld = 0x1F,
};

// Clear a status row to spaces in kStatusBarAttrNormal.
void StatusBarClear(DisplayTextRow* row);

// Write text into row starting at column, stopping before end_column. Returns
// the column after the last character written.
uint8_t StatusBarPutTextBounded(
    DisplayTextRow* row, uint8_t column, uint8_t end_column, const char* text,
    uint8_t attr);

// Write text into row starting at column, up to kDisplayColumns.
uint8_t StatusBarPutText(
    DisplayTextRow* row, uint8_t column, const char* text, uint8_t attr);

// Draw the five-cell battery indicator (or "USB" on external power) starting
// at column.
void StatusBarPutBattery(
    DisplayTextRow* row, uint8_t column, const BatteryReading* battery);

// Sample the battery periodically (every 10 seconds of real time) and return
// the most recent reading.
const BatteryReading* StatusBarPollBattery(void);

// Most recent battery reading sampled by StatusBarPollBattery().
const BatteryReading* StatusBarGetBattery(void);

#endif  // YAX86_TDECK_STATUS_BAR_H
