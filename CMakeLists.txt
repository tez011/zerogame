cmake_minimum_required(VERSION 3.31)
cmake_policy(SET CMP0054 NEW)
project("zerogame")

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    message(STATUS "Setting build type to Release as none was specified.")
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the type of build." FORCE)
    # Set the possible values of build type for cmake-gui
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()
message("CMake build type: ${CMAKE_BUILD_TYPE}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)
include_directories(AFTER "${CMAKE_SOURCE_DIR}")

# ---- Global compiler options ----
if (NOT CMAKE_CROSSCOMPILING)
    add_compile_options("-march=native")
endif()
add_compile_options(
    $<$<CONFIG:DEBUG>:-O2>
    $<$<CONFIG:DEBUG>:-ggdb>
    $<$<CONFIG:RELEASE>:-O3>)
add_compile_definitions($<$<CONFIG:DEBUG>:DEBUG_BUILD>)
if (UNIX AND NOT APPLE)
    link_libraries(rt)
endif()

find_package(HWY CONFIG REQUIRED)
find_package(SDL3 REQUIRED)

add_subdirectory(emulator)
add_executable(viewer viewer.cpp)
target_link_libraries(viewer SDL3::SDL3)
