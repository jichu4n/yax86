#include "shared/fs/fatfs_test_disk.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// diskio.h depends on types from ff.h.
// clang-format off
#include "ff.h"
#include "diskio.h"
// clang-format on

namespace fatfs_test {

namespace {

constexpr uint32_t kSectorSize = 512;
constexpr uint32_t kFat12Sectors = 256;    // 128 KB RAM disk.
constexpr uint32_t kFat16Sectors = 32768;  // 16 MB RAM disk.

std::vector<uint8_t> g_disk;
uint32_t g_num_sectors = 0;
bool g_disk_ready = false;
uint64_t g_read_sectors = 0;

void WriteLE16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

}  // namespace

void FormatFreshFat12Disk() {
  g_num_sectors = kFat12Sectors;
  g_disk.assign(g_num_sectors * kSectorSize, 0);
  uint8_t* bpb = g_disk.data();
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
  // Total 16-bit sectors = kFat12Sectors.
  WriteLE16(&bpb[19], static_cast<uint16_t>(kFat12Sectors));
  // Media descriptor = fixed disk.
  bpb[21] = 0xF8;
  // Sectors per FAT = 1 (holds up to 341 FAT12 entries).
  WriteLE16(&bpb[22], 1);
  // Sectors per track.
  WriteLE16(&bpb[24], 16);
  // Heads.
  WriteLE16(&bpb[26], 2);
  // Extended boot signature.
  bpb[38] = 0x29;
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

void FormatFreshFat16Disk() {
  // 32,768 sectors (16 MB), 4 sectors (2 KB) per cluster, 32 sectors per FAT,
  // 512 root entries (32 sectors) -> 8,167 data clusters (standard FAT16).
  constexpr uint8_t kSectorsPerCluster = 4;
  constexpr uint16_t kSectorsPerFat = 32;
  g_num_sectors = kFat16Sectors;
  g_disk.assign(g_num_sectors * kSectorSize, 0);
  uint8_t* bpb = g_disk.data();
  bpb[0] = 0xEB;
  bpb[1] = 0x3C;
  bpb[2] = 0x90;
  std::memcpy(&bpb[3], "YAX86TST", 8);
  // Bytes per sector = 512.
  WriteLE16(&bpb[11], kSectorSize);
  // Sectors per cluster = 4 (2 KB).
  bpb[13] = kSectorsPerCluster;
  // Reserved sectors = 1.
  WriteLE16(&bpb[14], 1);
  // Number of FATs = 2.
  bpb[16] = 2;
  // Root directory entries = 512 (32 sectors).
  WriteLE16(&bpb[17], 512);
  // Total 16-bit sectors = kFat16Sectors.
  WriteLE16(&bpb[19], static_cast<uint16_t>(kFat16Sectors));
  // Media descriptor = fixed disk.
  bpb[21] = 0xF8;
  // Sectors per FAT = 32 (holds up to 8,192 FAT16 entries).
  WriteLE16(&bpb[22], kSectorsPerFat);
  // Sectors per track.
  WriteLE16(&bpb[24], 32);
  // Heads.
  WriteLE16(&bpb[26], 8);
  // Extended boot signature.
  bpb[38] = 0x29;
  std::memcpy(&bpb[43], "YAX86TEST16", 11);
  std::memcpy(&bpb[54], "FAT16   ", 8);
  bpb[510] = 0x55;
  bpb[511] = 0xAA;

  // Initialize both FAT16 tables with media byte + 16-bit EOC markers.
  for (uint32_t fat = 0; fat < 2; ++fat) {
    uint8_t* f = &g_disk[(1 + fat * kSectorsPerFat) * kSectorSize];
    f[0] = 0xF8;
    f[1] = 0xFF;
    f[2] = 0xFF;
    f[3] = 0xFF;
  }
  g_disk_ready = true;
}

void EjectDisk() { g_disk_ready = false; }

void ResetReadSectorCount() { g_read_sectors = 0; }

uint64_t ReadSectorCount() { return g_read_sectors; }

int SetFatEntryAttr(const char* name_11, uint8_t attr_bits) {
  int updated = 0;
  for (size_t offset = 0; offset + 32 <= g_disk.size(); offset += 32) {
    if (std::memcmp(&g_disk[offset], name_11, 11) == 0) {
      g_disk[offset + 11] =
          static_cast<uint8_t>(g_disk[offset + 11] | attr_bits);
      ++updated;
    }
  }
  return updated;
}

void WriteFile(const char* path, const std::string& text) {
  FIL file;
  ASSERT_EQ(f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS), FR_OK) << path;
  UINT written = 0;
  const FRESULT write_res =
      f_write(&file, text.data(), static_cast<UINT>(text.size()), &written);
  const FRESULT close_res = f_close(&file);
  ASSERT_EQ(write_res, FR_OK) << path;
  ASSERT_EQ(written, text.size()) << path;
  ASSERT_EQ(close_res, FR_OK) << path;
}

std::string ReadFile(const char* path) {
  FIL file;
  const FRESULT open_res = f_open(&file, path, FA_READ);
  EXPECT_EQ(open_res, FR_OK) << path;
  if (open_res != FR_OK) {
    return {};
  }
  std::string out;
  char buf[512];
  for (;;) {
    UINT read = 0;
    const FRESULT read_res = f_read(&file, buf, sizeof(buf), &read);
    EXPECT_EQ(read_res, FR_OK) << path;
    if (read_res != FR_OK || read == 0) {
      break;
    }
    out.append(buf, read);
  }
  EXPECT_EQ(f_close(&file), FR_OK) << path;
  return out;
}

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
      sector + count > fatfs_test::g_num_sectors) {
    return RES_ERROR;
  }
  std::memcpy(
      buff, &fatfs_test::g_disk[sector * fatfs_test::kSectorSize],
      count * fatfs_test::kSectorSize);
  fatfs_test::g_read_sectors += count;
  return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE* buff, LBA_t sector, UINT count) {
  if (pdrv != 0 || !fatfs_test::g_disk_ready ||
      sector + count > fatfs_test::g_num_sectors) {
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
