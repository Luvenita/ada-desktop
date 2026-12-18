cmake_minimum_required(VERSION 3.24)
project(Ada LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

file(GLOB_RECURSE ADA_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/src/*.cpp")

add_executable(Ada WIN32 ${ADA_SOURCES}
  "${CMAKE_SOURCE_DIR}/res/ada.rc")

target_include_directories(Ada PRIVATE "${CMAKE_SOURCE_DIR}/src")
target_precompile_headers(Ada PRIVATE "${CMAKE_SOURCE_DIR}/src/pch.h")

target_compile_definitions(Ada PRIVATE
  UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
  _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A00000B)

target_compile_options(Ada PRIVATE
  /W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus /bigobj /MP
  /wd4100 /wd4505
  $<$<CONFIG:Release>:/O2 /Oi /GL /Gy>)

target_link_options(Ada PRIVATE
  $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
  /MANIFEST:NO)

target_link_libraries(Ada PRIVATE
  d3d11 dxgi d2d1 dwrite dcomp windowscodecs dwmapi d3dcompiler
  shcore shlwapi comctl32 ole32 oleaut32 uuid windowsapp
  powrprof winmm wtsapi32 propsys)

# Copy runtime assets next to the executable.
add_custom_command(TARGET Ada POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:Ada>/assets")
