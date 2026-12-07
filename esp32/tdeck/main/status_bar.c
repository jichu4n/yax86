#include "status_bar.h"

#include <stdio.h>

#include "esp_timer.h"

enum {
  // How often the battery is read, in real time: its voltage moves slowly,
  // and each read is a few hundred microseconds on the caller's core.
  kBatteryReadUs = 10 * 1000 * 1000,
};

static BatteryReading g_battery;
static int64_t g_next_battery_us;

void StatusBarClear(DisplayTextRow* row) {
  for (uint8_t i = 0; i < kDisplayColumns; ++i) {
    row->chars[i] = ' ';
    row->attrs[i] = kStatusBarAttrNormal;
  }
}

uint8_t StatusBarPutTextBounded(
    DisplayTextRow* row, uint8_t column, uint8_t end_column, const char* text,
    uint8_t attr) {
  for (; *text != '\0' && column < end_column; ++text, ++column) {
    row->chars[column] = (uint8_t)*text;
    row->attrs[column] = attr;
  }
  return column;
}

uint8_t StatusBarPutText(
    DisplayTextRow* row, uint8_t column, const char* text, uint8_t attr) {
  return StatusBarPutTextBounded(row, column, kDisplayColumns, text, attr);
}

// The battery as five cells, a fifth of a charge each and a cell for each
// fifth begun, then the percentage, as the PicoCalc shows it: green, yellow
// below half and red below a fifth. Code page 437's left half block, which
// leaves a column between cells.
void StatusBarPutBattery(
    DisplayTextRow* row, uint8_t column, const BatteryReading* battery) {
  enum {
    kNumCells = 5,
    kCell = 0xDD,
    kAttrGreen = 0x0A,
    kAttrYellow = 0x0E,
    kAttrRed = 0x0C,
  };
  if (!battery->is_ok) {
    return;
  }
  if (battery->is_external) {
    StatusBarPutText(
        row, (uint8_t)(column + kNumCells + 1), " USB", kStatusBarAttrNormal);
    return;
  }
  const uint8_t percent = battery->percent;
  const uint8_t attr = percent < 20   ? kAttrRed
                       : percent < 50 ? kAttrYellow
                                      : kAttrGreen;
  const uint8_t num_full = (uint8_t)((percent + 19) / 20);
  for (uint8_t i = 0; i < kNumCells; ++i) {
    row->chars[column + i] = kCell;
    row->attrs[column + i] = i < num_full ? attr : kStatusBarAttrDim;
  }
  char text[5];
  snprintf(text, sizeof(text), "%3u%%", percent);
  StatusBarPutText(
      row, (uint8_t)(column + kNumCells + 1), text, kStatusBarAttrNormal);
}

const BatteryReading* StatusBarPollBattery(void) {
  const int64_t now_us = esp_timer_get_time();
  if (now_us >= g_next_battery_us) {
    g_next_battery_us = now_us + kBatteryReadUs;
    g_battery = BatteryRead();
  }
  return &g_battery;
}

const BatteryReading* StatusBarGetBattery(void) { return &g_battery; }
