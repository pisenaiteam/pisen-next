set(CORE ../../../../core)
idf_component_register(
    SRCS "app_main.c" "io.c" "items.c" ${CORE}/src/gen/pn_diag_gen.c      # 门限和「大概率是什么坏了」直接用自检总表里的
    PRIV_INCLUDE_DIRS ${CORE}/../third_party/cJSON      # pn_diag_gen.h 一路带进来的，只用到类型
    PRIV_REQUIRES bsp plat_common nvs_flash esp_driver_uart esp_psram spi_flash esp_hw_support)
