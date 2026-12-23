# Set the minimum version of CMake that can be used
cmake_minimum_required(VERSION 3.20)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)
set(CMAKE_C_COMPILER_FORCED TRUE)
set(CMAKE_CXX_COMPILER_FORCED TRUE)

# Set target definition variables required by the toolchain file
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/target.cmake)

# Set the toolchain file for cross-compilation
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/gcc-arm-none-eabi.cmake)

# Project definition
project(light)

# Enable CMake support for ASM and C/CPP languages
enable_language(C CXX ASM)

set(PROJECT_NAME light)

# Create an executable object type
add_executable(${PROJECT_NAME})

# Include additional CMake files for flags, components, and files
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/flags.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/components.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/files.cmake)

# Add sources to executable/library
target_sources(${PROJECT_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/Src/usb_cdc.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32_USB_FS/src/usb_core.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32_USB_FS/src/usb_init.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32_USB_FS/src/usb_int.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32_USB_FS/src/usb_mem.c"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32_USB_FS/src/usb_regs.c"
)

# Add include directories
target_include_directories(${PROJECT_NAME} PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32_USB_FS/inc"
  "${CMAKE_CURRENT_SOURCE_DIR}/Inc"
  "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/CMSIS/CM3/CoreSupport"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/CMSIS/CM3/DeviceSupport/ST/STM32F10x"
  "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32F10x_StdPeriph_Driver/inc"
)

# ULD sources: relax warnings that fire on ST's generated code
set_source_files_properties(
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_calibration.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_core.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_debug.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_preset_modes.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_core.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_core_support.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_dmax.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_algos_gen3.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_algos_gen4.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_char.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_core.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_funcs.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_nvm.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_platform_ipp.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_platform_stm32.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_register_funcs.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_sigma_estimate.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_silicon_core.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_wait.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_xtalk.cpp
  PROPERTIES COMPILE_OPTIONS "-Wno-pedantic;-Wno-unused-parameter;-Wno-sign-compare"
)

# Compiler options
target_compile_options(${PROJECT_NAME} PRIVATE
  # User defined compiler options
)

# Add additional defined symbols
target_compile_definitions(${PROJECT_NAME} PRIVATE
  # User defined symbols
  USE_STDPERIPH_DRIVER
  STM32F10X_MD
)

# Linker options
target_link_options(${PROJECT_NAME} PRIVATE
  # User defined linker options
)

# Add additional linker search directories
target_link_directories(${PROJECT_NAME} PRIVATE
  # Add additional linker search directories here
)

# Add additional linker libraries
target_link_libraries(${PROJECT_NAME} PRIVATE
  # Add additional linker libraries here
)

# Post-build: generate .hex file for flashing
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${PROJECT_NAME}>
          ${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}.hex
  COMMENT "Generating HEX file for flashing"
)
