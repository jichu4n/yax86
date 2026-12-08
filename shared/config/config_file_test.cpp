#include "shared/config/config_file.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "ff.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/fs/fs.h"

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

bool RejectBadKey(
    const char* key, const char* value, void* context,
    char problem[kConfigFileProblemLength + 1]) {
  if (std::strcmp(key, "bad") == 0) {
    std::snprintf(problem, kConfigFileProblemLength + 1, "not allowed");
    return false;
  }
  if (context != nullptr) {
    auto* pairs = static_cast<PairList*>(context);
    pairs->emplace_back(key, value);
  }
  return true;
}

class ConfigFileTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat12Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
  }

  void TearDown() override { f_mount(nullptr, "", 0); }

  FATFS volume_{};
};

TEST_F(ConfigFileTest, ParsesCommentsMultiPairQuotedAndCrlf) {
  fatfs_test::WriteFile(
      "TEST.CFG",
      "# header comment\r\n"
      "boot_default=DOS330 boot_delay=5\r\n"
      "\n"
      "note=\"hello world\"\n");
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  EXPECT_EQ(
      ConfigFileRead("TEST.CFG", CollectPair, &pairs, problem), kConfigFileOk);
  EXPECT_STREQ(problem, "");
  ASSERT_EQ(pairs.size(), 3u);
  EXPECT_EQ(
      pairs[0],
      std::make_pair(std::string("boot_default"), std::string("DOS330")));
  EXPECT_EQ(
      pairs[1], std::make_pair(std::string("boot_delay"), std::string("5")));
  EXPECT_EQ(
      pairs[2],
      std::make_pair(std::string("note"), std::string("hello world")));
}

TEST_F(ConfigFileTest, KeepsReadingPastMalformedLinesAndRejectedPairs) {
  char problem[kConfigFileProblemLength + 1] = {};

  fatfs_test::WriteFile(
      "SYNTAX.CFG",
      "ok1=1\n"
      "not_a_pair\n"
      "ok2=2\n"
      "also_bad\n"
      "ok3=3\n");
  PairList pairs;
  EXPECT_EQ(
      ConfigFileRead("SYNTAX.CFG", CollectPair, &pairs, problem),
      kConfigFileProblem);
  EXPECT_STREQ(problem, "line 2 is not key=value pairs");
  ASSERT_EQ(pairs.size(), 3u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("ok1"), std::string("1")));
  EXPECT_EQ(pairs[1], std::make_pair(std::string("ok2"), std::string("2")));
  EXPECT_EQ(pairs[2], std::make_pair(std::string("ok3"), std::string("3")));

  pairs.clear();
  fatfs_test::WriteFile(
      "REJECT.CFG",
      "# comment\n"
      "ok1=1 bad=2 ok2=3\n"
      "bad=4 ok3=5\n");
  EXPECT_EQ(
      ConfigFileRead("REJECT.CFG", RejectBadKey, &pairs, problem),
      kConfigFileProblem);
  EXPECT_STREQ(problem, "line 2: not allowed");
  ASSERT_EQ(pairs.size(), 3u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("ok1"), std::string("1")));
  EXPECT_EQ(pairs[1], std::make_pair(std::string("ok2"), std::string("3")));
  EXPECT_EQ(pairs[2], std::make_pair(std::string("ok3"), std::string("5")));
}

TEST_F(ConfigFileTest, ReaderAndUpdaterAgreeOnFormattingVariations) {
  struct Case {
    const char* name;
    const char* input;
    const char* expected_updated;
  };
  const Case cases[] = {
      {"spaces_around_equals", "font = ymini\n", "font=atari800\n"},
      {"indented_comment", "  # comment\nfont=ymini\n",
       "  # comment\nfont=atari800\n"},
      {"trailing_comment", "font=ymini # note\n", "font=atari800 # note\n"},
      {"leading_tab", "\tfont=ymini\n", "\tfont=atari800\n"},
      {"trailing_tab", "font=ymini\t\n", "font=atari800\t\n"},
      {"utf8_bom",
       "\xEF\xBB\xBF"
       "font=ymini\n",
       "font=atari800\n"},
      {"uppercase_key", "FONT=ymini\n", "font=atari800\n"},
      {"spaces_and_uppercase_and_comment", "\tFONT = ymini # note\n",
       "\tfont=atari800 # note\n"},
  };
  const ConfigFileSetting setting = {"font", "atari800"};

  for (const Case& tc : cases) {
    SCOPED_TRACE(tc.name);

    fatfs_test::WriteFile("CASE.CFG", tc.input);
    PairList pairs;
    char problem[kConfigFileProblemLength + 1] = {};
    EXPECT_EQ(
        ConfigFileRead("CASE.CFG", CollectPair, &pairs, problem), kConfigFileOk)
        << problem;
    ASSERT_EQ(pairs.size(), 1u);
    EXPECT_EQ(
        pairs[0], std::make_pair(std::string("font"), std::string("ymini")));

    // Updater updates in place without garbling or duplicating the key.
    ASSERT_TRUE(ConfigFileUpdate("CASE.CFG", &setting, 1, problem)) << problem;
    EXPECT_EQ(fatfs_test::ReadFile("CASE.CFG"), tc.expected_updated);

    // Updated output round-trips back through the reader as font=atari800.
    pairs.clear();
    EXPECT_EQ(
        ConfigFileRead("CASE.CFG", CollectPair, &pairs, problem), kConfigFileOk)
        << problem;
    ASSERT_EQ(pairs.size(), 1u);
    EXPECT_EQ(
        pairs[0], std::make_pair(std::string("font"), std::string("atari800")));
  }
}

TEST_F(ConfigFileTest, HandlesMoreThanEightPairsOnOneLine) {
  fatfs_test::WriteFile(
      "TEN.CFG",
      "k1=1 k2=2 k3=3 k4=4 k5=5 k6=6 k7=7 k8=8 k9=9 k10=10 # ten pairs\n");
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_EQ(
      ConfigFileRead("TEN.CFG", CollectPair, &pairs, problem), kConfigFileOk)
      << problem;
  ASSERT_EQ(pairs.size(), 10u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("k1"), std::string("1")));
  EXPECT_EQ(pairs[8], std::make_pair(std::string("k9"), std::string("9")));
  EXPECT_EQ(pairs[9], std::make_pair(std::string("k10"), std::string("10")));

  const ConfigFileSetting setting = {"k10", "99"};
  ASSERT_TRUE(ConfigFileUpdate("TEN.CFG", &setting, 1, problem)) << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile("TEN.CFG"),
      "k1=1 k2=2 k3=3 k4=4 k5=5 k6=6 k7=7 k8=8 k9=9 k10=99 # ten pairs\n");
}

TEST_F(ConfigFileTest, HandlesQuotedEscapesHashEmptyAndEqualsInValues) {
  fatfs_test::WriteFile(
      "VALS.CFG",
      "note = \"a # \\\"b\\\" \\\\c \\x21\" # trailing\n"
      "empty=\n"
      "empty_comment = # note\n"
      "expr = a=b\n");
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_EQ(
      ConfigFileRead("VALS.CFG", CollectPair, &pairs, problem), kConfigFileOk)
      << problem;
  ASSERT_EQ(pairs.size(), 4u);
  EXPECT_EQ(
      pairs[0],
      std::make_pair(std::string("note"), std::string("a # \"b\" \\c !")));
  EXPECT_EQ(pairs[1], std::make_pair(std::string("empty"), std::string("")));
  EXPECT_EQ(
      pairs[2], std::make_pair(std::string("empty_comment"), std::string("")));
  EXPECT_EQ(pairs[3], std::make_pair(std::string("expr"), std::string("a=b")));

  const ConfigFileSetting settings[] = {
      {"note", "plain"},
      {"empty_comment", "filled"},
      {"expr", "c=d"},
  };
  ASSERT_TRUE(ConfigFileUpdate("VALS.CFG", settings, 3, problem)) << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile("VALS.CFG"),
      "note=plain # trailing\n"
      "empty=\n"
      "empty_comment=filled # note\n"
      "expr=\"c=d\"\n");
}

TEST_F(ConfigFileTest, EmptyValueBeforeAnotherPairDoesNotEatNextPair) {
  fatfs_test::WriteFile("EMPTY.CFG", "a= b=c\n");
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_EQ(
      ConfigFileRead("EMPTY.CFG", CollectPair, &pairs, problem), kConfigFileOk)
      << problem;
  ASSERT_EQ(pairs.size(), 2u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("a"), std::string("")));
  EXPECT_EQ(pairs[1], std::make_pair(std::string("b"), std::string("c")));

  const ConfigFileSetting setting = {"a", "z"};
  ASSERT_TRUE(ConfigFileUpdate("EMPTY.CFG", &setting, 1, problem)) << problem;
  EXPECT_EQ(fatfs_test::ReadFile("EMPTY.CFG"), "a=z b=c\n");

  // Asymmetric space only after '=' (`font= ymini`) is not guessed as
  // `font=ymini`.
  fatfs_test::WriteFile("ASYM.CFG", "font= ymini\n");
  pairs.clear();
  EXPECT_EQ(
      ConfigFileRead("ASYM.CFG", CollectPair, &pairs, problem),
      kConfigFileProblem);
  EXPECT_STREQ(problem, "line 1 is not key=value pairs");
}

TEST_F(ConfigFileTest, SkipsBadQuotesAndPreservesMalformedLinesOnUpdate) {
  fatfs_test::WriteFile(
      "BADQ.CFG",
      "note=\"unterminated\n"
      "bad_esc=\"\\q\"\n"
      "font=ymini\n");
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  EXPECT_EQ(
      ConfigFileRead("BADQ.CFG", CollectPair, &pairs, problem),
      kConfigFileProblem);
  EXPECT_STREQ(problem, "line 1 is not key=value pairs");
  ASSERT_EQ(pairs.size(), 1u);
  EXPECT_EQ(
      pairs[0], std::make_pair(std::string("font"), std::string("ymini")));

  const ConfigFileSetting setting = {"font", "atari800"};
  ASSERT_TRUE(ConfigFileUpdate("BADQ.CFG", &setting, 1, problem)) << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile("BADQ.CFG"),
      "note=\"unterminated\n"
      "bad_esc=\"\\q\"\n"
      "font=atari800\n");
}

TEST_F(ConfigFileTest, UpdatePreservesCommentsFormattingAndCrlf) {
  fatfs_test::WriteFile(
      "CRLF.CFG",
      "# Card settings\r\n"
      "boot_default=OLD  boot_delay=5\r\n"
      "remove_me=yes\r\n"
      "keep=1\r\n");
  const ConfigFileSetting settings[] = {
      {"boot_default", "DOS330"},
      {"remove_me", nullptr},
      {"font", "ymini"},
      {"note", "with space"},
  };
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_TRUE(ConfigFileUpdate("CRLF.CFG", settings, 4, problem)) << problem;
  EXPECT_EQ(
      fatfs_test::ReadFile("CRLF.CFG"),
      "# Card settings\r\n"
      "boot_default=DOS330  boot_delay=5\r\n"
      "keep=1\r\n"
      "font=ymini\r\n"
      "note=\"with space\"\r\n");
}

TEST_F(ConfigFileTest, UpdateHandlesEmptyInputAndLimits) {
  const ConfigFileSetting settings[] = {
      {"memory_kb", "640"},
      {"ignored_remove", nullptr},
  };
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_TRUE(ConfigFileUpdate("NEW.CFG", settings, 2, problem)) << problem;
  EXPECT_EQ(fatfs_test::ReadFile("NEW.CFG"), "memory_kb=640\n");

  // Output exceeding kConfigFileMaxBytes triggers an error and leaves the old
  // file intact.
  std::string near_limit(kConfigFileMaxBytes - 4, '#');
  near_limit += "\n";
  fatfs_test::WriteFile("FULL.CFG", near_limit);
  EXPECT_FALSE(ConfigFileUpdate("FULL.CFG", settings, 1, problem));
  EXPECT_STREQ(problem, "would be longer than 2048 bytes");
  EXPECT_EQ(fatfs_test::ReadFile("FULL.CFG"), near_limit);
  EXPECT_FALSE(FSExists("FULL.NEW"));

  // Too many settings triggers an error.
  ConfigFileSetting too_many[kConfigFileMaxSettings + 1] = {};
  EXPECT_FALSE(ConfigFileUpdate(
      "NEW.CFG", too_many, kConfigFileMaxSettings + 1, problem));
  EXPECT_STREQ(problem, "too many settings at once");
}

TEST_F(ConfigFileTest, UpdateTempPathHandlesNoExtensionAndFolderDot) {
  const ConfigFileSetting setting = {"k", "1"};
  char problem[kConfigFileProblemLength + 1] = {};

  // Path with no extension.
  ASSERT_TRUE(ConfigFileUpdate("CONFIG", &setting, 1, problem)) << problem;
  EXPECT_EQ(fatfs_test::ReadFile("CONFIG"), "k=1\n");
  EXPECT_FALSE(FSExists("CONFIG.NEW"));

  // Path inside a folder with a dot in its name.
  ASSERT_EQ(f_mkdir("DIR.V1"), FR_OK);
  ASSERT_TRUE(ConfigFileUpdate("DIR.V1/CONFIG", &setting, 1, problem))
      << problem;
  EXPECT_EQ(fatfs_test::ReadFile("DIR.V1/CONFIG"), "k=1\n");
  EXPECT_FALSE(FSExists("DIR.V1/CONFIG.NEW"));
  EXPECT_FALSE(FSExists("DIR.NEW"));

  // Path inside a subfolder with an extension.
  ASSERT_EQ(f_mkdir("YAX86"), FR_OK);
  ASSERT_TRUE(ConfigFileUpdate("YAX86/YAX86.CFG", &setting, 1, problem))
      << problem;
  EXPECT_EQ(fatfs_test::ReadFile("YAX86/YAX86.CFG"), "k=1\n");
  EXPECT_FALSE(FSExists("YAX86/YAX86.NEW"));

  // Overlong path fails before touching the disk.
  std::string too_long(kFSMaxPath, 'a');
  EXPECT_FALSE(ConfigFileUpdate(too_long.c_str(), &setting, 1, problem));
  EXPECT_STREQ(problem, "path too long");
}

TEST_F(ConfigFileTest, MissingCreateUpdateAndReadBack) {
  char problem[kConfigFileProblemLength + 1] = {};
  PairList pairs;

  EXPECT_EQ(
      ConfigFileRead("YAX86.CFG", CollectPair, &pairs, problem),
      kConfigFileMissing);
  EXPECT_STREQ(problem, "no such file");

  const ConfigFileSetting initial[] = {
      {"boot_default", "DOS330"},
      {"boot_delay", "5"},
  };
  ASSERT_TRUE(ConfigFileUpdate("YAX86.CFG", initial, 2, problem)) << problem;
  // Atomic replacement leaves no stray .new file.
  EXPECT_TRUE(FSExists("YAX86.CFG"));
  EXPECT_FALSE(FSExists("YAX86.NEW"));

  // Update one key, remove another, add a third.
  const ConfigFileSetting update[] = {
      {"boot_default", "BENCH"},
      {"boot_delay", nullptr},
      {"font", "ymini"},
  };
  ASSERT_TRUE(ConfigFileUpdate("YAX86.CFG", update, 3, problem)) << problem;
  EXPECT_FALSE(FSExists("YAX86.NEW"));

  pairs.clear();
  EXPECT_EQ(
      ConfigFileRead("YAX86.CFG", CollectPair, &pairs, problem), kConfigFileOk);
  ASSERT_EQ(pairs.size(), 2u);
  EXPECT_EQ(
      pairs[0],
      std::make_pair(std::string("boot_default"), std::string("BENCH")));
  EXPECT_EQ(
      pairs[1], std::make_pair(std::string("font"), std::string("ymini")));
}

TEST_F(ConfigFileTest, RejectsOverlongFile) {
  fatfs_test::WriteFile("BIG.CFG", std::string(kConfigFileMaxBytes + 10, '#'));

  char problem[kConfigFileProblemLength + 1] = {};
  PairList pairs;
  EXPECT_EQ(
      ConfigFileRead("BIG.CFG", CollectPair, &pairs, problem),
      kConfigFileProblem);
  EXPECT_STREQ(problem, "longer than 2048 bytes");
}

}  // namespace
