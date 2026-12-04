// The battery: its voltage, through a 2:1 divider on an ADC pin (GPIO 4,
// downstream of Q5, SW1 and Q4, so peripheral power on GPIO 10 must be on),
// sampled as in LilyGoLib's src/LilyGo_T_Deck.cpp, and a charge worked out
// from LilyGO's curve shifted down 100mV for the loaded path drop (with 0%
// kept at 3,300mV). There is no fuel gauge and no charging indication: the
// TP4065B's CHRG pin drives only the blue LED.
//
// On USB power, VBUS turns Q5 off and isolates the battery from the divider,
// so the pin reads VBUS through D1 (1N5819), about 4.75 to 4.83V; above
// kBatteryExternalMillivolts it is taken as external power with no charge
// known.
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
  // Above this the reading is the external supply: ~200mV above a 4.2V cell's
  // termination, and below a 4.75V USB port minus D1's Schottky drop (~4.45V).
  kBatteryExternalMillivolts = 4400,
};

// Bring the ADC up. Returns false if it could not be.
bool BatteryInit(void);

// Read the battery. Takes about 1.5ms.
BatteryReading BatteryRead(void);

BatteryRange BatteryGetRange(void);

#endif  // YAX86_TDECK_BATTERY_H
