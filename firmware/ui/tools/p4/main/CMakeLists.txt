set(UI ${CMAKE_CURRENT_LIST_DIR}/../../..)
file(GLOB scenes ${UI}/tools/shot/scenes/*.c)
# WHOLE_ARCHIVE：场景靠构造函数登记，没有别人引用它们，不这样写链接器会整个丢掉
idf_component_register(SRCS "main.c" ${UI}/host/stage_model.c ${scenes}
                       INCLUDE_DIRS ${UI}/tools/shot ${UI}/host ${UI}/src
                       PRIV_REQUIRES ui plat_display plat_common bsp nvs_flash esp_driver_gpio esp_timer esp_partition spi_flash
                       WHOLE_ARCHIVE)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=bsp_rail,--wrap=bsp_load,--wrap=bsp_caps_get,--wrap=bsp_on_quiet")
