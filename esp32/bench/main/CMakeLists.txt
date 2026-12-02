# The boot floppy, compiled into flash as a C array by the generator the ROMs
# use, since this target has no file system to read it from. Generated into the
# build directory rather than committed, as in pico/bench.
set(floppy_image "${YAX86_ROOT}/resources/MS-DOS 3.30/DISK01.IMG")
set(floppy_data_prefix "${CMAKE_CURRENT_BINARY_DIR}/generated/dos_floppy_data")

idf_component_register(
    SRCS
        "main.c"
        "${floppy_data_prefix}.c"
        "${YAX86_CORE_ROOT}/core/yax86_core.c"
    INCLUDE_DIRS
        "."
        "${YAX86_CORE_ROOT}"
        # Where the generated boot floppy header lands.
        "${CMAKE_CURRENT_BINARY_DIR}"
    PRIV_REQUIRES
        esp_driver_usb_serial_jtag
        esp_psram
        esp_timer
        freertos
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
    COMMAND "${YAX86_ROOT}/core/tools/generate-rom-data-files.js"
        "${floppy_image}" "${floppy_data_prefix}" DOSFloppyData
    DEPENDS "${YAX86_ROOT}/core/tools/generate-rom-data-files.js"
        "${floppy_image}"
    COMMENT "Generating boot floppy data files"
    VERBATIM
)

if(YAX86_ESP32_GUEST_MEMORY STREQUAL "psram")
    set(guest_in_psram 1)
else()
    set(guest_in_psram 0)
endif()
if(YAX86_ESP32_HOT STREQUAL "iram")
    set(hot_in_iram 1)
else()
    set(hot_in_iram 0)
endif()

target_compile_definitions(${COMPONENT_LIB} PRIVATE
    YAX86_ESP32_OPT="-${YAX86_ESP32_OPT}"
    YAX86_ESP32_GUEST_IN_PSRAM=${guest_in_psram}
    YAX86_ESP32_HOT_IN_IRAM=${hot_in_iram}
)

# Place the emulator's per-instruction hot path. The core marks it with Y_HOT,
# which expands to nothing unless something defines it; this is where this
# target does, without the core knowing.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -include "${YAX86_ROOT}/esp32/common/yax86_hot.h"
    -Wall -Wextra)
