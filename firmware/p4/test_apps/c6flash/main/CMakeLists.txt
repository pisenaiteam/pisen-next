idf_component_register(SRCS "main.c" PRIV_REQUIRES bsp plat_common plat_crypto plat_store plat_radio plat_ota plat_c6flash nvs_flash esp_event esp_partition)
if(T_EMU)       # idf.py -DT_EMU=1：在仿真器里跑，见 tools/emu.sh
    target_compile_definitions(${COMPONENT_LIB} PRIVATE T_EMU=1)
endif()
