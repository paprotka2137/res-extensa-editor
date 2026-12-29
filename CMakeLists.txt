cmake_minimum_required(VERSION 3.21)
project(res-extensa-editor VERSION 0.0.2 LANGUAGES CXX)
if(WIN32)
  enable_language(RC)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets WebSockets)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
pkg_check_modules(MAD REQUIRED IMPORTED_TARGET mad)
pkg_check_modules(VORBISFILE REQUIRED IMPORTED_TARGET vorbisfile vorbisenc vorbis ogg)

add_library(editor STATIC
  src/analysis.cpp src/audiofile.cpp src/canvas.cpp src/document.cpp
  src/mainwindow.cpp src/newsong.cpp src/o2dialog.cpp src/o2jam.cpp src/panels.cpp src/patch.cpp
  src/patterns.cpp src/player.cpp src/room.cpp
  src/simfile.cpp src/spectrogram.cpp src/style.cpp src/tempo.cpp src/together.cpp ui.qrc)
target_include_directories(editor PUBLIC src)
target_compile_options(editor PRIVATE -Wall -Wextra)
target_link_libraries(editor PUBLIC
  Qt6::Widgets Qt6::WebSockets PkgConfig::SDL3 PkgConfig::MAD PkgConfig::VORBISFILE)
target_compile_definitions(editor PUBLIC EDITOR_VERSION="${PROJECT_VERSION}")

add_executable(res-extensa-editor src/main.cpp icon.qrc)
if(WIN32)
  configure_file(windows/editor.rc.in editor.rc @ONLY)
  target_sources(res-extensa-editor PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/editor.rc)
  target_include_directories(res-extensa-editor PRIVATE windows) # the icon
  set_target_properties(res-extensa-editor PROPERTIES WIN32_EXECUTABLE ON)
endif()
target_link_libraries(res-extensa-editor PRIVATE editor)

option(EDITOR_TESTS "Build the tests" OFF)
if(EDITOR_TESTS)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  add_executable(tempo_bench tests/tempo_bench.cpp)
  add_executable(make_song tests/make_song.cpp)
  add_executable(roundtrip tests/roundtrip.cpp)
  add_executable(gui_test tests/gui_test.cpp)
  add_executable(new_test tests/new_test.cpp)
  add_executable(spec_test tests/spec_test.cpp)
  add_executable(o2_test tests/o2_test.cpp)
  add_executable(o2_gui_test tests/o2_gui_test.cpp)
  add_executable(patch_test tests/patch_test.cpp)
  add_executable(room_test tests/room_test.cpp)
  foreach(t tempo_bench make_song roundtrip gui_test new_test spec_test o2_test o2_gui_test patch_test room_test)
    target_link_libraries(${t} PRIVATE editor Qt6::Test)
  endforeach()
endif()
