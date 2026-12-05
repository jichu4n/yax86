#include "shared/config/config_file.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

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
  (void)value;
  (void)context;
  if (std::strcmp(key, "bad") == 0) {
    std::snprintf(problem, kConfigFileProblemLength + 1, "not allowed");
    return false;
  }
  return true;
}

TEST(ConfigFileTest, ParsesCommentsMultiPairQuotedAndCrlf) {
  std::string text =
      "# header comment\r\n"
      "boot_default=DOS330 boot_delay=5\r\n"
      "\n"
      "note=\"hello world\"\n";
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  EXPECT_TRUE(ConfigFileParse(&text[0], CollectPair, &pairs, problem));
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

TEST(ConfigFileTest, ReportsLineNumberOnMalformedAndRejectedPair) {
  char problem[kConfigFileProblemLength + 1] = {};

  std::string bad_syntax = "ok=1\nnot_a_pair\n";
  PairList pairs;
  EXPECT_FALSE(ConfigFileParse(&bad_syntax[0], CollectPair, &pairs, problem));
  EXPECT_STREQ(problem, "line 2 is not key=value pairs");

  std::string rejected = "# comment\nok=1\nbad=2\n";
  EXPECT_FALSE(ConfigFileParse(&rejected[0], RejectBadKey, nullptr, problem));
  EXPECT_STREQ(problem, "line 3: not allowed");
}

TEST(ConfigFileTest, FormatUpdatePreservesCommentsFormattingAndCrlf) {
  const char* input =
      "# Card settings\r\n"
      "boot_default=OLD  boot_delay=5\r\n"
      "remove_me=yes\r\n"
      "keep=1\r\n";
  const ConfigFileSetting settings[] = {
      {"boot_default", "DOS330"},
      {"remove_me", nullptr},
      {"font", "ymini"},
      {"note", "with space"},
  };
  char output[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_TRUE(ConfigFileFormatUpdate(
      input, settings, 4, output, sizeof(output), &length, problem));
  EXPECT_EQ(length, std::strlen(output));
  EXPECT_STREQ(
      output,
      "# Card settings\r\n"
      "boot_default=DOS330  boot_delay=5\r\n"
      "keep=1\r\n"
      "font=ymini\r\n"
      "note=\"with space\"\r\n");
}

TEST(ConfigFileTest, FormatUpdateHandlesEmptyInputAndLimits) {
  const ConfigFileSetting settings[] = {
      {"memory_kb", "640"},
      {"ignored_remove", nullptr},
  };
  char output[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_TRUE(ConfigFileFormatUpdate(
      "", settings, 2, output, sizeof(output), &length, problem));
  EXPECT_STREQ(output, "memory_kb=640\n");

  // Output too small triggers an error.
  char tiny[8] = {};
  EXPECT_FALSE(ConfigFileFormatUpdate(
      "", settings, 1, tiny, sizeof(tiny), &length, problem));
  EXPECT_STREQ(problem, "would be longer than 7 bytes");

  // Too many settings triggers an error.
  ConfigFileSetting too_many[kConfigFileMaxSettings + 1] = {};
  EXPECT_FALSE(ConfigFileFormatUpdate(
      "", too_many, kConfigFileMaxSettings + 1, output, sizeof(output), &length,
      problem));
  EXPECT_STREQ(problem, "too many settings at once");
}

TEST(ConfigFileTest, NewPathReplacesExtensionOnlyAfterLastSlash) {
  char out[kFSMaxPath + 1];

  EXPECT_TRUE(ConfigFileNewPath("yax86/yax86.cfg", out));
  EXPECT_STREQ(out, "yax86/yax86.new");

  EXPECT_TRUE(ConfigFileNewPath("dir.v1/config", out));
  EXPECT_STREQ(out, "dir.v1/config.new");

  EXPECT_TRUE(ConfigFileNewPath("vm.cfg", out));
  EXPECT_STREQ(out, "vm.new");

  std::string too_long(kFSMaxPath, 'a');
  EXPECT_FALSE(ConfigFileNewPath(too_long.c_str(), out));
}

}  // namespace
