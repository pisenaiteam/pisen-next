set(FW ${CMAKE_CURRENT_LIST_DIR}/../../../..)
idf_component_register(SRCS "main.c" "${FW}/third_party/cJSON/cJSON.c"
                       PRIV_INCLUDE_DIRS "${FW}/core/src/base" "${FW}/core/src/link" "${FW}/third_party/cJSON"
                       PRIV_REQUIRES bsp plat_common plat_jobs plat_store plat_usb nvs_flash esp_app_format esp_pm)
