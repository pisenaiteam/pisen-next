# 引脚头从 firmware/tools/v3_pins.json 现生成，放在构建目录里，不进仓库
set(pins ${CMAKE_CURRENT_BINARY_DIR}/pins)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    set(tools ${CMAKE_CURRENT_LIST_DIR}/../../../tools)
    idf_build_get_property(python PYTHON)
    execute_process(COMMAND ${python} ${tools}/gen_pins.py --c6 ${pins}/bsp_pins_c6_gen.h COMMAND_ERROR_IS_FATAL ANY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${tools}/v3_pins.json ${tools}/gen_pins.py)
endif()

idf_component_register(
    SRCS "power.c"
    INCLUDE_DIRS "include" ${pins}
    PRIV_REQUIRES esp_driver_gpio esp_pm esp_timer esp_wifi espressif__esp_hosted)

# 见 power.c 的「Wi-Fi」一节
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=eh_cp_set_traffic_tx_cb" "-Wl,--wrap=esp_wifi_start")
