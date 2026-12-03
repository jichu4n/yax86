// The SD card, in SPI mode on the LCD's bus, through ESP-IDF's SD SPI driver,
// which takes the bus for each of its transactions so that the card and the
// LCD take turns. The T-Deck has no card detect pin, so a card is looked for
// once, at startup.
//
// This brings the card up and checks it at the block level: its size, its
// first sector's signature, and how fast it reads with the LCD drawing on the
// same bus - the read test runs once the emulator has started, while the boot
// redraws the screen. A file system on it waits on where code shared with the
// PicoCalc goes - FatFs and its configuration are the PicoCalc's - see
// "Sharing code between the MCU targets" in the root AGENTS.md.
#ifndef YAX86_TDECK_SDCARD_H
#define YAX86_TDECK_SDCARD_H

#include <stdbool.h>
#include <stdint.h>

typedef enum SdcardState {
  kSdcardNotStarted = 0,
  kSdcardNoCard,
  kSdcardError,
  kSdcardReady,
} SdcardState;

typedef struct SdcardInfo {
  SdcardState state;
  // The card's product name, from its CID.
  char name[8];
  bool is_sdhc;
  uint32_t num_sectors;
  uint32_t clock_khz;
  // Whether sector 0 ends in 0x55 0xAA, as a partition table or a FAT boot
  // sector does.
  bool has_boot_signature;
  // The read test: how long reading kSdcardTestBytes took, 0 until it has
  // run, and how many frames the display drew meanwhile.
  uint32_t test_read_us;
  uint32_t test_frames_drawn;
} SdcardInfo;

enum {
  kSdcardTestBytes = 1024 * 1024,
};

// Look for a card on the LCD's bus, which LcdInit() has brought up, and check
// its first sector. Returns what it found.
SdcardInfo SdcardStart(void);

// Time reading kSdcardTestBytes from a card SdcardStart() found, meant to run
// while the display draws, and log it. Does nothing without a card.
void SdcardRunReadTest(void);

SdcardInfo SdcardGetInfo(void);

const char* SdcardStateName(SdcardState state);

#endif  // YAX86_TDECK_SDCARD_H
