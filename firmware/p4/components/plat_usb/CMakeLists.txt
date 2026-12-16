set(FW ${CMAKE_CURRENT_LIST_DIR}/../../..)
idf_component_register(SRCS "plat_usb.c" "usb_desc.c" "usb_disk.c" "usb_log.c" "usb_logic.c"
                            "${FW}/core/src/link/pn_outer.c" "${FW}/core/src/base/pn_base.c"     # 外层的拆包和核心、模拟器共用一份
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS "${FW}/core/src/link" "${FW}/third_party/cJSON"
                       REQUIRES plat_common
                       PRIV_REQUIRES plat_jobs plat_store fatfs esp_pm)
