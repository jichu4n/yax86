enable_testing()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# FatFs R0.16, unpacked as released for native tests.
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
FetchContent_Declare(
  fatfs
  URL "${CMAKE_SOURCE_DIR}/resources/FatFs/ff16.zip"
  URL_HASH SHA256=99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e
)
FetchContent_MakeAvailable(fatfs)
set(fatfs_dir "${fatfs_SOURCE_DIR}/source")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/fatfs/ffconf.h"
  "${fatfs_dir}/ffconf.h"
  COPYONLY
)

add_library(yax86_shared_fatfs STATIC
  "${fatfs_dir}/ff.c"
)
target_include_directories(yax86_shared_fatfs SYSTEM PUBLIC "${fatfs_dir}")
# Third-party FatFs code is compiled as released without turning its warnings
# into errors under Debug's -Werror.
target_compile_options(yax86_shared_fatfs PRIVATE -w)

# Cross-platform C components built natively for unit tests.
# Expose POSIX.1-2008 libc functions (such as strcasecmp/strncasecmp in
# <strings.h>, which both Pico SDK and ESP-IDF newlib provide) under -std=c99.
add_compile_definitions(_POSIX_C_SOURCE=200809L)

add_library(yax86_shared_boot STATIC
  boot/boot_watcher.c
)
target_include_directories(yax86_shared_boot PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_boot PUBLIC yax86_core)

add_library(yax86_shared_config STATIC
  config/config_file.c
)
target_include_directories(yax86_shared_config PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_config PUBLIC yax86_core yax86_shared_fs)

add_library(yax86_shared_config_fatfs STATIC
  config/config_file_fatfs.c
)
target_include_directories(yax86_shared_config_fatfs PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_config_fatfs PUBLIC yax86_shared_config yax86_shared_fatfs)

add_library(yax86_shared_debug STATIC
  debug/debug_protocol.c
)
target_include_directories(yax86_shared_debug PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_debug PUBLIC yax86_core)

add_library(yax86_shared_disk STATIC
  disk/disk_image.c
  disk/floppy.c
  disk/harddisk.c
)
target_include_directories(yax86_shared_disk PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_disk PUBLIC yax86_core yax86_shared_fs yax86_shared_fatfs)

add_library(yax86_shared_fonts STATIC
  fonts/font_4x10.c
  fonts/font_4x9.c
)
target_include_directories(yax86_shared_fonts PUBLIC "${CMAKE_SOURCE_DIR}")

add_library(yax86_shared_fs STATIC
  fs/file_list.c
  fs/fs.c
  fs/fs_path.c
)
target_include_directories(yax86_shared_fs PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_fs PUBLIC yax86_shared_fatfs)

add_library(yax86_shared_pacing STATIC
  pacing/pacer.c
)
target_include_directories(yax86_shared_pacing PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_pacing PUBLIC yax86_core)

add_library(yax86_shared_settings STATIC
  settings/settings.c
)
target_include_directories(yax86_shared_settings PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_settings PUBLIC yax86_core yax86_shared_config yax86_shared_vm)

add_library(yax86_shared_settings_fatfs STATIC
  settings/settings_fatfs.c
)
target_include_directories(yax86_shared_settings_fatfs PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_settings_fatfs PUBLIC yax86_shared_settings yax86_shared_config_fatfs yax86_shared_fs yax86_shared_fatfs)

add_library(yax86_shared_ui STATIC
  ui/boot_delay_screen.c
  ui/box.c
  ui/browser_screen.c
  ui/display_timeout_screen.c
  ui/file_browser.c
  ui/floppy_drive_screen.c
  ui/launcher_menu_screen.c
  ui/list_box.c
  ui/question_screen.c
  ui/screen.c
  ui/status_screen.c
  ui/ui_hints.c
  ui/usb_storage_screen.c
  ui/vm_config_screen.c
  ui/vm_delete_screen.c
  ui/vm_drive_config_screen.c
  ui/vm_floppy_type_screen.c
  ui/vm_manager.c
  ui/vm_manager_screen.c
  ui/vm_memory_screen.c
  ui/vm_name_screen.c
  ui/vm_screen.c
  ui/vm_speed_screen.c
  ui/vm_video_adapter_screen.c
)
target_include_directories(yax86_shared_ui PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_ui PUBLIC yax86_shared_vm yax86_shared_fs yax86_shared_disk)

add_library(yax86_shared_vm STATIC
  vm/floppy_session.c
  vm/vm_config.c
  vm/vm_config_fatfs.c
  vm/vm_list.c
  vm/vm_ops.c
)
target_include_directories(yax86_shared_vm PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_vm PUBLIC yax86_core yax86_shared_config yax86_shared_config_fatfs yax86_shared_disk yax86_shared_fs yax86_shared_fatfs)

include(GoogleTest)

add_executable(boot_watcher_tests boot/boot_watcher_test.cpp)
target_link_libraries(boot_watcher_tests PRIVATE yax86_shared_boot gtest_main)
gtest_discover_tests(boot_watcher_tests)

add_executable(config_file_tests config/config_file_test.cpp)
target_link_libraries(config_file_tests PRIVATE yax86_shared_config gtest_main)
gtest_discover_tests(config_file_tests)

add_executable(config_file_fatfs_tests
  config/config_file_fatfs_test.cpp
  fs/fatfs_test_disk.cpp
)
target_link_libraries(config_file_fatfs_tests PRIVATE yax86_shared_config_fatfs yax86_shared_fs gtest_main)
gtest_discover_tests(config_file_fatfs_tests)

add_executable(debug_protocol_tests debug/debug_protocol_test.cpp)
target_link_libraries(debug_protocol_tests PRIVATE yax86_shared_debug gtest_main)
gtest_discover_tests(debug_protocol_tests)

add_executable(fonts_tests fonts/fonts_test.cpp)
target_link_libraries(fonts_tests PRIVATE yax86_shared_fonts gtest_main)
gtest_discover_tests(fonts_tests)

add_executable(fs_path_tests fs/fs_path_test.cpp)
target_link_libraries(fs_path_tests PRIVATE yax86_shared_fs gtest_main)
gtest_discover_tests(fs_path_tests)

add_executable(fs_tests
  fs/file_list_test.cpp
  fs/fs_test.cpp
  fs/fatfs_test_disk.cpp
)
target_link_libraries(fs_tests PRIVATE yax86_shared_fs gtest_main)
gtest_discover_tests(fs_tests)

add_executable(pacer_tests pacing/pacer_test.cpp)
target_link_libraries(pacer_tests PRIVATE yax86_shared_pacing gtest_main)
gtest_discover_tests(pacer_tests)

add_executable(settings_tests settings/settings_test.cpp)
target_link_libraries(settings_tests PRIVATE yax86_shared_settings gtest_main)
gtest_discover_tests(settings_tests)

add_executable(settings_fatfs_tests
  settings/settings_fatfs_test.cpp
  fs/fatfs_test_disk.cpp
)
target_link_libraries(settings_fatfs_tests PRIVATE yax86_shared_settings_fatfs gtest_main)
gtest_discover_tests(settings_fatfs_tests)

add_executable(ui_tests
  ui/ui_test.cpp
  ui/file_browser_test.cpp
  ui/usb_storage_screen_test.cpp
  ui/vm_manager_test.cpp
  fs/fatfs_test_disk.cpp
)
target_link_libraries(ui_tests PRIVATE yax86_shared_ui gtest_main)
gtest_discover_tests(ui_tests)

add_executable(disk_tests
  disk/disk_test.cpp
  fs/fatfs_test_disk.cpp
)
target_link_libraries(disk_tests PRIVATE yax86_shared_disk gtest_main)
gtest_discover_tests(disk_tests)

add_executable(vm_config_tests vm/vm_config_test.cpp)
target_link_libraries(vm_config_tests PRIVATE yax86_shared_vm gtest_main)
gtest_discover_tests(vm_config_tests)

add_executable(vm_tests
  vm/vm_test.cpp
  fs/fatfs_test_disk.cpp
)
target_link_libraries(vm_tests PRIVATE yax86_shared_vm gtest_main)
gtest_discover_tests(vm_tests)
