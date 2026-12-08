cmake_minimum_required(VERSION 3.17)

# The yax86 runtime for the ClockworkPi PicoCalc. Standalone rather than a
# subdirectory of the top level build, for the same reason as pico/bench: the
# Pico SDK has to own the toolchain from before project() onwards, and nothing
# else the top level builds cross-compiles.

get_filename_component(YAX86_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# Which board to build for: pico (RP2040) or pico2 (RP2350, Arm). Required so
# a build never targets the wrong board by default.
set(YAX86_PICO_BOARD "" CACHE STRING "Target board: pico or pico2")
set_property(CACHE YAX86_PICO_BOARD PROPERTY STRINGS pico pico2)

# Whether the guest's screen is drawn on the LCD. Off gives an image identical
# but for that, which is how what drawing costs is measured.
set(YAX86_PICOCALC_DRAW_SCREEN "1" CACHE STRING "Draw the guest's screen: 1 or 0")
if(NOT YAX86_PICOCALC_DRAW_SCREEN MATCHES "^[01]$")
    message(FATAL_ERROR
        "YAX86_PICOCALC_DRAW_SCREEN must be 1 or 0, not "
        "'${YAX86_PICOCALC_DRAW_SCREEN}'")
endif()

# =============================================================================
# Pico SDK
# =============================================================================
# The PicoCalc takes a Raspberry Pi Pico (RP2040) or a Pico 2 (RP2350) in the
# same socket. Both variables must be set before pico_sdk_import.cmake.
if(YAX86_PICO_BOARD STREQUAL "pico")
    set(pico_platform rp2040)
    set(pico_board pico)
elseif(YAX86_PICO_BOARD STREQUAL "pico2")
    set(pico_platform rp2350-arm-s)
    set(pico_board pico2)
elseif(YAX86_PICO_BOARD STREQUAL "")
    message(FATAL_ERROR
        "YAX86_PICO_BOARD must be set to pico or pico2")
else()
    message(FATAL_ERROR
        "YAX86_PICO_BOARD must be pico or pico2, not '${YAX86_PICO_BOARD}'")
endif()
if(DEFINED PICO_PLATFORM AND NOT PICO_PLATFORM STREQUAL pico_platform)
    message(FATAL_ERROR
        "Build directory was configured for PICO_PLATFORM='${PICO_PLATFORM}' "
        "and cannot be reconfigured for YAX86_PICO_BOARD='${YAX86_PICO_BOARD}'; "
        "use a separate build directory")
endif()
set(PICO_PLATFORM "${pico_platform}" CACHE STRING "Pico platform")
set(PICO_BOARD "${pico_board}" CACHE STRING "Board type")

include(pico_sdk_import.cmake)

project(yax86_picocalc C CXX ASM)

# The SDK's own sources need C11; core is C99, which is a subset of it.
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# -O3 for everything, SDK included: it is what pico/bench reports at and what
# the core's hot path is tuned for.
set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
set(CMAKE_ASM_FLAGS_RELEASE "")

# The whole 4KB scratch bank for the stack, as in pico/bench: -O3 inlines the
# CPU's instruction handlers into deep frames.
add_compile_definitions(PICO_STACK_SIZE=4096)

# On the RP2350, embed and run boot2 so QMI enters QSPI continuous read mode
# at the stock divider (2) rather than leaving the bootrom's fallback XIP
# timing in place. The flash divider for raised clocks is updated in SRAM in
# src/init.c right before clk_sys is raised, so 250MHz keeps full flash speed.
if(YAX86_PICO_BOARD STREQUAL "pico2")
    add_compile_definitions(PICO_EMBED_XIP_SETUP=1)
endif()


pico_sdk_init()

# =============================================================================
# Boot floppy image
# =============================================================================
# The MS-DOS 3.30 image pico/bench boots, compiled into flash as a C array for
# when there is no SD card. Generated into the build directory rather than
# committed: at 360KB it is a couple of megabytes of C source.
set(floppy_image "${YAX86_ROOT}/resources/MS-DOS 3.30/DISK01.IMG")
set(floppy_data_prefix "${CMAKE_CURRENT_BINARY_DIR}/generated/dos_floppy_data")
add_custom_command(
    OUTPUT "${floppy_data_prefix}.c" "${floppy_data_prefix}.h"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND "${YAX86_ROOT}/core/tools/generate-rom-data-files.ts"
        "${floppy_image}" "${floppy_data_prefix}" DOSFloppyData
    DEPENDS "${YAX86_ROOT}/core/tools/generate-rom-data-files.ts"
        "${floppy_image}"
    COMMENT "Generating boot floppy data files"
    VERBATIM
)

# =============================================================================
# FatFs
# =============================================================================
# ChaN's release, as downloaded from elm-chan.org, unpacked into the build
# directory. ff.h includes ffconf.h from its own directory before any include
# path, so ours is copied over the stock one; configure_file() also reruns the
# configure when ours changes.
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
FetchContent_Declare(
    fatfs
    URL "${YAX86_ROOT}/resources/FatFs/ff16.zip"
    URL_HASH SHA256=99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e
)
FetchContent_MakeAvailable(fatfs)
set(fatfs_dir "${fatfs_SOURCE_DIR}/source")
configure_file("${YAX86_ROOT}/shared/fatfs/ffconf.h" "${fatfs_dir}/ffconf.h" COPYONLY)

# =============================================================================
# Firmware
# =============================================================================
add_executable(yax86_picocalc
    src/main.c
    src/emulator.c
    src/stack_usage.c
    src/emulator_menu_screen.c
    src/init.c
    src/debug_command.c
    src/disk_image.c
    src/diskio.c
    src/display.c
    src/display_power.c
    src/system_clock_screen.c
    src/settings.c
    src/settings_screen.c
    src/vm_config.c
    src/vm_list.c
    src/floppy.c
    src/harddisk.c
    src/font_screen.c
    src/keymap.c
    src/launcher.c
    src/lcd.c
    ../common/pager.c
    ../common/psram.c
    src/runtime_log.c
    src/sdcard.c
    src/southbridge.c
    src/speaker.c
    src/status_bar.c
    src/emulator_status_bar.c
    src/emulator_session.c
    src/text.c
    src/typing.c
    src/launcher_status_bar.c
    src/usb_descriptors.c
    src/usb_storage.c
    "${YAX86_ROOT}/shared/boot/boot_watcher.c"
    "${YAX86_ROOT}/shared/config/config_file.c"
    "${YAX86_ROOT}/shared/config/config_file_fatfs.c"
    "${YAX86_ROOT}/shared/debug/debug_protocol.c"
    "${YAX86_ROOT}/shared/disk/disk_image_fatfs.c"
    "${YAX86_ROOT}/shared/disk/floppy_fatfs.c"
    "${YAX86_ROOT}/shared/disk/harddisk_fatfs.c"
    "${YAX86_ROOT}/shared/fonts/font_4x10.c"
    "${YAX86_ROOT}/shared/fs/file_list_fatfs.c"
    "${YAX86_ROOT}/shared/fs/fs_path.c"
    "${YAX86_ROOT}/shared/fs/fs_fatfs.c"
    "${YAX86_ROOT}/shared/pacing/pacer.c"
    "${YAX86_ROOT}/shared/settings/settings.c"
    "${YAX86_ROOT}/shared/settings/settings_fatfs.c"
    "${YAX86_ROOT}/shared/ui/boot_delay_screen.c"
    "${YAX86_ROOT}/shared/ui/box.c"
    "${YAX86_ROOT}/shared/ui/browser_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/display_timeout_screen.c"
    "${YAX86_ROOT}/shared/ui/file_browser_fatfs.c"
    "${YAX86_ROOT}/shared/ui/floppy_drive_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/launcher_menu_screen.c"
    "${YAX86_ROOT}/shared/ui/list_box.c"
    "${YAX86_ROOT}/shared/ui/question_screen.c"
    "${YAX86_ROOT}/shared/ui/screen.c"
    "${YAX86_ROOT}/shared/ui/status_screen.c"
    "${YAX86_ROOT}/shared/ui/ui_hints.c"
    "${YAX86_ROOT}/shared/ui/usb_storage_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_config_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_delete_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_drive_config_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_floppy_type_screen.c"
    "${YAX86_ROOT}/shared/ui/vm_manager_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_manager_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_memory_screen.c"
    "${YAX86_ROOT}/shared/ui/vm_name_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_screen_fatfs.c"
    "${YAX86_ROOT}/shared/ui/vm_speed_screen.c"
    "${YAX86_ROOT}/shared/ui/vm_video_adapter_screen.c"
    "${YAX86_ROOT}/shared/vm/floppy_session_fatfs.c"
    "${YAX86_ROOT}/shared/vm/vm_config.c"
    "${YAX86_ROOT}/shared/vm/vm_config_fatfs.c"
    "${YAX86_ROOT}/shared/vm/vm_list_fatfs.c"
    "${YAX86_ROOT}/shared/vm/vm_ops_fatfs.c"
    "${fatfs_dir}/ff.c"
    "${floppy_data_prefix}.c"
    "${YAX86_ROOT}/core/yax86_core.c"
)

target_include_directories(yax86_picocalc PRIVATE
    "${YAX86_ROOT}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/../common"
    "${CMAKE_CURRENT_SOURCE_DIR}/../common/boards/${YAX86_PICO_BOARD}"
    "${fatfs_dir}"
    # Where the generated boot floppy header lands.
    "${CMAKE_CURRENT_BINARY_DIR}"
)

target_compile_definitions(yax86_picocalc PRIVATE
    YAX86_PICOCALC_DRAW_SCREEN=${YAX86_PICOCALC_DRAW_SCREEN}
    # What pico_usb_reset gives a device it describes itself, and turns off for
    # one described by the application: picotool's reset interface, with the
    # Microsoft OS 2.0 descriptor Windows needs to use it without a driver, and
    # a reset into BOOTSEL when the serial port is opened at 1200 baud.
    PICO_ENABLE_USB_RESET_VIA_VENDOR_INTERFACE=1
    PICO_USB_RESET_SUPPORT_MS_OS_20_DESCRIPTOR=1
    PICO_USB_RESET_MS_OS_20_DESCRIPTOR_ITF=2
    PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=1
    # And what pico_stdio_usb does for a device it describes, and leaves to the
    # application otherwise: starting TinyUSB, and running its task from a low
    # priority interrupt. Without them the board never appears on USB at all.
    PICO_STDIO_USB_ENABLE_TINYUSB_INIT=1
    PICO_STDIO_USB_ENABLE_IRQ_BACKGROUND_TASK=1
)

# Place the emulator's hot path in SRAM, with the same header pico/bench
# uses, so that the benchmark measures the placement this ships with.
target_compile_options(yax86_picocalc PRIVATE
    -include "${CMAKE_CURRENT_SOURCE_DIR}/../common/yax86_hot.h")

target_compile_options(yax86_picocalc PRIVATE -Wall -Wextra)

target_link_libraries(yax86_picocalc PRIVATE
    pico_stdlib
    pico_multicore
    hardware_i2c
    hardware_pio
    hardware_pwm
    hardware_spi
    hardware_vreg
    hardware_watchdog
    pico_unique_id
    # Linked directly, rather than only through pico_stdio_usb, so that the
    # USB device is ours to describe - see src/usb_descriptors.c.
    tinyusb_device
)

target_link_options(yax86_picocalc PRIVATE -Wl,--print-memory-usage)

# Reports go out over USB CDC. GP0 and GP1, the UART's pins, are left alone.
pico_enable_stdio_usb(yax86_picocalc 1)
pico_enable_stdio_uart(yax86_picocalc 0)

# The LCD's serial interface - see src/lcd.c.
pico_generate_pio_header(yax86_picocalc "${CMAKE_CURRENT_SOURCE_DIR}/src/lcd.pio")
# The PSRAM's - see pico/common/psram.c.
pico_generate_pio_header(yax86_picocalc "${CMAKE_CURRENT_SOURCE_DIR}/../common/psram.pio")

pico_add_extra_outputs(yax86_picocalc)
