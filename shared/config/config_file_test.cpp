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

TEST(ConfigFileTest, KeepsReadingPastMalformedLinesAndRejectedPairs) {
  char problem[kConfigFileProblemLength + 1] = {};

  std::string bad_syntax =
      "ok1=1\n"
      "not_a_pair\n"
      "ok2=2\n"
      "also_bad\n"
      "ok3=3\n";
  PairList pairs;
  EXPECT_FALSE(ConfigFileParse(&bad_syntax[0], CollectPair, &pairs, problem));
  EXPECT_STREQ(problem, "line 2 is not key=value pairs");
  ASSERT_EQ(pairs.size(), 3u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("ok1"), std::string("1")));
  EXPECT_EQ(pairs[1], std::make_pair(std::string("ok2"), std::string("2")));
  EXPECT_EQ(pairs[2], std::make_pair(std::string("ok3"), std::string("3")));

  pairs.clear();
  std::string rejected =
      "# comment\n"
      "ok1=1 bad=2 ok2=3\n"
      "bad=4 ok3=5\n";
  EXPECT_FALSE(ConfigFileParse(&rejected[0], RejectBadKey, &pairs, problem));
  EXPECT_STREQ(problem, "line 2: not allowed");
  ASSERT_EQ(pairs.size(), 3u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("ok1"), std::string("1")));
  EXPECT_EQ(pairs[1], std::make_pair(std::string("ok2"), std::string("3")));
  EXPECT_EQ(pairs[2], std::make_pair(std::string("ok3"), std::string("5")));
}

TEST(ConfigFileTest, ReaderAndUpdaterAgreeOnFormattingVariations) {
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

    // Reader parses font=ymini without error.
    std::string parse_in = tc.input;
    PairList pairs;
    char problem[kConfigFileProblemLength + 1] = {};
    EXPECT_TRUE(ConfigFileParse(&parse_in[0], CollectPair, &pairs, problem))
        << problem;
    ASSERT_EQ(pairs.size(), 1u);
    EXPECT_EQ(
        pairs[0], std::make_pair(std::string("font"), std::string("ymini")));

    // Updater updates in place without garbling or duplicating the key.
    char output[kConfigFileMaxBytes + 1] = {};
    uint16_t length = 0;
    ASSERT_TRUE(ConfigFileFormatUpdate(
        tc.input, &setting, 1, output, sizeof(output), &length, problem))
        << problem;
    EXPECT_EQ(length, std::strlen(output));
    EXPECT_STREQ(output, tc.expected_updated);

    // Updated output round-trips back through the reader as font=atari800.
    std::string roundtrip = output;
    pairs.clear();
    EXPECT_TRUE(ConfigFileParse(&roundtrip[0], CollectPair, &pairs, problem))
        << problem;
    ASSERT_EQ(pairs.size(), 1u);
    EXPECT_EQ(
        pairs[0], std::make_pair(std::string("font"), std::string("atari800")));
  }
}

TEST(ConfigFileTest, HandlesMoreThanEightPairsOnOneLine) {
  const char* input =
      "k1=1 k2=2 k3=3 k4=4 k5=5 k6=6 k7=7 k8=8 k9=9 k10=10 # ten pairs\n";
  std::string parse_in = input;
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_TRUE(ConfigFileParse(&parse_in[0], CollectPair, &pairs, problem))
      << problem;
  ASSERT_EQ(pairs.size(), 10u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("k1"), std::string("1")));
  EXPECT_EQ(pairs[8], std::make_pair(std::string("k9"), std::string("9")));
  EXPECT_EQ(pairs[9], std::make_pair(std::string("k10"), std::string("10")));

  const ConfigFileSetting setting = {"k10", "99"};
  char output[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      input, &setting, 1, output, sizeof(output), &length, problem))
      << problem;
  EXPECT_STREQ(
      output,
      "k1=1 k2=2 k3=3 k4=4 k5=5 k6=6 k7=7 k8=8 k9=9 k10=99 # ten pairs\n");
}

TEST(ConfigFileTest, HandlesQuotedEscapesHashEmptyAndEqualsInValues) {
  const char* input =
      "note = \"a # \\\"b\\\" \\\\c \\x21\" # trailing\n"
      "empty=\n"
      "empty_comment = # note\n"
      "expr = a=b\n";
  std::string parse_in = input;
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_TRUE(ConfigFileParse(&parse_in[0], CollectPair, &pairs, problem))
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
  char output[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      input, settings, 3, output, sizeof(output), &length, problem))
      << problem;
  EXPECT_STREQ(
      output,
      "note=plain # trailing\n"
      "empty=\n"
      "empty_comment=filled # note\n"
      "expr=\"c=d\"\n");
}

TEST(ConfigFileTest, EmptyValueBeforeAnotherPairDoesNotEatNextPair) {
  const char* input = "a= b=c\n";
  std::string parse_in = input;
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  ASSERT_TRUE(ConfigFileParse(&parse_in[0], CollectPair, &pairs, problem))
      << problem;
  ASSERT_EQ(pairs.size(), 2u);
  EXPECT_EQ(pairs[0], std::make_pair(std::string("a"), std::string("")));
  EXPECT_EQ(pairs[1], std::make_pair(std::string("b"), std::string("c")));

  const ConfigFileSetting setting = {"a", "z"};
  char output[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      input, &setting, 1, output, sizeof(output), &length, problem))
      << problem;
  EXPECT_STREQ(output, "a=z b=c\n");

  // Asymmetric space only after '=' (`font= ymini`) is not guessed as
  // `font=ymini`.
  std::string asymmetric = "font= ymini\n";
  pairs.clear();
  EXPECT_FALSE(ConfigFileParse(&asymmetric[0], CollectPair, &pairs, problem));
  EXPECT_STREQ(problem, "line 1 is not key=value pairs");
}

TEST(ConfigFileTest, SkipsBadQuotesAndPreservesMalformedLinesOnUpdate) {
  const char* input =
      "note=\"unterminated\n"
      "bad_esc=\"\\q\"\n"
      "font=ymini\n";
  std::string parse_in = input;
  PairList pairs;
  char problem[kConfigFileProblemLength + 1] = {};

  EXPECT_FALSE(ConfigFileParse(&parse_in[0], CollectPair, &pairs, problem));
  EXPECT_STREQ(problem, "line 1 is not key=value pairs");
  ASSERT_EQ(pairs.size(), 1u);
  EXPECT_EQ(
      pairs[0], std::make_pair(std::string("font"), std::string("ymini")));

  const ConfigFileSetting setting = {"font", "atari800"};
  char output[kConfigFileMaxBytes + 1] = {};
  uint16_t length = 0;
  ASSERT_TRUE(ConfigFileFormatUpdate(
      input, &setting, 1, output, sizeof(output), &length, problem))
      << problem;
  EXPECT_STREQ(
      output,
      "note=\"unterminated\n"
      "bad_esc=\"\\q\"\n"
      "font=atari800\n");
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
