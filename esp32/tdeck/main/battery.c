#include "battery.h"

#include "board.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"

enum {
  // The board halves the battery's voltage onto the pin, which with the 12dB
  // attenuation reads up to about 3.1V.
  kDividerRatio = 2,
  // Readings averaged, against the ADC's noise.
  kNumSamples = 16,
};

// A LiPo cell's resting voltage at each tenth of its charge, from empty to
// full: the usual curve, approximate for any one cell.
static const uint16_t kChargeCurveMillivolts[] = {
    3300, 3600, 3700, 3750, 3790, 3830, 3870, 3920, 3980, 4060, 4200,
};

static adc_oneshot_unit_handle_t g_adc;
static adc_cali_handle_t g_calibration;
static adc_channel_t g_channel;
static bool g_is_ok;
static BatteryRange g_range;

bool BatteryInit(void) {
  adc_unit_t unit;
  if (adc_oneshot_io_to_channel(kBoardBatteryPin, &unit, &g_channel) != ESP_OK) {
    return false;
  }
  const adc_oneshot_unit_init_cfg_t unit_config = {.unit_id = unit};
  if (adc_oneshot_new_unit(&unit_config, &g_adc) != ESP_OK) {
    return false;
  }
  const adc_oneshot_chan_cfg_t channel_config = {
      .atten = ADC_ATTEN_DB_12,
      .bitwidth = ADC_BITWIDTH_DEFAULT,
  };
  if (adc_oneshot_config_channel(g_adc, g_channel, &channel_config) != ESP_OK) {
    return false;
  }
  const adc_cali_curve_fitting_config_t calibration_config = {
      .unit_id = unit,
      .chan = g_channel,
      .atten = ADC_ATTEN_DB_12,
      .bitwidth = ADC_BITWIDTH_DEFAULT,
  };
  g_is_ok = adc_cali_create_scheme_curve_fitting(
                &calibration_config, &g_calibration) == ESP_OK;
  return g_is_ok;
}

static uint8_t PercentFromMillivolts(uint32_t millivolts) {
  enum {
    kNumPoints = sizeof(kChargeCurveMillivolts) / sizeof(kChargeCurveMillivolts[0]),
    kPercentPerPoint = 100 / (kNumPoints - 1),
  };
  if (millivolts <= kChargeCurveMillivolts[0]) {
    return 0;
  }
  for (uint8_t i = 1; i < kNumPoints; ++i) {
    const uint32_t low = kChargeCurveMillivolts[i - 1];
    const uint32_t high = kChargeCurveMillivolts[i];
    if (millivolts < high) {
      return (uint8_t)((i - 1) * kPercentPerPoint +
                       (millivolts - low) * kPercentPerPoint / (high - low));
    }
  }
  return 100;
}

BatteryRange BatteryGetRange(void) { return g_range; }

BatteryReading BatteryRead(void) {
  BatteryReading reading = {0};
  if (!g_is_ok) {
    return reading;
  }
  uint32_t total = 0;
  for (uint8_t i = 0; i < kNumSamples; ++i) {
    int raw;
    int millivolts;
    if (adc_oneshot_read(g_adc, g_channel, &raw) != ESP_OK ||
        adc_cali_raw_to_voltage(g_calibration, raw, &millivolts) != ESP_OK) {
      return reading;
    }
    total += (uint32_t)millivolts;
  }
  reading.is_ok = true;
  reading.millivolts = total / kNumSamples * kDividerRatio;
  reading.is_external = reading.millivolts > kBatteryExternalMillivolts;
  reading.percent =
      reading.is_external ? 0 : PercentFromMillivolts(reading.millivolts);
  if (g_range.num_readings == 0 || reading.millivolts < g_range.min_millivolts) {
    g_range.min_millivolts = reading.millivolts;
  }
  if (reading.millivolts > g_range.max_millivolts) {
    g_range.max_millivolts = reading.millivolts;
  }
  ++g_range.num_readings;
  return reading;
}
