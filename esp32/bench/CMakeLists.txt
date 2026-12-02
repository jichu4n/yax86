cmake_minimum_required(VERSION 3.22)

# The ESP32-S3 benchmark harness: pico/bench's dos-boot workload on the LilyGO
# T-Deck Plus's ESP32-S3. Standalone for the same reason as pico/bench: the top
# level builds native code, and ESP-IDF has to own the toolchain from before
# project().

# =============================================================================
# Build options
# =============================================================================
# The optimization level the whole firmware - emulator, harness and ESP-IDF -
# is built at, so that what is measured is a whole image in the caches.
set(YAX86_ESP32_OPT "O3" CACHE STRING "Optimization level: O2 or O3")
set_property(CACHE YAX86_ESP32_OPT PROPERTY STRINGS O2 O3)
if(NOT YAX86_ESP32_OPT MATCHES "^O(2|3)$")
    message(FATAL_ERROR
        "YAX86_ESP32_OPT must be O2 or O3, not '${YAX86_ESP32_OPT}'")
endif()

# Where guest RAM lives: psram, 640KB directly in the octal PSRAM through the
# data cache; or sram, 128KB directly in internal SRAM, which boots exactly as
# a bare Pico does and so checks the build against a known invariant.
set(YAX86_ESP32_GUEST_MEMORY "psram" CACHE STRING "Guest RAM: psram or sram")
set_property(CACHE YAX86_ESP32_GUEST_MEMORY PROPERTY STRINGS psram sram)
if(NOT YAX86_ESP32_GUEST_MEMORY MATCHES "^(psram|sram)$")
    message(FATAL_ERROR "YAX86_ESP32_GUEST_MEMORY must be psram or sram, "
        "not '${YAX86_ESP32_GUEST_MEMORY}'")
endif()

# Where Y_HOT functions go: iram, or flash to leave the mark empty.
set(YAX86_ESP32_HOT "iram" CACHE STRING "Hot path: iram or flash")
set_property(CACHE YAX86_ESP32_HOT PROPERTY STRINGS iram flash)
if(NOT YAX86_ESP32_HOT MATCHES "^(iram|flash)$")
    message(FATAL_ERROR
        "YAX86_ESP32_HOT must be iram or flash, not '${YAX86_ESP32_HOT}'")
endif()

# Which checkout's core/ is compiled in, for A/B'ing two core revisions
# against the same harness.
get_filename_component(YAX86_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(YAX86_CORE_ROOT "${YAX86_ROOT}" CACHE PATH
    "Repository root whose core/ is compiled into the firmware")

# =============================================================================
# ESP-IDF
# =============================================================================
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Only what main needs, rather than every component ESP-IDF has.
set(COMPONENTS main)

project(yax86_esp32_bench C)

# After project(), so it is appended after the -O2 that
# CONFIG_COMPILER_OPTIMIZATION_PERF puts on every component, and the last level
# on the command line, this one, is what applies. Set before project(), it
# lands ahead of the -O2 and does nothing. Components read the property as a
# generator expression, so it still reaches all of them.
idf_build_set_property(COMPILE_OPTIONS "-${YAX86_ESP32_OPT}" APPEND)
