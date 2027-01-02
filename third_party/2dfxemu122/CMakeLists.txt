cmake_minimum_required(VERSION 3.16)
project(twodfx_portable LANGUAGES C)

# All production sources and assets are contained under src/.
set(TWODFX_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/src")
file(GLOB TWODFX_ORIGINAL_EGGS CONFIGURE_DEPENDS
  "${TWODFX_ROOT}/demos/egg_*.c")
list(LENGTH TWODFX_ORIGINAL_EGGS TWODFX_EGG_COUNT)
if(NOT TWODFX_EGG_COUNT EQUAL 22)
  message(FATAL_ERROR "Expected all 22 v1.1.4 egg translation units, found ${TWODFX_EGG_COUNT}")
endif()

add_library(twodfx_emu STATIC
  "${TWODFX_ROOT}/core/twodfx_emu.c"
  "${TWODFX_ROOT}/core/twodfx_raster.c"
  "${TWODFX_ROOT}/core/twodfx_3d.c"
  "${TWODFX_ROOT}/assets/logo_2dfx_asset.c"
  "${TWODFX_ROOT}/demos/firmware_page.c"
  ${TWODFX_ORIGINAL_EGGS}
)
set_target_properties(twodfx_emu PROPERTIES
  C_STANDARD 99 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

target_include_directories(twodfx_emu PUBLIC
  "$<BUILD_INTERFACE:${TWODFX_ROOT}/include>")
target_include_directories(twodfx_emu PRIVATE
  "${TWODFX_ROOT}/core"
  "${TWODFX_ROOT}/assets"
  "${TWODFX_ROOT}/demos"
)

# Standalone production library; emulator integration uses SCons.
