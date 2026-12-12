#include "shared/fs/fs_path.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>

namespace {

TEST(FSPathTest, CopyAndCompareCaseInsensitive) {
  char buf[kFSMaxPath + 1];
  FSCopyPath("yax86/vm/DOS330", buf);
  EXPECT_STREQ(buf, "yax86/vm/DOS330");

  // Truncates at kFSMaxPath.
  std::string long_path(kFSMaxPath + 20, 'a');
  FSCopyPath(long_path.c_str(), buf);
  EXPECT_EQ(std::strlen(buf), static_cast<size_t>(kFSMaxPath));

  EXPECT_TRUE(FSIsSamePath("yax86/vm/DOS330", "YAX86/VM/dos330"));
  EXPECT_FALSE(FSIsSamePath("yax86/vm/DOS330", "yax86/vm/DOS331"));
  EXPECT_FALSE(FSIsSamePath("yax86/vm", "yax86/vm/DOS330"));

  EXPECT_TRUE(FSIsInFolder("yax86/vm/DOS330/hd1.img", "YAX86/VM/dos330"));
  EXPECT_FALSE(FSIsInFolder("yax86/vm/DOS330", "yax86/vm/DOS330"));
  EXPECT_FALSE(FSIsInFolder("yax86/vm/DOS3300/hd1.img", "yax86/vm/DOS330"));
}

TEST(FSPathTest, FolderOfAndJoin) {
  char out[kFSMaxPath + 1];

  FSFolderOf("yax86/vm/dos330/hd1.img", out);
  EXPECT_STREQ(out, "yax86/vm/dos330");

  FSFolderOf("disk.img", out);
  EXPECT_STREQ(out, "");

  EXPECT_TRUE(FSJoin("", "yax86", out));
  EXPECT_STREQ(out, "yax86");

  EXPECT_TRUE(FSJoin("yax86/vm", "DOS330", out));
  EXPECT_STREQ(out, "yax86/vm/DOS330");

  std::string too_long(kFSMaxPath, 'x');
  EXPECT_FALSE(FSJoin("a", too_long.c_str(), out));
}

TEST(FSPathTest, ResolvePath) {
  char resolved[kFSMaxPath + 1];

  EXPECT_TRUE(
      FSResolvePath("yax86/vm/dos330", "../../images/disk01.img", resolved));
  EXPECT_STREQ(resolved, "yax86/images/disk01.img");

  EXPECT_TRUE(FSResolvePath("yax86/vm/dos330", "hd1.img", resolved));
  EXPECT_STREQ(resolved, "yax86/vm/dos330/hd1.img");

  EXPECT_TRUE(FSResolvePath("yax86/vm/dos330", "/shared/tools.img", resolved));
  EXPECT_STREQ(resolved, "shared/tools.img");

  EXPECT_TRUE(FSResolvePath("yax86/vm", "./dos330//./hd1.img", resolved));
  EXPECT_STREQ(resolved, "yax86/vm/dos330/hd1.img");

  // Climbing above root fails.
  EXPECT_FALSE(FSResolvePath("yax86", "../../escape.img", resolved));
  EXPECT_FALSE(FSResolvePath("", "../escape.img", resolved));
}

TEST(FSPathTest, RelativePath) {
  char rel[kFSMaxPath + 2];

  // Shared ancestor under yax86 stays relative and keeps original case.
  EXPECT_TRUE(FSRelativePath(
      "yax86/vm/DOS330", "YAX86/IMAGES/MSDOS330/DISK01.IMG", rel));
  EXPECT_STREQ(rel, "../../IMAGES/MSDOS330/DISK01.IMG");

  // File directly inside the same folder keeps case.
  EXPECT_TRUE(
      FSRelativePath("yax86/vm/dos330", "yax86/vm/dos330/HD1.IMG", rel));
  EXPECT_STREQ(rel, "HD1.IMG");

  // No common ancestor -> leading slash from root, preserving case.
  EXPECT_TRUE(FSRelativePath("yax86/vm/dos330", "shared/TOOLS.IMG", rel));
  EXPECT_STREQ(rel, "/shared/TOOLS.IMG");

  // Round-trip through FSResolvePath recovers the exact path.
  char resolved[kFSMaxPath + 1];
  EXPECT_TRUE(FSResolvePath("yax86/vm/dos330", rel, resolved));
  EXPECT_STREQ(resolved, "shared/TOOLS.IMG");

  // Long mixed-case paths with spaces and special characters round-trip.
  const std::string long_name =
      "Prince of Persia (1990)(Broderbund Software)(Disk 1 of 2) #1 [a=b] " +
      std::string(150, 'x') + ".img";
  const std::string full_path = "yax86/Images/" + long_name;
  ASSERT_LE(full_path.size(), static_cast<size_t>(kFSMaxPath));
  ASSERT_TRUE(FSRelativePath("yax86/vm/DOS330", full_path.c_str(), rel));
  EXPECT_EQ(std::string(rel), "../../Images/" + long_name);
  ASSERT_TRUE(FSResolvePath("yax86/vm/DOS330", rel, resolved));
  EXPECT_EQ(std::string(resolved), full_path);
}

TEST(FSPathTest, ShortenNamePreservesCaseAndEnds) {
  char out[64];

  FSShortenName("Prince of Persia.img", out, 34);
  EXPECT_STREQ(out, "Prince of Persia.img");

  FSShortenName("verylongfilename.img", out, 12);
  EXPECT_STREQ(out, "veryl~me.img");

  const char* disk1 =
      "Prince of Persia (1990)(Broderbund Software)(Disk 1 of 2).img";
  const char* disk2 =
      "Prince of Persia (1990)(Broderbund Software)(Disk 2 of 2).img";
  char s1[26];
  char s2[26];
  FSShortenName(disk1, s1, 25);
  FSShortenName(disk2, s2, 25);
  EXPECT_EQ(std::strlen(s1), 25u);
  EXPECT_EQ(std::strlen(s2), 25u);
  EXPECT_NE(std::string(s1), std::string(s2));
  EXPECT_NE(std::string(s1).find("1 of 2).img"), std::string::npos);
  EXPECT_NE(std::string(s2).find("2 of 2).img"), std::string::npos);

  FSShortenName("abcdef", out, 1);
  EXPECT_STREQ(out, "~");
  FSShortenName("abcdef", out, 0);
  EXPECT_STREQ(out, "");
}

TEST(FSPathTest, FolderNameCharactersAndDeviceNames) {
  EXPECT_TRUE(FSIsFolderNameCharacter('A'));
  EXPECT_TRUE(FSIsFolderNameCharacter('z'));
  EXPECT_TRUE(FSIsFolderNameCharacter('0'));
  EXPECT_TRUE(FSIsFolderNameCharacter('-'));
  EXPECT_TRUE(FSIsFolderNameCharacter('_'));
  EXPECT_FALSE(FSIsFolderNameCharacter(' '));
  EXPECT_FALSE(FSIsFolderNameCharacter('.'));
  EXPECT_FALSE(FSIsFolderNameCharacter('/'));

  EXPECT_TRUE(FSIsDeviceName("CON"));
  EXPECT_TRUE(FSIsDeviceName("con"));
  EXPECT_TRUE(FSIsDeviceName("nul"));
  EXPECT_TRUE(FSIsDeviceName("Com1"));
  EXPECT_TRUE(FSIsDeviceName("LPT9"));
  EXPECT_FALSE(FSIsDeviceName("DOS330"));
  EXPECT_FALSE(FSIsDeviceName("COM0"));
  EXPECT_FALSE(FSIsDeviceName("CON1"));
}

}  // namespace
