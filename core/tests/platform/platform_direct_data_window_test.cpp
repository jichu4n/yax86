#include <vector>

#include "gtest/gtest.h"
#include "platform.h"

namespace {

constexpr uint16_t kProgramOffset = 0x0100;
// Somewhere in conventional memory well clear of the program.
constexpr uint16_t kDataOffset = 0x0200;
// Segment whose base sits 16 bytes below the top of conventional memory, so
// that a word read at offset 0x000F straddles the top of the window without
// wrapping the offset.
constexpr uint16_t kSegmentBelowTopOfRAM = 0x0FFF;
// CGA video memory, which is mapped but is not conventional memory.
constexpr uint16_t kCGASegment = 0xB800;

enum : uint8_t {
  kOpNop = 0x90,
  kOpHlt = 0xF4,
  // MOV AL, imm8
  kOpMovAlImm8 = 0xB0,
  // MOV AL, moffs8
  kOpMovAlMoffs8 = 0xA0,
  // MOV moffs8, AL
  kOpMovMoffs8Al = 0xA2,
  // MOV AX, moffs16
  kOpMovAxMoffs16 = 0xA1,
  // MOV moffs16, AX
  kOpMovMoffs16Ax = 0xA3,
  // MOV AX, imm16
  kOpMovAxImm16 = 0xB8,
};

// Operands are read and written by indexing the host's memory directly when
// the platform hands the CPU a window over it. These pin down where the window
// stops - the addresses above it, and the debug features it may not hide.
class PlatformDirectDataWindowTest : public ::testing::Test {
 protected:
  void SetUp() override {
    platform_.config.direct_memory_size = sizeof(ram_);
    platform_.config.context = this;
    platform_.config.direct_memory = ram_;
    platform_.config.vram = vram_;
    // Named rather than left to default, since kCGASegment below and the size
    // of vram_ both depend on which adapter is mapped.
    platform_.config.video_adapter = Y_VIDEO_ADAPTER_CGA;

    ASSERT_TRUE(YPlatformInit(&platform_));
    platform_.cpu.registers[Y_CPU_CS] = 0;
    platform_.cpu.registers[Y_CPU_IP] = kProgramOffset;
    platform_.cpu.registers[Y_CPU_DS] = 0;
    platform_.cpu.registers[Y_CPU_SS] = 0;
    platform_.cpu.registers[Y_CPU_SP] = 0xFFFE;
  }

  void Load(const std::vector<uint8_t>& code) {
    for (size_t i = 0; i < code.size(); ++i) {
      ram_[kProgramOffset + i] = code[i];
    }
  }

  YPlatformRunStatus RunInstructions(int num_instructions) {
    YPlatformRunStatus status = Y_PLATFORM_RUNNING;
    for (int i = 0; i < num_instructions; ++i) {
      status = YPlatformTick(&platform_);
      if (status != Y_PLATFORM_RUNNING) {
        return status;
      }
    }
    return status;
  }

  uint8_t al() const { return platform_.cpu.registers[Y_CPU_AX] & 0xFF; }
  uint16_t ax() const { return platform_.cpu.registers[Y_CPU_AX]; }

  YPlatformState platform_ = {};
  uint8_t ram_[64 * 1024] = {0};
  uint8_t vram_[Y_VIDEO_CGA_VRAM_SIZE] = {0};
};

TEST_F(PlatformDirectDataWindowTest, OpensAWindowOverConventionalMemory) {
  EXPECT_EQ(platform_.cpu.direct_data_window.data, ram_);
  EXPECT_EQ(platform_.cpu.direct_data_window.end, sizeof(ram_));
}

TEST_F(PlatformDirectDataWindowTest, OperandReadsAndWritesGoThroughTheWindow) {
  ram_[kDataOffset] = 0x11;
  Load(
      {kOpMovAlImm8, 0x42,
       // MOV [kDataOffset], AL
       kOpMovMoffs8Al, kDataOffset & 0xFF, kDataOffset >> 8,
       // MOV AL, [kDataOffset + 1]
       kOpMovAlMoffs8, (kDataOffset + 1) & 0xFF, (kDataOffset + 1) >> 8,
       kOpHlt});
  ram_[kDataOffset + 1] = 0x5A;

  ASSERT_EQ(RunInstructions(3), Y_PLATFORM_RUNNING);
  EXPECT_EQ(ram_[kDataOffset], 0x42);
  EXPECT_EQ(al(), 0x5A);
}

// The window is a pointer into the host's own storage rather than a copy of
// it, so a write the host makes itself - or one made by DMA - is visible to
// the next access with nothing to invalidate.
TEST_F(PlatformDirectDataWindowTest, HostWritesAreVisibleThroughTheWindow) {
  Load({kOpMovAlMoffs8, kDataOffset & 0xFF, kDataOffset >> 8, kOpHlt});
  ram_[kDataOffset] = 0x7E;

  ASSERT_EQ(RunInstructions(1), Y_PLATFORM_RUNNING);
  EXPECT_EQ(al(), 0x7E);
}

// Video memory is mapped, but its writes go to the adapter rather than to a
// buffer, so it is above the window and takes the ordinary path.
TEST_F(
    PlatformDirectDataWindowTest, AddressesAboveTheWindowTakeTheOrdinaryPath) {
  Load({kOpMovAlImm8, 0x41, kOpMovMoffs8Al, 0x00, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_DS] = kCGASegment;

  ASSERT_EQ(RunInstructions(2), Y_PLATFORM_RUNNING);
  EXPECT_EQ(vram_[0], 0x41);
}

// A word whose low byte is the last byte of the window has its high byte
// outside it, so the two halves take different paths. Nothing above
// conventional memory is mapped here, so the high byte reads as open bus.
TEST_F(PlatformDirectDataWindowTest, WordStraddlingTheTopOfTheWindow) {
  Load({kOpMovAxMoffs16, 0x0F, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_DS] = kSegmentBelowTopOfRAM;
  ram_[sizeof(ram_) - 1] = 0x34;

  ASSERT_EQ(RunInstructions(1), Y_PLATFORM_RUNNING);
  EXPECT_EQ(ax(), 0xFF34);
}

// Registering a region recomputes the window rather than discarding it, so a
// region that has nothing to do with address 0 leaves it in place.
TEST_F(
    PlatformDirectDataWindowTest, RegisteringAnUnrelatedRegionKeepsTheWindow) {
  static uint8_t region[4096] = {0};
  YPlatformMemoryMapEntry entry = {0};
  entry.entry_type = 0x7F;
  entry.start = 0xD0000;
  entry.end = 0xD0000 + sizeof(region) - 1;
  entry.read_data = region;
  entry.write_data = region;
  ASSERT_TRUE(YPlatformRegisterMemoryMapEntry(&platform_, &entry));
  YPlatformUpdateAfterMemoryMapChange(&platform_);

  EXPECT_EQ(platform_.cpu.direct_data_window.data, ram_);
  EXPECT_EQ(platform_.cpu.direct_data_window.end, sizeof(ram_));
}

// A word write whose low byte is the last byte of the direct window writes the
// low byte into the window and sends the high byte through the ordinary path.
TEST_F(PlatformDirectDataWindowTest, WordWriteStraddlingTheTopOfTheWindow) {
  Load({kOpMovAxImm16, 0x34, 0x12, kOpMovMoffs16Ax, 0x0F, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_DS] = kSegmentBelowTopOfRAM;

  ASSERT_EQ(RunInstructions(2), Y_PLATFORM_RUNNING);
  EXPECT_EQ(ram_[sizeof(ram_) - 1], 0x34);
}

// A word write inside the direct window updates the decode cache's write count
// identically to two byte writes, including reaching 0xFF from 0xFE.
TEST_F(
    PlatformDirectDataWindowTest,
    WordWriteInDirectWindowReaching0xFFInvalidatesCodePage) {
  // Cache two entries on code page 2 (0x0400 and 0x0410) at generation 1.
  ram_[0x0400] = kOpNop;
  ram_[0x0410] = kOpMovAlImm8;
  ram_[0x0411] = 0x11;
  ram_[0x0412] = kOpHlt;
  platform_.cpu.registers[Y_CPU_IP] = 0x0410;
  ASSERT_EQ(RunInstructions(1), Y_PLATFORM_RUNNING);
  ASSERT_EQ(al(), 0x11);

  const uint32_t code_page = 0x0400 >> Y_CPU_CODE_PAGE_SHIFT;
  ASSERT_EQ(platform_.cpu.code_page_generation[code_page], 1u);

  // Set generation to 0xFE and patch MOV AL, 0x11 -> MOV AL, 0x77 with a word
  // write at 0x0410.
  platform_.cpu.code_page_generation[code_page] = 0xFE;
  Load(
      {kOpMovAxImm16, kOpMovAlImm8, 0x77, kOpMovMoffs16Ax, 0x10, 0x04, kOpHlt});
  platform_.cpu.registers[Y_CPU_IP] = kProgramOffset;
  ASSERT_EQ(RunInstructions(2), Y_PLATFORM_RUNNING);
  EXPECT_EQ(platform_.cpu.code_page_generation[code_page], 0u);

  // Re-populate code page 2 back to generation 1 via 0x0400, then run 0x0410
  // to verify the old generation-1 slot at 0x0410 was invalidated.
  platform_.cpu.registers[Y_CPU_IP] = 0x0400;
  ASSERT_EQ(RunInstructions(1), Y_PLATFORM_RUNNING);
  ASSERT_EQ(platform_.cpu.code_page_generation[code_page], 1u);

  platform_.cpu.registers[Y_CPU_IP] = 0x0410;
  ASSERT_EQ(RunInstructions(1), Y_PLATFORM_RUNNING);
  EXPECT_EQ(al(), 0x77);
}

}  // namespace
