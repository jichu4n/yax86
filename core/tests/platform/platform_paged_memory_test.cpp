#include <cstring>
#include <vector>

#include "gtest/gtest.h"
#include "platform.h"

namespace {

enum : uint8_t {
  kOpHlt = 0xF4,
  // PUSH AX / POP BX
  kOpPushAx = 0x50,
  kOpPopBx = 0x5B,
  // MOV AL, imm8
  kOpMovAlImm8 = 0xB0,
  // MOV BL, imm8
  kOpMovBlImm8 = 0xB3,
  // MOV AX, imm16
  kOpMovAxImm16 = 0xB8,
  // MOV AL, [moffs16]
  kOpMovAlMoffs = 0xA0,
  // MOV AX, [moffs16]
  kOpMovAxMoffs = 0xA1,
  // MOV [moffs16], AL
  kOpMovMoffsAl = 0xA2,
  // MOV [moffs16], AX
  kOpMovMoffsAx = 0xA3,
  // MOV AX, [BX] (8B 07) / MOV [BX], AX (89 07)
  kOpMovRm16R16 = 0x89,
  kOpMovR16Rm16 = 0x8B,
  kModRmAxIndirectBx = 0x07,
  // INT imm8 / IRET
  kOpIntImm8 = 0xCD,
  kOpIret = 0xCF,
};

constexpr uint32_t kDirectSize = 64 * 1024;
constexpr uint32_t kPagedSize = 64 * 1024;
constexpr uint8_t kPageShift = 9;
constexpr uint32_t kPageSize = 1 << kPageShift;
constexpr uint32_t kNumPages = kPagedSize >> kPageShift;
constexpr uint32_t kMaxFrames = 4;
// The paged region starts here, at segment 0x1000.
constexpr uint32_t kPagedStart = kDirectSize;
constexpr uint16_t kPagedSegment = kPagedStart >> 4;
// A frame holding no page.
constexpr uint32_t kNoPage = 0xFFFFFFFF;

// A small paging host: a few frames, the pages in a backing store of their
// own, a frame given to the page longest in one when none is free, and a page
// written back only once written.
class PlatformPagedMemoryTest : public ::testing::Test {
 protected:
  void SetUp() override {
    for (uint32_t i = 0; i < kPagedSize; ++i) {
      backing_[i] = static_cast<uint8_t>(i * 7 + (i >> 8));
    }
  }

  bool Init(
      uint32_t num_frames = kMaxFrames, uint32_t paged_size = kPagedSize) {
    num_frames_ = num_frames;
    paged_.context = this;
    paged_.size = paged_size;
    paged_.page_shift = kPageShift;
    paged_.pages = pages_;
    paged_.frames = frames_;
    paged_.page_fault_fn = PageFault;
    platform_.config.direct_memory_size = kDirectSize;
    platform_.config.direct_memory = ram_;
    platform_.config.paged_memory = &paged_;
    platform_.config.vram = vram_;
    if (!YPlatformInit(&platform_)) {
      return false;
    }
    platform_.cpu.registers[Y_CPU_SS] = 0;
    platform_.cpu.registers[Y_CPU_SP] = 0xFFFE;
    return true;
  }

  static void PageFault(
      YPlatformPagedMemory* memory, uint32_t page, bool is_write) {
    auto* self = static_cast<PlatformPagedMemoryTest*>(memory->context);
    self->faults_.push_back({page, is_write});
    if (self->fail_faults_) {
      return;
    }
    uint16_t& entry = self->pages_[page];
    const uint32_t old_frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
    if (!(entry & Y_CPU_PAGED_DATA_RESIDENT) &&
        old_frame < self->frames_used_ &&
        self->frame_page_[old_frame] == page) {
      // Still in its frame, RESIDENT cleared to sample use: DIRTY stands.
      entry |= Y_CPU_PAGED_DATA_RESIDENT;
    } else if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
      uint32_t frame;
      if (self->frames_used_ < self->num_frames_) {
        frame = self->frames_used_++;
      } else {
        frame = self->next_victim_;
        self->next_victim_ = (self->next_victim_ + 1) % self->num_frames_;
        self->Evict(self->frame_page_[frame]);
      }
      std::memcpy(
          &self->frames_[frame * kPageSize], &self->backing_[page * kPageSize],
          kPageSize);
      self->frame_page_[frame] = page;
      entry = static_cast<uint16_t>(frame | Y_CPU_PAGED_DATA_RESIDENT);
    }
    if (is_write) {
      entry |= Y_CPU_PAGED_DATA_DIRTY;
    }
  }

  void Evict(uint32_t page) {
    const uint16_t entry = pages_[page];
    const uint32_t frame = entry & Y_CPU_PAGED_DATA_FRAME_MASK;
    if (entry & Y_CPU_PAGED_DATA_DIRTY) {
      std::memcpy(
          &backing_[page * kPageSize], &frames_[frame * kPageSize], kPageSize);
    }
    // Scribbled over, so that a read of the frame for this page gets it wrong.
    std::memset(&frames_[frame * kPageSize], 0xCC, kPageSize);
    frame_page_[frame] = kNoPage;
    pages_[page] = 0;
  }

  void Load(uint32_t address, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); ++i) {
      YPlatformWriteMemoryByte(&platform_, address + i, bytes[i]);
    }
  }

  void RunUntilHalt() {
    for (int i = 0; i < 100; ++i) {
      if (YPlatformTick(&platform_) != Y_PLATFORM_RUNNING ||
          platform_.cpu.is_halted) {
        return;
      }
    }
  }

  uint8_t al() const { return platform_.cpu.registers[Y_CPU_AX] & 0xFF; }
  uint8_t bl() const { return platform_.cpu.registers[Y_CPU_BX] & 0xFF; }
  uint16_t ax() const { return platform_.cpu.registers[Y_CPU_AX]; }
  uint16_t bx() const { return platform_.cpu.registers[Y_CPU_BX]; }

  struct Fault {
    uint32_t page;
    bool write;
  };

  YPlatformState platform_ = {};
  YPlatformPagedMemory paged_ = {};
  uint8_t ram_[kDirectSize] = {0};
  uint8_t vram_[Y_VIDEO_CGA_VRAM_SIZE] = {0};
  uint16_t pages_[kNumPages] = {0};
  uint8_t frames_[kMaxFrames * kPageSize] = {0};
  uint8_t backing_[kPagedSize] = {0};
  uint32_t frame_page_[kMaxFrames] = {0};
  uint32_t num_frames_ = kMaxFrames;
  uint32_t frames_used_ = 0;
  uint32_t next_victim_ = 0;
  bool fail_faults_ = false;
  std::vector<Fault> faults_;
};

TEST_F(PlatformPagedMemoryTest, EveryByteReadsBackThroughFarFewerFrames) {
  ASSERT_TRUE(Init());
  for (uint32_t i = 0; i < kPagedSize; ++i) {
    YPlatformWriteMemoryByte(
        &platform_, kPagedStart + i, static_cast<uint8_t>(i ^ (i >> 9)));
  }
  for (uint32_t i = 0; i < kPagedSize; ++i) {
    ASSERT_EQ(
        YPlatformReadMemoryByte(&platform_, kPagedStart + i),
        static_cast<uint8_t>(i ^ (i >> 9)))
        << i;
  }
}

TEST_F(PlatformPagedMemoryTest, PhysicalMemoryIsNotPaged) {
  ASSERT_TRUE(Init());
  YPlatformWriteMemoryByte(&platform_, kDirectSize - 1, 0x5A);
  EXPECT_EQ(ram_[kDirectSize - 1], 0x5A);
  EXPECT_TRUE(faults_.empty());
  // The CPU still indexes it directly.
  EXPECT_EQ(platform_.cpu.direct_data_window.end, kDirectSize);
}

TEST_F(PlatformPagedMemoryTest, AReadHandsThePageOutReadOnly) {
  ASSERT_TRUE(Init());
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 5), backing_[5]);
  ASSERT_EQ(faults_.size(), 1u);
  EXPECT_EQ(faults_[0].page, 0u);
  EXPECT_FALSE(faults_[0].write);
  // A second read of the page is the frame's.
  YPlatformReadMemoryByte(&platform_, kPagedStart + 6);
  EXPECT_EQ(faults_.size(), 1u);
  // The first write is asked about, so the host knows to write it back.
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 7, 0x11);
  ASSERT_EQ(faults_.size(), 2u);
  EXPECT_EQ(faults_[1].page, 0u);
  EXPECT_TRUE(faults_[1].write);
  // And the next is not.
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 8, 0x22);
  EXPECT_EQ(faults_.size(), 2u);
}

TEST_F(PlatformPagedMemoryTest, ClearingResidentAsksAboutTheNextRead) {
  ASSERT_TRUE(Init());
  YPlatformReadMemoryByte(&platform_, kPagedStart);
  pages_[0] &= static_cast<uint16_t>(~Y_CPU_PAGED_DATA_RESIDENT);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart), backing_[0]);
  ASSERT_EQ(faults_.size(), 2u);
  EXPECT_EQ(faults_[1].page, 0u);
}

TEST_F(PlatformPagedMemoryTest, AFaultLeftUnansweredReadsOpenBus) {
  ASSERT_TRUE(Init());
  fail_faults_ = true;
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 1), 0xFF);
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 1, 0x00);
  EXPECT_EQ(faults_.size(), 2u);
  fail_faults_ = false;
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 1), backing_[1]);
}

TEST_F(PlatformPagedMemoryTest, RunsCodeAcrossAPageBoundary) {
  ASSERT_TRUE(Init());
  // MOV AL, 0x42 split across pages 0 and 1, then MOV BL, 0x24.
  Load(
      kPagedStart + kPageSize - 1,
      {kOpMovAlImm8, 0x42, kOpMovBlImm8, 0x24, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = kPageSize - 1;
  RunUntilHalt();
  EXPECT_EQ(al(), 0x42);
  EXPECT_EQ(bl(), 0x24);
}

// One frame, shared by the code and the data it reads. Reading the data takes
// the code's frame, and the next fetch must not take the data's bytes for the
// code's: the window instruction fetch kept into the frame has to go.
TEST_F(PlatformPagedMemoryTest, AFrameTakenFromCodeIsNotFetchedFrom) {
  ASSERT_TRUE(Init(1));
  // MOV AL, [0x0400] reads page 2; MOV BL, 0x24; HLT.
  Load(kPagedStart, {kOpMovAlMoffs, 0x00, 0x04, kOpMovBlImm8, 0x24, kOpHlt});
  Load(kPagedStart + 0x400, {0x99});
  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0;
  RunUntilHalt();
  EXPECT_EQ(al(), 0x99);
  EXPECT_EQ(bl(), 0x24);
  EXPECT_TRUE(platform_.cpu.is_halted);
}

// The same, with the code writing: its page is written back on the way out
// and the write is there when it comes back.
TEST_F(PlatformPagedMemoryTest, AWriteSurvivesItsPageLeavingItsFrame) {
  ASSERT_TRUE(Init(1));
  // MOV AL, 0x77; MOV [0x0400], AL; MOV AL, [0x0001]; HLT. The third reads
  // back page 0's second byte, the 0x77 the first instruction was assembled
  // with.
  Load(
      kPagedStart, {kOpMovAlImm8, 0x77, kOpMovMoffsAl, 0x00, 0x04,
                    kOpMovAlMoffs, 0x01, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0;
  RunUntilHalt();
  EXPECT_EQ(al(), 0x77);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x400), 0x77);
  EXPECT_TRUE(platform_.cpu.is_halted);
}

// The CPU indexes a page its entry allows without asking, and asks about one
// it does not: a read of a page with RESIDENT cleared, and a write to one
// without DIRTY.
TEST_F(PlatformPagedMemoryTest, TheCPUAsksOnlyWhatTheEntryDoesNotAllow) {
  ASSERT_TRUE(Init());
  // MOV AL, [0x0400]; MOV AL, [0x0401]; MOV [0x0402], AL; MOV [0x0403], AL;
  // HLT, in direct memory, on page 2 of paged memory.
  Load(
      0x100, {kOpMovAlMoffs, 0x00, 0x04, kOpMovAlMoffs, 0x01, 0x04,
              kOpMovMoffsAl, 0x02, 0x04, kOpMovMoffsAl, 0x03, 0x04, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;
  RunUntilHalt();
  ASSERT_EQ(faults_.size(), 2u);
  EXPECT_EQ(faults_[0].page, 2u);
  EXPECT_FALSE(faults_[0].write);
  EXPECT_EQ(faults_[1].page, 2u);
  EXPECT_TRUE(faults_[1].write);
  EXPECT_EQ(
      YPlatformReadMemoryByte(&platform_, kPagedStart + 0x403),
      backing_[0x401]);

  // With RESIDENT cleared on the dirty page, the CPU asks about the first
  // read, and the host setting RESIDENT again is all the writes need.
  pages_[2] &= static_cast<uint16_t>(~Y_CPU_PAGED_DATA_RESIDENT);
  platform_.cpu.registers[Y_CPU_IP] = 0x100;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  ASSERT_EQ(faults_.size(), 3u);
  EXPECT_FALSE(faults_[2].write);

  // A write to a dirty page with RESIDENT cleared is asked about too: the CPU
  // writes in the frame only with both bits.
  pages_[2] &= static_cast<uint16_t>(~Y_CPU_PAGED_DATA_RESIDENT);
  platform_.cpu.registers[Y_CPU_IP] = 0x100 + 6;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  ASSERT_EQ(faults_.size(), 4u);
  EXPECT_TRUE(faults_[3].write);
}

TEST_F(PlatformPagedMemoryTest, ClearingResidentLeavesDirtyAndTheData) {
  ASSERT_TRUE(Init());
  YPlatformWriteMemoryByte(&platform_, kPagedStart, 0x11);
  ASSERT_EQ(faults_.size(), 1u);
  pages_[0] &= static_cast<uint16_t>(~Y_CPU_PAGED_DATA_RESIDENT);
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 1, 0x22);
  ASSERT_EQ(faults_.size(), 2u);
  EXPECT_TRUE(faults_[1].write);
  EXPECT_TRUE(pages_[0] & Y_CPU_PAGED_DATA_DIRTY);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart), 0x11);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 1), 0x22);
}

TEST_F(PlatformPagedMemoryTest, AllOfConventionalMemoryMayBePaged) {
  platform_.config.direct_memory_size = 0;
  paged_.context = this;
  paged_.size = kPagedSize;
  paged_.page_shift = kPageShift;
  paged_.pages = pages_;
  paged_.frames = frames_;
  paged_.page_fault_fn = PageFault;
  platform_.config.paged_memory = &paged_;
  platform_.config.vram = vram_;
  ASSERT_TRUE(YPlatformInit(&platform_));
  EXPECT_EQ(platform_.cpu.direct_data_window.end, 0u);
  YPlatformWriteMemoryByte(&platform_, 0x10, 0x3C);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, 0x10), 0x3C);
  EXPECT_EQ(faults_.size(), 1u);
}

TEST_F(PlatformPagedMemoryTest, InitRefusesPagesThatDoNotFit) {
  EXPECT_FALSE(Init(kMaxFrames, kPagedSize - 1));
}

TEST_F(PlatformPagedMemoryTest, InitRefusesPagesLargerThanTheMemoryMaps) {
  paged_.page_shift = Y_PLATFORM_MAX_PAGED_MEMORY_PAGE_SHIFT + 1;
  paged_.context = this;
  paged_.size = kPagedSize;
  paged_.pages = pages_;
  paged_.frames = frames_;
  paged_.page_fault_fn = PageFault;
  platform_.config.direct_memory_size = kDirectSize;
  platform_.config.direct_memory = ram_;
  platform_.config.paged_memory = &paged_;
  platform_.config.vram = vram_;
  EXPECT_FALSE(YPlatformInit(&platform_));
}

TEST_F(PlatformPagedMemoryTest, InitRefusesPhysicalMemoryEndingMidPage) {
  paged_.context = this;
  paged_.size = kPagedSize;
  paged_.page_shift = kPageShift;
  paged_.pages = pages_;
  paged_.frames = frames_;
  paged_.page_fault_fn = PageFault;
  platform_.config.direct_memory_size = kDirectSize - kPageSize;
  platform_.config.direct_memory = ram_;
  platform_.config.paged_memory = &paged_;
  platform_.config.vram = vram_;
  EXPECT_FALSE(YPlatformInit(&platform_));
}

TEST_F(PlatformPagedMemoryTest, InitRefusesMoreThan640KB) {
  paged_.context = this;
  paged_.size = Y_PLATFORM_MAX_CONVENTIONAL_MEMORY_SIZE;
  paged_.page_shift = kPageShift;
  paged_.pages = pages_;
  paged_.frames = frames_;
  paged_.page_fault_fn = PageFault;
  platform_.config.direct_memory_size = kDirectSize;
  platform_.config.direct_memory = ram_;
  platform_.config.paged_memory = &paged_;
  platform_.config.vram = vram_;
  EXPECT_FALSE(YPlatformInit(&platform_));
}

// A word read and write inside a single resident/dirty page (both aligned and
// unaligned offsets, and stack PUSH/POP) uses the paged fast path without extra
// faults.
TEST_F(PlatformPagedMemoryTest, WordReadAndWriteInsideOnePage) {
  ASSERT_TRUE(Init());
  // Bring page 2 in read-only, then make it dirty with a byte write so the
  // subsequent word accesses hit the fast path directly.
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 0x0400, 0x34);
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 0x0401, 0x12);
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 0x0402, 0x78);
  const size_t faults_before = faults_.size();

  // MOV AX, [0x0400] (aligned); MOV [0x0410], AX;
  // MOV AX, [0x0401] (odd offset); MOV [0x0411], AX;
  // PUSH AX; POP BX; HLT.
  Load(
      0x100,
      {kOpMovAxMoffs, 0x00, 0x04, kOpMovMoffsAx, 0x10, 0x04, kOpMovAxMoffs,
       0x01, 0x04, kOpMovMoffsAx, 0x11, 0x04, kOpPushAx, kOpPopBx, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_SS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_SP] = 0x04FE;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;
  RunUntilHalt();

  EXPECT_TRUE(platform_.cpu.is_halted);
  EXPECT_EQ(faults_.size(), faults_before);
  EXPECT_EQ(ax(), 0x7812);
  EXPECT_EQ(bx(), 0x7812);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0410), 0x34);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0411), 0x12);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0412), 0x78);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x04FC), 0x12);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x04FD), 0x78);
}

// A word straddling two paged pages must fault whichever half is not resident
// or not dirty.
TEST_F(PlatformPagedMemoryTest, WordStraddlingTwoPagesFaultsMissingPage) {
  ASSERT_TRUE(Init());
  // Bring page 0 in read-only; page 1 is not resident.
  YPlatformReadMemoryByte(&platform_, kPagedStart);
  ASSERT_EQ(faults_.size(), 1u);

  const uint16_t straddle_offset = kPageSize - 1;
  // MOV AX, [kPageSize - 1]; HLT.
  Load(
      0x100, {kOpMovAxMoffs, static_cast<uint8_t>(straddle_offset & 0xFF),
              static_cast<uint8_t>(straddle_offset >> 8), kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;
  RunUntilHalt();

  ASSERT_EQ(faults_.size(), 2u);
  EXPECT_EQ(faults_[1].page, 1u);
  EXPECT_FALSE(faults_[1].write);
  const uint16_t expected_read =
      static_cast<uint16_t>(backing_[straddle_offset]) |
      (static_cast<uint16_t>(backing_[straddle_offset + 1]) << 8);
  EXPECT_EQ(ax(), expected_read);

  // Mark page 0 dirty, evict page 1, and write a word across the boundary.
  YPlatformWriteMemoryByte(&platform_, kPagedStart, 0x01);
  Evict(1);
  const size_t faults_before_write = faults_.size();
  Load(
      0x200, {kOpMovAxImm16, 0xEF, 0xBE, kOpMovMoffsAx,
              static_cast<uint8_t>(straddle_offset & 0xFF),
              static_cast<uint8_t>(straddle_offset >> 8), kOpHlt});
  platform_.cpu.registers[Y_CPU_IP] = 0x200;
  platform_.cpu.is_halted = false;
  RunUntilHalt();

  ASSERT_EQ(faults_.size(), faults_before_write + 1);
  EXPECT_EQ(faults_.back().page, 1u);
  EXPECT_TRUE(faults_.back().write);
  EXPECT_EQ(
      YPlatformReadMemoryByte(&platform_, kPagedStart + straddle_offset), 0xEF);
  EXPECT_EQ(
      YPlatformReadMemoryByte(&platform_, kPagedStart + straddle_offset + 1),
      0xBE);
}

// A word at offset 0xFFFF in a paged segment wraps its high byte to offset 0 of
// the same segment rather than reading or writing past the segment end.
TEST_F(PlatformPagedMemoryTest, WordAtSegmentOffsetFFFFWrapsWithinSegment) {
  ASSERT_TRUE(Init());
  // Ensure both the last page and page 0 are resident and dirty.
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 0xFFFF, 0xCD);
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 0x0000, 0xAB);

  // MOV AX, [BX]; MOV AX, 0x1234; MOV [BX], AX; HLT.
  Load(
      0x100, {kOpMovR16Rm16, kModRmAxIndirectBx, kOpMovAxImm16, 0x34, 0x12,
              kOpMovRm16R16, kModRmAxIndirectBx, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_BX] = 0xFFFF;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;

  // Step the first instruction to verify the wrapped read.
  ASSERT_EQ(YPlatformTick(&platform_), Y_PLATFORM_RUNNING);
  EXPECT_EQ(ax(), 0xABCD);

  RunUntilHalt();
  EXPECT_TRUE(platform_.cpu.is_halted);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0xFFFF), 0x34);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0000), 0x12);
}

// A word whose low byte sits at the last byte of the direct window and whose
// high byte sits at byte 0 of the paged range splits cleanly across both.
TEST_F(PlatformPagedMemoryTest, WordStraddlingDirectAndPagedWindows) {
  ASSERT_TRUE(Init());
  ram_[kDirectSize - 1] = 0x56;
  // DS = 0x0FFF -> base 0x0FFF0, offset 0x000F -> 0x0FFFF (direct) and
  // 0x10000 (paged byte 0).
  Load(
      0x100, {kOpMovAxMoffs, 0x0F, 0x00, kOpMovAxImm16, 0x9A, 0x78,
              kOpMovMoffsAx, 0x0F, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = 0x0FFF;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;

  ASSERT_EQ(YPlatformTick(&platform_), Y_PLATFORM_RUNNING);
  const uint16_t expected_read =
      0x56u | (static_cast<uint16_t>(backing_[0]) << 8);
  EXPECT_EQ(ax(), expected_read);
  ASSERT_EQ(faults_.size(), 1u);
  EXPECT_EQ(faults_[0].page, 0u);
  EXPECT_FALSE(faults_[0].write);

  RunUntilHalt();
  EXPECT_TRUE(platform_.cpu.is_halted);
  ASSERT_EQ(faults_.size(), 2u);
  EXPECT_EQ(faults_[1].page, 0u);
  EXPECT_TRUE(faults_[1].write);
  EXPECT_EQ(ram_[kDirectSize - 1], 0x9A);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart), 0x78);
}

// A word write to a resident page whose DIRTY bit is clear must go to the host
// so DIRTY is set; the next word write to that page then hits the fast path.
TEST_F(PlatformPagedMemoryTest, WordWriteToCleanResidentPageFaultsToHost) {
  ASSERT_TRUE(Init());
  YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0400);
  ASSERT_EQ(faults_.size(), 1u);
  ASSERT_FALSE(pages_[2] & Y_CPU_PAGED_DATA_DIRTY);

  // MOV AX, 0xBEEF; MOV [0x0402], AX; MOV [0x0404], AX; HLT.
  Load(
      0x100, {kOpMovAxImm16, 0xEF, 0xBE, kOpMovMoffsAx, 0x02, 0x04,
              kOpMovMoffsAx, 0x04, 0x04, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;
  RunUntilHalt();

  ASSERT_EQ(faults_.size(), 2u);
  EXPECT_EQ(faults_[1].page, 2u);
  EXPECT_TRUE(faults_[1].write);
  EXPECT_TRUE(pages_[2] & Y_CPU_PAGED_DATA_DIRTY);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0402), 0xEF);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0403), 0xBE);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0404), 0xEF);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0405), 0xBE);
}

// Clearing RESIDENT on a dirty page forces both word reads and word writes to
// fault so the host can sample page use.
TEST_F(PlatformPagedMemoryTest, WordReadAndWriteWithResidentClearedFaults) {
  ASSERT_TRUE(Init());
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 0x0400, 0x11);
  YPlatformWriteMemoryByte(&platform_, kPagedStart + 0x0401, 0x22);
  ASSERT_TRUE(pages_[2] & Y_CPU_PAGED_DATA_DIRTY);

  // Clear RESIDENT and read a word.
  pages_[2] &= static_cast<uint16_t>(~Y_CPU_PAGED_DATA_RESIDENT);
  const size_t faults_before_read = faults_.size();
  Load(0x100, {kOpMovAxMoffs, 0x00, 0x04, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;
  RunUntilHalt();

  ASSERT_EQ(faults_.size(), faults_before_read + 1);
  EXPECT_EQ(faults_.back().page, 2u);
  EXPECT_FALSE(faults_.back().write);
  EXPECT_EQ(ax(), 0x2211);

  // Clear RESIDENT (keeping DIRTY) and write a word.
  pages_[2] &= static_cast<uint16_t>(~Y_CPU_PAGED_DATA_RESIDENT);
  const size_t faults_before_write = faults_.size();
  Load(0x200, {kOpMovAxImm16, 0x44, 0x33, kOpMovMoffsAx, 0x02, 0x04, kOpHlt});
  platform_.cpu.registers[Y_CPU_IP] = 0x200;
  platform_.cpu.is_halted = false;
  RunUntilHalt();

  ASSERT_EQ(faults_.size(), faults_before_write + 1);
  EXPECT_EQ(faults_.back().page, 2u);
  EXPECT_TRUE(faults_.back().write);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0402), 0x44);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0403), 0x33);
}

// One frame shared by code and word data: a word read and write taking the
// frame from code must invalidate the fetch window and preserve writes on
// eviction.
TEST_F(PlatformPagedMemoryTest, OneFrameWordReadAndWriteTakeFrameFromCode) {
  ASSERT_TRUE(Init(1));
  // MOV AX, [0x0400]; MOV [0x0402], AX; MOV BL, 0x5A; HLT.
  Load(
      kPagedStart, {kOpMovAxMoffs, 0x00, 0x04, kOpMovMoffsAx, 0x02, 0x04,
                    kOpMovBlImm8, 0x5A, kOpHlt});
  Load(kPagedStart + 0x0400, {0x34, 0x12});
  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0;
  RunUntilHalt();

  EXPECT_TRUE(platform_.cpu.is_halted);
  EXPECT_EQ(ax(), 0x1234);
  EXPECT_EQ(bl(), 0x5A);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0402), 0x34);
  EXPECT_EQ(YPlatformReadMemoryByte(&platform_, kPagedStart + 0x0403), 0x12);
}

// Interrupt vector table reads go through YCPUReadRawMemoryWord() and work when
// address 0 is paged.
TEST_F(PlatformPagedMemoryTest, InterruptVectorReadInPagedMemory) {
  platform_.config.direct_memory_size = 0;
  paged_.context = this;
  paged_.size = kPagedSize;
  paged_.page_shift = kPageShift;
  paged_.pages = pages_;
  paged_.frames = frames_;
  paged_.page_fault_fn = PageFault;
  platform_.config.paged_memory = &paged_;
  platform_.config.vram = vram_;
  ASSERT_TRUE(YPlatformInit(&platform_));

  // Vector 0x40 at 0x0100 -> 0000:0300.
  Load(0x0100, {0x00, 0x03, 0x00, 0x00});
  // Handler at 0000:0300: MOV AL, 0x55; IRET.
  Load(0x0300, {kOpMovAlImm8, 0x55, kOpIret});
  // Main code at 0000:0200: INT 0x40; HLT.
  Load(0x0200, {kOpIntImm8, 0x40, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_SS] = 0;
  platform_.cpu.registers[Y_CPU_SP] = 0x0500;
  platform_.cpu.registers[Y_CPU_IP] = 0x0200;
  RunUntilHalt();

  EXPECT_TRUE(platform_.cpu.is_halted);
  EXPECT_EQ(al(), 0x55);
}

// A word write into a code page updates code_page_generation identically to two
// single-byte writes, including wrapping past 0xFE / 0xFF and straddling a
// 512-byte code page boundary inside a larger paged page.
TEST_F(
    PlatformPagedMemoryTest,
    WordWriteReaching0xFFAndCodePageStraddleInvalidatesDecodeCache) {
  // Use 1KB paged pages so a single paged page spans two 512-byte code pages,
  // exercising both same-code-page and straddling word writes in the paged fast
  // path.
  constexpr uint8_t kLargePageShift = 10;
  constexpr uint32_t kLargePageSize = 1 << kLargePageShift;
  uint8_t large_frames[kMaxFrames * kLargePageSize] = {0};
  uint16_t large_pages[kPagedSize >> kLargePageShift] = {0};
  struct LargeContext {
    uint8_t* backing;
  } ctx = {backing_};
  paged_.context = &ctx;
  paged_.size = kPagedSize;
  paged_.page_shift = kLargePageShift;
  paged_.pages = large_pages;
  paged_.frames = large_frames;
  paged_.page_fault_fn = [](YPlatformPagedMemory* mem, uint32_t page,
                            bool is_write) {
    auto* c = static_cast<LargeContext*>(mem->context);
    uint16_t& entry = mem->pages[page];
    if (!(entry & Y_CPU_PAGED_DATA_RESIDENT)) {
      const uint32_t frame = page % kMaxFrames;
      std::memcpy(
          &mem->frames[frame * kLargePageSize],
          &c->backing[page * kLargePageSize], kLargePageSize);
      entry = static_cast<uint16_t>(frame | Y_CPU_PAGED_DATA_RESIDENT);
    }
    if (is_write) {
      entry |= Y_CPU_PAGED_DATA_DIRTY;
    }
  };
  platform_.config.direct_memory_size = kDirectSize;
  platform_.config.direct_memory = ram_;
  platform_.config.paged_memory = &paged_;
  platform_.config.vram = vram_;
  ASSERT_TRUE(YPlatformInit(&platform_));

  // Code page for kPagedStart (0x10000) is 0x10000 >> 9 = 128; the next
  // 512-byte code page is 129 (0x10200), still in paged page 0.
  const uint32_t code_page_0 = kPagedStart >> Y_CPU_CODE_PAGE_SHIFT;
  const uint32_t code_page_1 = code_page_0 + 1;

  // Put MOV AL, 0x11; HLT at kPagedStart + 0x0010 and a second entry at
  // kPagedStart + 0x0000 (both on code_page_0), plus MOV BL, 0x22; HLT at
  // kPagedStart + 0x0200 (code_page_1). Caching two entries on code_page_0
  // catches a naive +2 wrap from 0xFE -> 0 that skips invalidation: fetching
  // 0x0000 afterwards sets generation back to 1, which would re-match an
  // uninvalidated slot at 0x0010.
  Load(kPagedStart + 0x0000, {kOpHlt});
  Load(kPagedStart + 0x0010, {kOpMovAlImm8, 0x11, kOpHlt});
  Load(kPagedStart + 0x0200, {kOpMovBlImm8, 0x22, kOpHlt});
  // Run all three so they are cached (generation == 1).
  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x0000;
  RunUntilHalt();
  platform_.cpu.registers[Y_CPU_IP] = 0x0010;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  ASSERT_EQ(al(), 0x11);
  ASSERT_EQ(platform_.cpu.code_page_generation[code_page_0], 1u);

  platform_.cpu.registers[Y_CPU_IP] = 0x0200;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  ASSERT_EQ(bl(), 0x22);
  ASSERT_EQ(platform_.cpu.code_page_generation[code_page_1], 1u);

  // 1) Normal word write inside code_page_0 increments generation by 2.
  Load(0x100, {kOpMovAxImm16, 0x11, 0x00, kOpMovMoffsAx, 0x20, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_DS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x100;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  EXPECT_EQ(platform_.cpu.code_page_generation[code_page_0], 3u);

  // 2) Generation at 0xFE: a word write must invalidate code_page_0's slots
  // rather than wrapping the counter to 0 while leaving generation-1 slots
  // live.
  platform_.cpu.code_page_generation[code_page_0] = 0xFE;
  // Overwrite MOV AL, 0x11 at offset 0x0010 with MOV AL, 0x77 via word write.
  Load(
      0x120,
      {kOpMovAxImm16, kOpMovAlImm8, 0x77, kOpMovMoffsAx, 0x10, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_IP] = 0x120;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  EXPECT_EQ(platform_.cpu.code_page_generation[code_page_0], 0u);

  // Re-populate code_page_0 to generation 1 via offset 0x0000, then run 0x0010:
  // an uninvalidated slot at 0x0010 would wrongly execute MOV AL, 0x11.
  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x0000;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  ASSERT_EQ(platform_.cpu.code_page_generation[code_page_0], 1u);
  platform_.cpu.registers[Y_CPU_IP] = 0x0010;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  EXPECT_EQ(al(), 0x77);

  // 3) Generation at 0xFF: a word write also invalidates and leaves 0 (not 1).
  platform_.cpu.code_page_generation[code_page_0] = 0xFF;
  Load(
      0x140,
      {kOpMovAxImm16, kOpMovAlImm8, 0x88, kOpMovMoffsAx, 0x10, 0x00, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_IP] = 0x140;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  EXPECT_EQ(platform_.cpu.code_page_generation[code_page_0], 0u);

  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x0000;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  platform_.cpu.registers[Y_CPU_IP] = 0x0010;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  EXPECT_EQ(al(), 0x88);

  // 4) Word write straddling 512-byte code_page_0 / code_page_1 boundary at
  // offset 0x01FF (within one 1KB paged page): code_page_0 is at 0 (no cache),
  // code_page_1 is at 0xFF, so the high byte must invalidate code_page_1.
  platform_.cpu.code_page_generation[code_page_0] = 0;
  platform_.cpu.code_page_generation[code_page_1] = 0xFF;
  // Write 0x00 to 0x01FF and kOpMovAlImm8 (replacing MOV BL, 0x22 with
  // MOV AL, 0x22) to 0x0200.
  Load(
      0x160,
      {kOpMovAxImm16, 0x00, kOpMovAlImm8, kOpMovMoffsAx, 0xFF, 0x01, kOpHlt});
  platform_.cpu.registers[Y_CPU_CS] = 0;
  platform_.cpu.registers[Y_CPU_IP] = 0x160;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  EXPECT_EQ(platform_.cpu.code_page_generation[code_page_0], 0u);
  EXPECT_EQ(platform_.cpu.code_page_generation[code_page_1], 0u);

  platform_.cpu.registers[Y_CPU_CS] = kPagedSegment;
  platform_.cpu.registers[Y_CPU_IP] = 0x0200;
  platform_.cpu.is_halted = false;
  RunUntilHalt();
  EXPECT_EQ(al(), 0x22);
}

}  // namespace
