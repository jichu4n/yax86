// The PC speaker, on the T-Deck's MAX98357A amplifier.
//
// The core reports the speaker as the frequency of the square wave it should
// make, or 0 for silence, as on the PicoCalc. Here the amplifier takes
// samples over I2S, so a task on the first core keeps its DMA buffers filled:
// the square wave at the frequency last set, or silence. A change is heard
// once the buffers ahead of it have played, within about 17ms.
#ifndef YAX86_TDECK_SPEAKER_H
#define YAX86_TDECK_SPEAKER_H

#include <stdbool.h>
#include <stdint.h>

enum {
  // Volume scale: 0 (muted) to 100. 50% gives 3,000, which sounded right on
  // the device.
  kSpeakerMaxVolume = 100,
  kSpeakerDefaultVolume = 50,
};

// What the speaker is doing, and has done, for the report - which is how a
// test checks it without listening.
typedef struct SpeakerStats {
  bool is_ok;
  // The tone the guest asks for, in Hz, or 0 for none.
  uint32_t frequency_hz;
  // The tone being played, or 0 when silent, which a tone too high to hear
  // is too.
  uint32_t output_hz;
  // How many times the tone has changed, silence included.
  uint32_t num_changes;
} SpeakerStats;

// Bring the amplifier up, silent, and start its task. Returns false if it
// could not be.
bool SpeakerStart(void);

// Play a square wave at this frequency, or nothing for 0. Called from the
// emulator's task, through YPlatformConfig.set_pc_speaker_frequency.
void SpeakerSetFrequency(uint32_t frequency_hz);

// Set or read the speaker volume (0 = muted to kSpeakerMaxVolume = 100).
void SpeakerSetVolume(uint8_t volume);
uint8_t SpeakerGetVolume(void);

// Silence the guest speaker while the emulator is paused (e.g. in-VM menu
// open) without disturbing its tone or stats. Preview beeps still play.
void SpeakerSetPaused(bool is_paused);

// Play or stop a short UI preview beep at the current volume without affecting
// guest tone stats.
void SpeakerPlayPreviewBeep(void);
void SpeakerStopPreviewBeep(void);

SpeakerStats SpeakerGetStats(void);

#endif  // YAX86_TDECK_SPEAKER_H
