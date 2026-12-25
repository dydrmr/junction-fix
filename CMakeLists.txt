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

add_library(junction-fix SHARED
  src/plugin.cpp src/mod.cpp src/overlay.cpp src/core/junction.cpp src/core/fix.cpp src/core/menu.cpp src/core/probe.cpp src/vicehook/game.cpp)
set_target_properties(junction-fix PROPERTIES SUFFIX ".asi")
target_include_directories(junction-fix PRIVATE "${VICEHOOK_SDK}/inc" src)
target_link_libraries(junction-fix PRIVATE "${VICEHOOK_SDK}/lib/ViceHook.lib")
target_compile_definitions(junction-fix PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(junction-fix PRIVATE /W4 /WX /utf-8)
