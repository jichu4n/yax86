cmake_minimum_required(VERSION 3.22)

# The yax86 runtime for the LilyGO T-Deck Plus: see esp32/tdeck/AGENTS.md.
# Standalone, as esp32/bench is, since ESP-IDF owns the toolchain from before
# project().

set(YAX86_ESP32_OPT "O3" CACHE STRING "Optimization level: O2 or O3")
if(NOT YAX86_ESP32_OPT MATCHES "^O(2|3)$")
    message(FATAL_ERROR
        "YAX86_ESP32_OPT must be O2 or O3, not '${YAX86_ESP32_OPT}'")
endif()

get_filename_component(YAX86_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(YAX86_CORE_ROOT "${YAX86_ROOT}" CACHE PATH
    "Repository root whose core/ is compiled into the firmware")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)
project(yax86_tdeck C)

# After project(), so it lands after the -O2 CONFIG_COMPILER_OPTIMIZATION_PERF
# gives every component - see esp32/bench/AGENTS.md.
idf_build_set_property(COMPILE_OPTIONS "-${YAX86_ESP32_OPT}" APPEND)
