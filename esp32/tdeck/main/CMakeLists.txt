# The built-in floppy, compiled into flash by the ROM generator, as in
# esp32/bench.
set(floppy_image "${YAX86_ROOT}/resources/MS-DOS 3.30/DISK01.IMG")
set(floppy_data_prefix "${CMAKE_CURRENT_BINARY_DIR}/generated/dos_floppy_data")

# FatFs R0.16, unpacked from the repository's release archive with the shared
# configuration, matching pico/picocalc. Skipped during ESP-IDF's early
# requirement-collection pass, where FetchContent is not scriptable.
set(fatfs_srcs "")
set(fatfs_includes "")
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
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
    configure_file(
        "${YAX86_ROOT}/shared/fatfs/ffconf.h"
        "${fatfs_dir}/ffconf.h"
        COPYONLY
    )
    set(fatfs_srcs "${fatfs_dir}/ff.c")
    set(fatfs_includes "${fatfs_dir}")
endif()

idf_component_register(
    SRCS
        "battery.c"
        "console.c"
        "debug_command.c"
        "diskio.c"
        "display.c"
        "display_power.c"
        "emulator.c"
        "emulator_menu_screen.c"
        "keyboard.c"
        "keymap.c"
        "launcher.c"
        "lcd.c"
        "main.c"
        "sdcard.c"
        "settings.c"
        "settings_screen.c"
        "speaker.c"
        "status_bar.c"
        ${fatfs_srcs}
        "${YAX86_ROOT}/shared/boot/boot_watcher.c"
        "${YAX86_ROOT}/shared/config/config_file.c"
        "${YAX86_ROOT}/shared/config/config_file_fatfs.c"
        "${YAX86_ROOT}/shared/debug/debug_protocol.c"
        "${YAX86_ROOT}/shared/disk/disk_image_fatfs.c"
        "${YAX86_ROOT}/shared/disk/floppy_fatfs.c"
        "${YAX86_ROOT}/shared/disk/harddisk_fatfs.c"
        "${YAX86_ROOT}/shared/fonts/font_4x9.c"
        "${YAX86_ROOT}/shared/fs/file_list_fatfs.c"
        "${YAX86_ROOT}/shared/fs/fs_path.c"
        "${YAX86_ROOT}/shared/fs/fs_fatfs.c"
        "${YAX86_ROOT}/shared/pacing/pacer.c"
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
        "${floppy_data_prefix}.c"
        "${YAX86_CORE_ROOT}/core/yax86_core.c"
    INCLUDE_DIRS
        "."
        "${YAX86_CORE_ROOT}"
        "${YAX86_ROOT}"
        ${fatfs_includes}
        "${CMAKE_CURRENT_BINARY_DIR}"
    PRIV_REQUIRES
        esp_adc
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_i2s
        esp_driver_sdspi
        esp_driver_spi
        esp_driver_usb_serial_jtag
        esp_lcd
        esp_psram
        esp_timer
        freertos
        sdmmc
)

# ESP-IDF also reads this file in script mode, to collect requirements, where
# add_custom_command() and targets do not exist.
if(CMAKE_BUILD_EARLY_EXPANSION)
    return()
endif()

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

# Y_HOT in IRAM, as for esp32/bench: worth nothing there with the core alone,
# but here the display and keyboard share the caches.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -include "${YAX86_ROOT}/esp32/common/yax86_hot.h"
    -Wall -Wextra)
