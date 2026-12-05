#include "shared/config/config_file_fatfs.h"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "ff.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/fs/fs_fatfs.h"

namespace {

using PairList = std::vector<std::pair<std::string, std::string>>;

bool CollectPair(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  (void)problem;
  auto* pairs = static_cast<PairList*>(context);
  pairs->emplace_back(key, value);
  return true;
}

class ConfigFileFatFsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  FATFS volume_{};
};

TEST_F(ConfigFileFatFsTest, MissingCreateUpdateAndReadBack) {
  char problem[kConfigFileProblemLength + 1] = {};
  PairList pairs;

  EXPECT_EQ(
      ConfigFileFatFsRead("YAX86.CFG", CollectPair, &pairs, problem),
      kConfigFileMissing);
  EXPECT_STREQ(problem, "no such file");

  const ConfigFileSetting initial[] = {
      {"boot_default", "DOS330"},
      {"boot_delay", "5"},
  };
  ASSERT_TRUE(ConfigFileFatFsUpdate("YAX86.CFG", initial, 2, problem))
      << problem;
  // Atomic replacement leaves no stray .new file.
  EXPECT_TRUE(FSExists("YAX86.CFG"));
  EXPECT_FALSE(FSExists("YAX86.NEW"));

  // Update one key, remove another, add a third.
  const ConfigFileSetting update[] = {
      {"boot_default", "BENCH"},
      {"boot_delay", nullptr},
      {"font", "ymini"},
  };
  ASSERT_TRUE(ConfigFileFatFsUpdate("YAX86.CFG", update, 3, problem))
      << problem;
  EXPECT_FALSE(FSExists("YAX86.NEW"));

  pairs.clear();
  EXPECT_EQ(
      ConfigFileFatFsRead("YAX86.CFG", CollectPair, &pairs, problem),
      kConfigFileOk);
  ASSERT_EQ(pairs.size(), 2u);
  EXPECT_EQ(
      pairs[0],
      std::make_pair(std::string("boot_default"), std::string("BENCH")));
  EXPECT_EQ(
      pairs[1], std::make_pair(std::string("font"), std::string("ymini")));
}

TEST_F(ConfigFileFatFsTest, RejectsOverlongFile) {
  FIL file;
  ASSERT_EQ(f_open(&file, "BIG.CFG", FA_WRITE | FA_CREATE_ALWAYS), FR_OK);
  std::string big(kConfigFileMaxBytes + 10, '#');
  UINT written = 0;
  ASSERT_EQ(
      f_write(&file, big.data(), static_cast<UINT>(big.size()), &written),
      FR_OK);
  ASSERT_EQ(f_close(&file), FR_OK);

  char problem[kConfigFileProblemLength + 1] = {};
  PairList pairs;
  EXPECT_EQ(
      ConfigFileFatFsRead("BIG.CFG", CollectPair, &pairs, problem),
      kConfigFileProblem);
  EXPECT_STREQ(problem, "longer than 2048 bytes");
}

}  // namespace
