#include "shared/ui/usb_storage_screen_fatfs.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "core/fdc.h"
#include "shared/fs/fatfs_test_disk.h"
#include "shared/ui/browser_screen_fatfs.h"
#include "shared/ui/ui_hints.h"

namespace {

std::string BoxText(const Box& box) {
  std::string out;
  for (uint8_t r = 0; r < box.rows; ++r) {
    out.append(reinterpret_cast<const char*>(box.text[r].chars), box.columns);
    out.push_back('\n');
  }
  return out;
}

bool AlwaysMounted(void) { return true; }

struct FakeUSBBackend {
  uint32_t card_blocks = 2048 * 1024;  // 1.0 GB
  bool should_fail_export = false;
  bool unmounted = false;
  bool exporting = false;
  DiskImage* exported_image = nullptr;
  USBStorageStats stats = {};
  std::string last_problem;
  std::vector<std::string> logs;
  uint64_t now_us = 1000000;
};

FakeUSBBackend* g_fake_usb = nullptr;

uint64_t FakeNowUs(void) { return g_fake_usb->now_us; }

void FakeUnmountCard(void* context) {
  auto* backend = static_cast<FakeUSBBackend*>(context);
  backend->unmounted = true;
}

uint32_t FakeCardNumBlocks(void* context) {
  return static_cast<FakeUSBBackend*>(context)->card_blocks;
}

bool FakeExportCard(void* context) {
  auto* backend = static_cast<FakeUSBBackend*>(context);
  if (backend->should_fail_export) {
    return false;
  }
  backend->exporting = true;
  backend->exported_image = nullptr;
  backend->stats.is_exporting = true;
  backend->stats.image_path = nullptr;
  return true;
}

bool FakeExportImage(DiskImage* image, void* context) {
  auto* backend = static_cast<FakeUSBBackend*>(context);
  if (backend->should_fail_export) {
    return false;
  }
  backend->exporting = true;
  backend->exported_image = image;
  backend->stats.is_exporting = true;
  backend->stats.image_path = image->path;
  return true;
}

void FakeStopExporting(void* context) {
  auto* backend = static_cast<FakeUSBBackend*>(context);
  backend->exporting = false;
  backend->exported_image = nullptr;
  backend->stats.is_exporting = false;
}

USBStorageStats FakeGetStats(void* context) {
  return static_cast<FakeUSBBackend*>(context)->stats;
}

void FakeSetProblem(const char* problem, void* context) {
  static_cast<FakeUSBBackend*>(context)->last_problem = problem;
}

void FakeWriteLog(
    void* context, YLogKind, const YLogModule*, YLogLevel, const char* line,
    size_t length) {
  static_cast<FakeUSBBackend*>(context)->logs.emplace_back(line, length);
}

class USBStorageScreenFatFsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fatfs_test::FormatFreshFat16Disk();
    ASSERT_EQ(f_mount(&volume_, "", 1), FR_OK);
    BrowserScreenSetStorage(&browser_, AlwaysMounted);
    g_fake_usb = &backend_;
    log_config_ = {};
    log_config_.write_line = FakeWriteLog;
    log_config_.context = &backend_;
    log_config_.enabled_modules = 0xFFFFFFFF;
    log_config_.min_level = Y_LOG_LEVEL_INFO;
    YLoggerInit(&logger_, &log_config_);
  }

  void TearDown() override {
    g_fake_usb = nullptr;
    f_mount(nullptr, "", 0);
  }

  USBStorageScreenConfig MakeConfig(bool* did_export) {
    return USBStorageScreenConfig{
        .state = &state_,
        .unmount_card = FakeUnmountCard,
        .card_num_blocks = FakeCardNumBlocks,
        .export_card = FakeExportCard,
        .export_image = FakeExportImage,
        .stop_exporting = FakeStopExporting,
        .get_stats = FakeGetStats,
        .now_us = FakeNowUs,
        .set_problem = FakeSetProblem,
        .logger = &logger_,
        .log_module = &kTestLogModule_,
        .context = &backend_,
        .did_export = did_export,
    };
  }

  void CreateZeroFile(const char* path, uint32_t size) {
    uint8_t scratch[512];
    FSTransfer transfer = {};
    transfer.buffer = scratch;
    transfer.buffer_size = sizeof(scratch);
    transfer.total = size;
    ASSERT_EQ(FSWriteZeros(path, size, &transfer), FR_OK);
  }

  static constexpr YLogModule kTestLogModule_ = {
      .id = Y_LOG_FIRST_HOST_MODULE_ID,
      .name = "test",
  };

  FATFS volume_{};
  FileBrowser browser_{};
  USBStorageScreenState state_{};
  FakeUSBBackend backend_{};
  YLoggerConfig log_config_{};
  YLogger logger_{};
};

TEST_F(
    USBStorageScreenFatFsTest, ExportsCardPromptsOnUnsafeDisconnectAndStops) {
  bool did_export = false;
  const USBStorageScreenConfig config = MakeConfig(&did_export);
  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, USBStorageScreenOpen(&config)));
  EXPECT_STREQ(ScreenStackPageName(&stack), "usb_storage");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintList));

  // Select "Entire SD card" (row 0).
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_TRUE(backend_.unmounted);
  EXPECT_TRUE(backend_.exporting);
  EXPECT_STREQ(ScreenStackPageName(&stack), "usb_storage_active");
  EXPECT_STREQ(ScreenStackHint(&stack), UIHintText(kUIHintDisconnect));

  // Host connects and mounts volume, transfers 40 blocks read and 10 written.
  backend_.stats.is_connected = true;
  backend_.stats.was_seen = true;
  backend_.stats.was_ejected = false;
  backend_.stats.num_blocks_read = 40;
  backend_.stats.num_blocks_written = 10;

  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  const std::string active_text = BoxText(box);
  EXPECT_NE(
      active_text.find("Exporting the SD card (1.0 GB)."), std::string::npos);
  EXPECT_NE(active_text.find("Mounted by the host."), std::string::npos);
  EXPECT_NE(active_text.find("Read 20 KB, written 5 KB"), std::string::npos);
  EXPECT_NE(active_text.find("Eject it on the host first."), std::string::npos);

  // Tick before 1 second does not dirty; tick at +1 second does.
  backend_.now_us += 500000;
  ASSERT_TRUE(ScreenStackTick(&stack));
  EXPECT_FALSE(ScreenStackDraw(&stack, &box));
  backend_.now_us += 500000;
  ASSERT_TRUE(ScreenStackTick(&stack));
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));

  // Pressing Enter while mounted opens the unsafe disconnect confirmation.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "usb_storage_disconnect");
  EXPECT_TRUE(backend_.exporting);

  // Cancel keeps exporting.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "usb_storage_active");
  EXPECT_TRUE(backend_.exporting);

  // Confirm "Disconnect anyway" stops exporting and closes USB storage.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyDown, .is_pressed = true}));
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(backend_.exporting);
  EXPECT_TRUE(did_export);
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
}

TEST_F(
    USBStorageScreenFatFsTest,
    ExportsDiskImageAndDisconnectsCleanlyWhenEjected) {
  ASSERT_EQ(f_mkdir("YAX86"), FR_OK);
  CreateZeroFile("YAX86/BOOT.IMG", YFDCFormatImageSizes[0]);

  bool did_export = false;
  const USBStorageScreenConfig config = MakeConfig(&did_export);
  ScreenStack stack = {};
  ASSERT_TRUE(ScreenStackShow(&stack, USBStorageScreenOpen(&config)));

  // Move to "Disk image" (row 1) and open the file browser.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyDown, .is_pressed = true}));
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "browse");

  // Select BOOT.IMG (after ".." at row 0).
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyDown, .is_pressed = true}));
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_STREQ(ScreenStackPageName(&stack), "usb_storage_active");
  EXPECT_FALSE(backend_.unmounted);
  ASSERT_NE(backend_.exported_image, nullptr);
  EXPECT_EQ(backend_.exported_image->status, kDiskImageOpen);

  backend_.stats.is_connected = true;
  backend_.stats.was_seen = true;
  backend_.stats.was_ejected = true;

  Box box = {};
  EXPECT_TRUE(ScreenStackDraw(&stack, &box));
  const std::string active_text = BoxText(box);
  EXPECT_NE(
      active_text.find("Exporting BOOT.IMG (360 KB)."), std::string::npos);
  EXPECT_NE(active_text.find("Ejected by the host."), std::string::npos);

  // Since host ejected, Enter disconnects immediately without confirmation.
  ASSERT_TRUE(ScreenStackHandleKey(
      &stack, UIKeyEvent{.key = kUIKeyEnter, .is_pressed = true}));
  EXPECT_FALSE(backend_.exporting);
  EXPECT_EQ(state_.image.status, kDiskImageEjected);
  EXPECT_TRUE(did_export);
  EXPECT_FALSE(ScreenStackIsOpen(&stack));
}

}  // namespace
