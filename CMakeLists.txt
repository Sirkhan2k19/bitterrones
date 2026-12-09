cmake_minimum_required(VERSION 3.20)
project(bt_runtime LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)

# Debug builds run under AddressSanitizer + UBSan: coroutine lifetime bugs
# show up as use-after-free and are caught on the spot.
set(SANITIZE_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)
add_compile_options("$<$<CONFIG:Debug>:${SANITIZE_FLAGS}>")
add_link_options("$<$<CONFIG:Debug>:${SANITIZE_FLAGS}>")

add_library(runtime STATIC
  net/socket.cpp
)
target_include_directories(runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

enable_testing()

function(add_step_test name)
  add_executable(${name} tests/${name}.cpp)
  target_link_libraries(${name} PRIVATE runtime)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 30)
endfunction()

add_step_test(step0_smoke)
add_step_test(step1_socket)
add_step_test(step2_task)
add_step_test(step2_task_deep)

# GCC only turns symmetric transfer into a tail call when sibling-call
# optimisation is on, and never under AddressSanitizer, so the deep-chain
# test would overflow for reasons unrelated to task<T>. Build that one test
# optimised with UBSan only on GCC. Clang (incl. Apple Clang) guarantees the
# tail call and keeps the normal ASan build.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  set_property(TARGET step2_task_deep PROPERTY COMPILE_OPTIONS
    -Wall -Wextra -Wpedantic -O2 -fsanitize=undefined -fno-omit-frame-pointer)
  set_property(TARGET step2_task_deep PROPERTY LINK_OPTIONS -fsanitize=undefined)
endif()