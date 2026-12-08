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
  // Peak square-wave amplitude at 100% volume, of 32767. With a quadratic
  // curve (kMaxAmplitude * volume^2 / 100^2), 50% gives 3,000, which sounded
  // right on the device with the amplifier's fixed 9dB gain.
  kMaxAmplitude = 12000,
  kVolumeScaleSquared = kSpeakerMaxVolume * kSpeakerMaxVolume,
  kDefaultAmplitude =
          (kMaxAmplitude * kSpeakerDefaultVolume * kSpeakerDefaultVolume +
           kVolumeScaleSquared / 2) /
      kVolumeScaleSquared,

  // Short beep played when previewing volume presets in the menus.
  kPreviewBeepHz = 880,
  kPreviewBeepMs = 60,
  kPreviewBeepFrames = (kSampleRateHz * kPreviewBeepMs) / 1000,

  kTaskStackSize = 3072,
  kTaskPriority = 6,
  kTaskCore = 0,
};

static i2s_chan_handle_t g_channel;
static volatile uint32_t g_frequency_hz;
static uint8_t g_volume = kSpeakerDefaultVolume;
static int16_t g_amplitude = kDefaultAmplitude;
static bool g_is_paused;

static portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t g_preview_frames_remaining;
static SpeakerStats g_stats;

static int16_t VolumeToAmplitude(uint8_t volume) {
  if (volume == 0) {
    return 0;
  }
  if (volume > kSpeakerMaxVolume) {
    volume = kSpeakerMaxVolume;
  }
  const uint32_t amplitude =
      ((uint32_t)kMaxAmplitude * volume * volume + kVolumeScaleSquared / 2) /
      kVolumeScaleSquared;
  return amplitude > 0 ? (int16_t)amplitude : 1;
}

// Fill the buffers forever: the square wave by a phase accumulator, a full
// period being 2^32, so any frequency plays without drifting.
static void SpeakerTask(void* argument) {
  (void)argument;
  // Left and right alike: the amplifier plays their average by default, so a
  // sample in one alone would play at half the level.
  static int16_t frames[kBufferFrames][2];
  uint32_t phase = 0;
  uint32_t preview_phase = 0;
  const uint32_t preview_step =
      (uint32_t)(((uint64_t)kPreviewBeepHz << 32) / kSampleRateHz);
  for (;;) {
    const int16_t amplitude = __atomic_load_n(&g_amplitude, __ATOMIC_RELAXED);
    taskENTER_CRITICAL(&g_lock);
    uint32_t preview_frames = g_preview_frames_remaining;
    if (preview_frames > 0) {
      const uint32_t take =
          preview_frames > kBufferFrames ? kBufferFrames : preview_frames;
      g_preview_frames_remaining = preview_frames - take;
      preview_frames = take;
    }
    taskEXIT_CRITICAL(&g_lock);

    if (preview_frames > 0) {
      for (uint32_t i = 0; i < kBufferFrames; ++i) {
        int16_t sample = 0;
        if (i < preview_frames && amplitude > 0) {
          sample =
              (preview_phase & 0x80000000u) ? amplitude : (int16_t)(-amplitude);
          preview_phase += preview_step;
        }
        frames[i][0] = sample;
        frames[i][1] = sample;
      }
    } else {
      const bool is_paused = __atomic_load_n(&g_is_paused, __ATOMIC_RELAXED);
      const uint32_t frequency_hz = g_frequency_hz;
      const bool is_audible = !is_paused && amplitude > 0 && frequency_hz > 0 &&
                              frequency_hz <= kMaxFrequencyHz;
      const uint32_t step =
          is_audible
              ? (uint32_t)(((uint64_t)frequency_hz << 32) / kSampleRateHz)
              : 0;
      for (uint32_t i = 0; i < kBufferFrames; ++i) {
        int16_t sample = 0;
        if (is_audible) {
          sample = (phase & 0x80000000u) ? amplitude : (int16_t)(-amplitude);
          phase += step;
        }
        frames[i][0] = sample;
        frames[i][1] = sample;
      }
    }
    size_t written;
    i2s_channel_write(
        g_channel, frames, sizeof(frames), &written, portMAX_DELAY);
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
      SpeakerTask, "speaker", kTaskStackSize, NULL, kTaskPriority, stack, &task,
      kTaskCore);
  return true;
}

void SpeakerSetFrequency(uint32_t frequency_hz) {
  if (frequency_hz == g_frequency_hz) {
    return;
  }
  g_frequency_hz = frequency_hz;
  taskENTER_CRITICAL(&g_lock);
  g_stats.frequency_hz = frequency_hz;
  g_stats.output_hz = frequency_hz <= kMaxFrequencyHz ? frequency_hz : 0;
  ++g_stats.num_changes;
  taskEXIT_CRITICAL(&g_lock);
}

void SpeakerSetVolume(uint8_t volume) {
  if (volume > kSpeakerMaxVolume) {
    volume = kSpeakerMaxVolume;
  }
  __atomic_store_n(&g_volume, volume, __ATOMIC_RELAXED);
  __atomic_store_n(&g_amplitude, VolumeToAmplitude(volume), __ATOMIC_RELAXED);
}

uint8_t SpeakerGetVolume(void) {
  return __atomic_load_n(&g_volume, __ATOMIC_RELAXED);
}

void SpeakerSetPaused(bool is_paused) {
  __atomic_store_n(&g_is_paused, is_paused, __ATOMIC_RELAXED);
}

void SpeakerPlayPreviewBeep(void) {
  const uint32_t frames = SpeakerGetVolume() > 0 ? kPreviewBeepFrames : 0;
  taskENTER_CRITICAL(&g_lock);
  g_preview_frames_remaining = frames;
  taskEXIT_CRITICAL(&g_lock);
}

void SpeakerStopPreviewBeep(void) {
  taskENTER_CRITICAL(&g_lock);
  g_preview_frames_remaining = 0;
  taskEXIT_CRITICAL(&g_lock);
}

SpeakerStats SpeakerGetStats(void) {
  taskENTER_CRITICAL(&g_lock);
  const SpeakerStats stats = g_stats;
  taskEXIT_CRITICAL(&g_lock);
  return stats;
}
