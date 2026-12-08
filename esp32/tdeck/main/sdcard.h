// The SD card, in SPI mode on the LCD's bus, through ESP-IDF's SD SPI driver,
// which takes the bus for each of its transactions so that the card and the
// LCD take turns. The T-Deck has no card detect pin, so a card is looked for
// once, at startup.
//
// This brings the card up, checks its first sector's signature, mounts the FAT
// volume through FatFs R0.16 (shared/fatfs/ffconf.h), and times how fast it
// reads with the LCD drawing on the same bus - the read test runs once the
// emulator has started, while the boot redraws the screen.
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
  // Whether FatFs mounted a FAT volume on the card, and how many entries its
  // root directory held at startup.
  bool is_fatfs_mounted;
  uint16_t num_root_entries;
  // The read test: how long reading kSdcardTestBytes took, 0 until it has
  // run, and how many frames the display drew meanwhile.
  uint32_t test_read_us;
  uint32_t test_frames_drawn;
} SdcardInfo;

enum {
  kSdcardBlockSize = 512,
  kSdcardTestBytes = 1024 * 1024,
};

// Look for a card on the LCD's bus, which LcdInit() has brought up, check its
// first sector, and mount its FAT volume. Returns what it found.
SdcardInfo SdcardStart(void);

// Whether SdcardStart() brought a card up at the block level.
bool SdcardIsReady(void);

// Unmount FatFs before exporting the whole SD card over USB mass storage, and
// remount it once USB export ends. Called on the startup task only.
void SdcardUnmount(void);
bool SdcardRemount(void);

// Read or write count 512-byte blocks starting at sector, for FatFs's diskio.
bool SdcardReadBlocks(uint32_t sector, uint8_t* buffer, uint32_t count);
bool SdcardWriteBlocks(uint32_t sector, const uint8_t* buffer, uint32_t count);

// Mark that SdcardRunReadTest() will run on the startup task so another task
// calling SdcardWaitReadTest() waits until it finishes before touching FatFs.
void SdcardBeginReadTest(void);

// Time reading kSdcardTestBytes from a card SdcardStart() found, meant to run
// while the display draws, and log it. Does nothing without a card.
void SdcardRunReadTest(void);

// Block until any startup read test has finished. Immediate when no read test
// was scheduled or once it has completed.
void SdcardWaitReadTest(void);

// Return the word-aligned DMA-capable internal SRAM transfer buffer (used by
// SdcardRunReadTest() after the launcher exits) and its length in bytes, for
// whole-file copies and blank-disk writes during launcher mode.
uint8_t* SdcardGetTransferBuffer(uint32_t* size);

SdcardInfo SdcardGetInfo(void);

const char* SdcardStateName(SdcardState state);

#endif  // YAX86_TDECK_SDCARD_H
