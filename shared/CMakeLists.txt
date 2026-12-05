enable_testing()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Cross-platform C components built natively for unit tests.
add_library(yax86_shared_boot STATIC
  boot/boot_watcher.c
)
target_include_directories(yax86_shared_boot PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_boot PUBLIC yax86_core)

add_library(yax86_shared_debug STATIC
  debug/debug_protocol.c
)
target_include_directories(yax86_shared_debug PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_debug PUBLIC yax86_core)

add_library(yax86_shared_fonts STATIC
  fonts/font_4x10.c
  fonts/font_4x9.c
)
target_include_directories(yax86_shared_fonts PUBLIC "${CMAKE_SOURCE_DIR}")

add_library(yax86_shared_pacing STATIC
  pacing/pacer.c
)
target_include_directories(yax86_shared_pacing PUBLIC "${CMAKE_SOURCE_DIR}")
target_link_libraries(yax86_shared_pacing PUBLIC yax86_core)

include(GoogleTest)

add_executable(boot_watcher_tests boot/boot_watcher_test.cpp)
target_link_libraries(boot_watcher_tests PRIVATE yax86_shared_boot gtest_main)
gtest_discover_tests(boot_watcher_tests)

add_executable(debug_protocol_tests debug/debug_protocol_test.cpp)
target_link_libraries(debug_protocol_tests PRIVATE yax86_shared_debug gtest_main)
gtest_discover_tests(debug_protocol_tests)

add_executable(fonts_tests fonts/fonts_test.cpp)
target_link_libraries(fonts_tests PRIVATE yax86_shared_fonts gtest_main)
gtest_discover_tests(fonts_tests)

add_executable(pacer_tests pacing/pacer_test.cpp)
target_link_libraries(pacer_tests PRIVATE yax86_shared_pacing gtest_main)
gtest_discover_tests(pacer_tests)
