idf_component_register(SRCS "main.c" "t_lan.c" PRIV_REQUIRES plat_common plat_radio plat_store bsp nvs_flash esp_event esp_driver_gpio lwip)
if(T_EMU)       # idf.py -DT_EMU=1：在仿真器里跑，见 tools/emu.sh
    target_compile_definitions(${COMPONENT_LIB} PRIVATE T_EMU=1)
endif()
