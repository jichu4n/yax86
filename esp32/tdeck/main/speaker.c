#include "speaker.h"

#include "board.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum {
  // Ample for a square wave of the PC speaker's range, whose fundamentals
  // run to a few kilohertz.
  kSampleRateHz = 22050,
  // Above half the sample rate a tone would fold back to an audible one - a
  // 20kHz tone, which programs use for silence, to a loud 2kHz - so it is
  // played as silence, as near inaudible as it is on a PC/XT anyway.
  kMaxFrequencyHz = kSampleRateHz / 2,
  // Frames a write, and the DMA ring the driver plays from: three buffers
  // of this, about 17ms, which is how long a change waits to be heard. The
  // driver's default ring, six of 240 frames, was 65ms.
  kBufferFrames = 128,
  kNumDmaBuffers = 3,
  // The square wave's amplitude, of 32767. The amplifier's own gain is 9dB,
  // and the speaker is small and close to the ear.
  kAmplitude = 3000,

  kTaskStackSize = 3072,
  kTaskPriority = 6,
  kTaskCore = 0,
};

static i2s_chan_handle_t g_channel;
static volatile uint32_t g_frequency_hz;

static portMUX_TYPE g_stats_lock = portMUX_INITIALIZER_UNLOCKED;
static SpeakerStats g_stats;

// Fill the buffers forever: the square wave by a phase accumulator, a full
// period being 2^32, so any frequency plays without drifting.
static void SpeakerTask(void* argument) {
  (void)argument;
  // Left and right alike: the amplifier plays their average by default, so a
  // sample in one alone would play at half the level.
  static int16_t frames[kBufferFrames][2];
  uint32_t phase = 0;
  for (;;) {
    const uint32_t frequency_hz = g_frequency_hz;
    const bool is_audible = frequency_hz > 0 && frequency_hz <= kMaxFrequencyHz;
    const uint32_t step = is_audible
                              ? (uint32_t)(((uint64_t)frequency_hz << 32) /
                                           kSampleRateHz)
                              : 0;
    for (uint32_t i = 0; i < kBufferFrames; ++i) {
      int16_t sample = 0;
      if (is_audible) {
        sample = (phase & 0x80000000u) ? kAmplitude : -kAmplitude;
        phase += step;
      }
      frames[i][0] = sample;
      frames[i][1] = sample;
    }
    size_t written;
    i2s_channel_write(g_channel, frames, sizeof(frames), &written, portMAX_DELAY);
  }
}

bool SpeakerStart(void) {
  i2s_chan_config_t channel_config =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  channel_config.dma_desc_num = kNumDmaBuffers;
  channel_config.dma_frame_num = kBufferFrames;
  if (i2s_new_channel(&channel_config, &g_channel, NULL) != ESP_OK) {
    return false;
  }
  const i2s_std_config_t std_config = {
      .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSampleRateHz),
      .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
          I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
      .gpio_cfg =
          {
              .mclk = I2S_GPIO_UNUSED,
              .bclk = kBoardSpeakerBckPin,
              .ws = kBoardSpeakerWsPin,
              .dout = kBoardSpeakerDoutPin,
              .din = I2S_GPIO_UNUSED,
          },
  };
  if (i2s_channel_init_std_mode(g_channel, &std_config) != ESP_OK ||
      i2s_channel_enable(g_channel) != ESP_OK) {
    return false;
  }
  g_stats.is_ok = true;
  static StaticTask_t task;
  static StackType_t stack[kTaskStackSize];
  xTaskCreateStaticPinnedToCore(
      SpeakerTask, "speaker", kTaskStackSize, NULL, kTaskPriority, stack,
      &task, kTaskCore);
  return true;
}

void SpeakerSetFrequency(uint32_t frequency_hz) {
  if (frequency_hz == g_frequency_hz) {
    return;
  }
  g_frequency_hz = frequency_hz;
  taskENTER_CRITICAL(&g_stats_lock);
  g_stats.frequency_hz = frequency_hz;
  g_stats.output_hz =
      frequency_hz <= kMaxFrequencyHz ? frequency_hz : 0;
  ++g_stats.num_changes;
  taskEXIT_CRITICAL(&g_stats_lock);
}

SpeakerStats SpeakerGetStats(void) {
  taskENTER_CRITICAL(&g_stats_lock);
  const SpeakerStats stats = g_stats;
  taskEXIT_CRITICAL(&g_stats_lock);
  return stats;
}
