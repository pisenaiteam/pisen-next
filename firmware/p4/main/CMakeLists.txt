set(FW "${CMAKE_CURRENT_LIST_DIR}/../..")
file(GLOB_RECURSE CORE "${FW}/core/src/*.c")
# plat_radio already owns the P4/C6 bridge.
list(FILTER CORE EXCLUDE REGEX "/pn_radio_rl[.]c$")
idf_component_register(SRCS "app_main.c" "runtime.c" "hw_checks.c" ${CORE} "${FW}/third_party/cJSON/cJSON.c"
    PRIV_INCLUDE_DIRS "${FW}/core/src" "${FW}/third_party/cJSON"
    PRIV_REQUIRES bsp plat_sys plat_common plat_radio plat_usb plat_audio plat_display plat_crypto
                  plat_jobs plat_http plat_ota plat_store plat_c6flash ui nvs_flash esp_app_format
                  espcoredump esp_event esp_hw_support esp_psram spi_flash esp_partition app_update)
