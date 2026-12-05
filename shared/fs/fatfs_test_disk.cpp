#include "shared/fs/fatfs_test_disk.h"

#include <cstdint>
#include <cstring>

// diskio.h depends on types from ff.h.
// clang-format off
#include "ff.h"
#include "diskio.h"
// clang-format on

namespace fatfs_test {

namespace {

constexpr uint32_t kSectorSize = 512;
constexpr uint32_t kNumSectors = 256;  // 128 KB RAM disk.

uint8_t g_disk[kNumSectors * kSectorSize];
bool g_disk_ready = false;

void WriteLE16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

}  // namespace

void FormatFreshFat12Disk() {
  std::memset(g_disk, 0, sizeof(g_disk));
  uint8_t* bpb = g_disk;
  bpb[0] = 0xEB;
  bpb[1] = 0x3C;
  bpb[2] = 0x90;
  std::memcpy(&bpb[3], "YAX86TST", 8);
  // Bytes per sector = 512.
  WriteLE16(&bpb[11], kSectorSize);
  // Sectors per cluster = 1.
  bpb[13] = 1;
  // Reserved sectors = 1.
  WriteLE16(&bpb[14], 1);
  // Number of FATs = 2.
  bpb[16] = 2;
  // Root directory entries = 112 (7 sectors).
  WriteLE16(&bpb[17], 112);
  // Total 16-bit sectors = kNumSectors.
  WriteLE16(&bpb[19], static_cast<uint16_t>(kNumSectors));
  // Media descriptor = fixed disk.
  bpb[21] = 0xF8;
  // Sectors per FAT = 1 (holds up to 341 FAT12 entries).
  WriteLE16(&bpb[22], 1);
  WriteLE16(&bpb[24], 16);  // Sectors per track.
  WriteLE16(&bpb[26], 2);   // Heads.
  bpb[38] = 0x29;           // Extended boot signature.
  std::memcpy(&bpb[43], "YAX86TEST  ", 11);
  std::memcpy(&bpb[54], "FAT12   ", 8);
  bpb[510] = 0x55;
  bpb[511] = 0xAA;

  // Initialize both FAT tables (sectors 1 and 2) with media byte + EOC markers.
  for (uint32_t fat = 0; fat < 2; ++fat) {
    uint8_t* f = &g_disk[(1 + fat) * kSectorSize];
    f[0] = 0xF8;
    f[1] = 0xFF;
    f[2] = 0xFF;
  }
  g_disk_ready = true;
}

void EjectDisk() { g_disk_ready = false; }

}  // namespace fatfs_test

extern "C" {

DSTATUS disk_status(BYTE pdrv) {
  return pdrv == 0 && fatfs_test::g_disk_ready ? 0 : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv) {
  return pdrv == 0 && fatfs_test::g_disk_ready ? 0 : STA_NOINIT;
}

DRESULT disk_read(BYTE pdrv, BYTE* buff, LBA_t sector, UINT count) {
  if (pdrv != 0 || !fatfs_test::g_disk_ready ||
      sector + count > fatfs_test::kNumSectors) {
    return RES_ERROR;
  }
  std::memcpy(
      buff, &fatfs_test::g_disk[sector * fatfs_test::kSectorSize],
      count * fatfs_test::kSectorSize);
  return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE* buff, LBA_t sector, UINT count) {
  if (pdrv != 0 || !fatfs_test::g_disk_ready ||
      sector + count > fatfs_test::kNumSectors) {
    return RES_ERROR;
  }
  std::memcpy(
      &fatfs_test::g_disk[sector * fatfs_test::kSectorSize], buff,
      count * fatfs_test::kSectorSize);
  return RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void* buff) {
  (void)buff;
  if (pdrv != 0 || !fatfs_test::g_disk_ready) {
    return RES_NOTRDY;
  }
  return cmd == CTRL_SYNC ? RES_OK : RES_PARERR;
}

}  // extern "C"
