cmake_minimum_required(VERSION 3.21)
project(junction-fix CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "ViceHook plugins are x64 only")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")  # no VC++ redist needed

# The SDK folder of a ViceHook release zip. Point this at a newer one to build against it.
set(VICEHOOK_SDK "${CMAKE_SOURCE_DIR}/SDK" CACHE PATH "ViceHook SDK folder (inc/ and lib/)")

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(PENGVIN_SDK "" CACHE PATH "PengVIn crates/pengvin-mod directory")
  if(NOT EXISTS "${PENGVIN_SDK}/include/pengvin_mod.h")
    message(FATAL_ERROR "Set PENGVIN_SDK to the PengVIn crates/pengvin-mod directory")
  endif()

  # Use the typed native wrappers with our own main.h instead of the Windows loader.
  set(headers "${CMAKE_CURRENT_BINARY_DIR}/native-headers")
  foreach(header types.h nativecaller.h natives.h)
    configure_file("${VICEHOOK_SDK}/inc/${header}" "${headers}/${header}" COPYONLY)
  endforeach()

  add_library(junction-fix SHARED src/pengvin/plugin.cpp src/mod.cpp
    src/core/junction.cpp src/core/fix.cpp src/core/menu.cpp src/vicehook/game.cpp)
  target_include_directories(junction-fix PRIVATE src src/pengvin "${PENGVIN_SDK}/include")
  target_include_directories(junction-fix SYSTEM PRIVATE "${headers}")
  target_compile_definitions(junction-fix PRIVATE JUNCTION_PENGVIN)
  target_compile_options(junction-fix PRIVATE -Wall -Wextra
    $<$<CXX_COMPILER_ID:GNU>:-fno-gnu-unique>)
  target_link_options(junction-fix PRIVATE -Wl,-z,defs)
  set_target_properties(junction-fix PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/junction-fix")
  configure_file(src/pengvin/mod.toml junction-fix/mod.toml COPYONLY)

  include(CTest)
  if(BUILD_TESTING)
    add_executable(pengvin-test tests/pengvin_test.cpp)
    target_compile_options(pengvin-test PRIVATE -UNDEBUG)
    target_include_directories(pengvin-test PRIVATE "${PENGVIN_SDK}/include")
    target_link_libraries(pengvin-test PRIVATE junction-fix)
    add_test(NAME pengvin COMMAND pengvin-test)
  endif()
  return()
endif()

add_library(junction-fix SHARED
  src/plugin.cpp src/mod.cpp src/overlay.cpp src/core/junction.cpp src/core/fix.cpp src/core/menu.cpp src/vicehook/game.cpp)
set_target_properties(junction-fix PROPERTIES SUFFIX ".asi")
target_include_directories(junction-fix PRIVATE "${VICEHOOK_SDK}/inc" src)
target_link_libraries(junction-fix PRIVATE "${VICEHOOK_SDK}/lib/ViceHook.lib")
target_compile_definitions(junction-fix PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(junction-fix PRIVATE /W4 /WX /utf-8)
