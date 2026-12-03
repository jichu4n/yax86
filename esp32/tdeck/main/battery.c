#include "battery.h"

#include "board.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_rom_sys.h"

enum {
  // The board halves the battery's voltage onto the pin, which with the 12dB
  // attenuation reads up to about 3.1V.
  kDividerRatio = 2,
  // LilyGO's reading: the median of 7 calibrated samples 200us apart.
  kNumSamples = 7,
  kSampleSpacingUs = 200,
};

// LilyGO's curve, millivolts to percent, interpolated between points.
typedef struct ChargePoint {
  uint16_t millivolts;
  uint8_t percent;
} ChargePoint;

static const ChargePoint kChargeCurve[] = {
    {3300, 0},  {3500, 5},  {3600, 10}, {3700, 20}, {3750, 30}, {3800, 40},
    {3850, 50}, {3900, 60}, {3950, 70}, {4000, 80}, {4100, 90}, {4200, 100},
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
  enum { kNumPoints = sizeof(kChargeCurve) / sizeof(kChargeCurve[0]) };
  if (millivolts <= kChargeCurve[0].millivolts) {
    return 0;
  }
  for (uint8_t i = 1; i < kNumPoints; ++i) {
    const ChargePoint low = kChargeCurve[i - 1];
    const ChargePoint high = kChargeCurve[i];
    if (millivolts < high.millivolts) {
      return (uint8_t)(low.percent +
                       (millivolts - low.millivolts) *
                           (uint32_t)(high.percent - low.percent) /
                           (uint32_t)(high.millivolts - low.millivolts));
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
  int samples[kNumSamples];
  for (uint8_t i = 0; i < kNumSamples; ++i) {
    int raw;
    if (adc_oneshot_read(g_adc, g_channel, &raw) != ESP_OK ||
        adc_cali_raw_to_voltage(g_calibration, raw, &samples[i]) != ESP_OK) {
      return reading;
    }
    esp_rom_delay_us(kSampleSpacingUs);
  }
  // The median, by insertion sort: seven samples.
  for (uint8_t i = 1; i < kNumSamples; ++i) {
    const int sample = samples[i];
    uint8_t j = i;
    for (; j > 0 && samples[j - 1] > sample; --j) {
      samples[j] = samples[j - 1];
    }
    samples[j] = sample;
  }
  reading.is_ok = true;
  reading.millivolts = (uint32_t)samples[kNumSamples / 2] * kDividerRatio;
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
