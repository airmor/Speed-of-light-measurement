# Add sources to executable/library
target_sources(${PROJECT_NAME} PRIVATE
    # Startup and system
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/startup_stm32f103xx.S"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/syscall.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/sysmem.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/system_stm32f10x.c"

    # User application
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/main.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/stm32f10x_it.c"

    # Hardware drivers
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/delay.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/i2c.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/uart.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/lcd.c"

    # VL53L4CX Ultra Lite Driver (replaces vl53l0x.c on this branch)
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_calibration.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_core.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_debug.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_api_preset_modes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_core.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_core_support.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_dmax.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_algos_gen3.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_algos_gen4.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_char.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_core.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_hist_funcs.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_nvm.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_platform_ipp.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_platform_stm32.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_register_funcs.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_sigma_estimate.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_silicon_core.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_wait.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_xtalk.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/VL53L4CX_ULD/vl53l4cx_sensor.cpp"

    # CMSIS core
    "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/CMSIS/CM3/CoreSupport/core_cm3.c"

    # STM32 StdPeriph Driver (only needed peripherals)
    "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32F10x_StdPeriph_Driver/src/misc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32F10x_StdPeriph_Driver/src/stm32f10x_gpio.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32F10x_StdPeriph_Driver/src/stm32f10x_rcc.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32F10x_StdPeriph_Driver/src/stm32f10x_usart.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Libraries/STM32F10x_StdPeriph_Driver/src/stm32f10x_spi.c"
)

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/stm32f103x8_flash.ld" "${CMAKE_CURRENT_BINARY_DIR}" COPYONLY)

set_target_properties(${PROJECT_NAME} PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/stm32f103x8_flash.ld")
