// The battery: its voltage, through a divider on an ADC pin, and a charge
// worked out from it. There is no charging indication and no fuel gauge, so
// the charge is from a LiPo's resting voltage curve, approximate.
//
// On USB power the pin reads about 4.8V, more than a LiPo ever holds: the
// system's supply, not the battery. A reading above kBatteryExternalMillivolts
// is taken as external power, with no charge known.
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
  // A full LiPo is 4.2V; above this the reading is the external supply.
  kBatteryExternalMillivolts = 4400,
};

// Bring the ADC up. Returns false if it could not be.
bool BatteryInit(void);

// Read the battery. Takes a few hundred microseconds.
BatteryReading BatteryRead(void);

BatteryRange BatteryGetRange(void);

#endif  // YAX86_TDECK_BATTERY_H
