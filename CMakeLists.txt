cmake_minimum_required(VERSION 3.25)
project(bt_runtime LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Writes compile_commands.json into the build folder; VS Code reads it for code completion.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# Third-party code: bencode (+ fmt, gsl-lite, expected-lite) downloaded at configure
# time; OpenSSL and libcurl found on the system.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/dependencies.cmake)

add_compile_options(-Wall -Wextra -Wpedantic)

# Debug builds run under AddressSanitizer + UBSan: coroutine lifetime bugs
# show up as use-after-free and are caught on the spot.
set(SANITIZE_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)
add_compile_options("$<$<CONFIG:Debug>:${SANITIZE_FLAGS}>")
add_link_options("$<$<CONFIG:Debug>:${SANITIZE_FLAGS}>")

find_package(Threads REQUIRED)

add_library(runtime STATIC
  net/socket.cpp
  net/udp_socket.cpp
  runtime/event_loop.cpp
  runtime/io.cpp
)
target_link_libraries(runtime PUBLIC Threads::Threads fmt::fmt)
target_include_directories(runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Jerome's part: bencoding/bdecoding, SHA-1, .torrent parsing, HTTP tracker announce.
# Headers sit next to their .cpp and are included from the repository root,
# e.g. #include "torrent/metainfo.hpp".
add_library(bt_enc STATIC
  bencoding/bencode_util.cpp
  torrent/sha1.cpp
  torrent/metainfo.cpp
  make_torrent/make_torrent.cpp
  tracker/tracker.cpp
  tracker/http_client.cpp
)
target_include_directories(bt_enc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bt_enc PUBLIC bencode::bencode OpenSSL::Crypto CURL::libcurl)

# Small programs for checking bt_core by hand.
add_executable(inspect_torrent inspect_torrent/inspect_torrent.cpp)
add_executable(make_torrent make_torrent/make_torrent_tool.cpp)
add_executable(tracker_announce tracker_announce/tracker_announce.cpp)
foreach(tool inspect_torrent make_torrent tracker_announce)
  target_link_libraries(${tool} PRIVATE bt_enc)
endforeach()


# The client minus main(). Jerome's files (torrent parsing, tracker, SHA-1)
# go here too once they exist; until then programs linking this fail with
# undefined bt::announce and bt::sha1_of.
add_library(session STATIC
  session/session.cpp
  session/wire.cpp
  piece_picker/piece_picker.cpp
  storage/storage.cpp
  tracker/udp_tracker.cpp  # needs the runtime, so it lives here rather than in bt_enc
)
target_link_libraries(session PUBLIC runtime bt_enc)

# The bt program. Built once cli/main.cpp exists, so the rest of the
# project still builds before it does.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/cli/main.cpp)
  add_executable(bt
    cli/main.cpp
    cli/cli.cpp
  )
  target_link_libraries(bt PRIVATE session)
else()
  message(STATUS "Skipping bt: cli/main.cpp does not exist yet")
endif()

enable_testing()

function(add_step_test name)
  # Tests are registered before they are written; skip any whose file
  # does not exist yet instead of failing to configure.
  if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/${name}.cpp)
    message(STATUS "Skipping ${name}: tests/${name}.cpp does not exist yet")
    return()
  endif()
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
add_step_test(step3_event_loop)
add_step_test(step4_io)

# GCC only turns symmetric transfer into a tail call when sibling-call
# optimisation is on, and never under AddressSanitizer, so the deep-chain
# test would overflow for reasons unrelated to task<T>. Build that one test
# optimised with UBSan only on GCC. Clang (incl. Apple Clang) guarantees the
# tail call and keeps the normal ASan build.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND TARGET step2_task_deep)
  set_property(TARGET step2_task_deep PROPERTY COMPILE_OPTIONS
    -Wall -Wextra -Wpedantic -O2 -fsanitize=undefined -fno-omit-frame-pointer)
  set_property(TARGET step2_task_deep PROPERTY LINK_OPTIONS -fsanitize=undefined)
endif()