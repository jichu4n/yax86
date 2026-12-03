// The battery: its voltage, through a 2:1 divider on an ADC pin, and a charge
// worked out from it, as LilyGO's own firmware does it - LilyGoLib's
// src/LilyGo_T_Deck.cpp, its factory firmware's library - so a T-Deck shows
// the charge it would there. There is no fuel gauge and no charging
// indication: LilyGO's notes say a precise charge is not available.
//
// Under the T-Deck's own load a full battery reads about 4.1V, so it shows
// about 90%, as LilyGO's firmware shows it too. On USB power the pin reads
// the supply, about 4.8V, more than a LiPo holds; above
// kBatteryExternalMillivolts it is taken as external power, as LilyGO takes
// it, with no charge known.
#ifndef YAX86_TDECK_BATTERY_H
#define YAX86_TDECK_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

typedef struct BatteryReading {
  // Whether the ADC came up and read.
  bool is_ok;
  // The battery's voltage, in millivolts.
  uint32_t millivolts;
  // The charge, 0 to 100, unless on external power.
  uint8_t percent;
  // Whether the reading is the external supply's, not the battery's.
  bool is_external;
} BatteryReading;

// What the battery has read since startup, to see it on battery and on USB
// power across one session.
typedef struct BatteryRange {
  uint32_t min_millivolts;
  uint32_t max_millivolts;
  uint32_t num_readings;
} BatteryRange;

enum {
  // Above this the reading is the external supply: LilyGO's threshold.
  kBatteryExternalMillivolts = 4200,
};

// Bring the ADC up. Returns false if it could not be.
bool BatteryInit(void);

// Read the battery. Takes about 1.5ms.
BatteryReading BatteryRead(void);

BatteryRange BatteryGetRange(void);

#endif  // YAX86_TDECK_BATTERY_H
