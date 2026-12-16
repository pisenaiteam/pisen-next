set(FW ${CMAKE_CURRENT_LIST_DIR}/../../..)
idf_component_register(SRCS "plat_radio.c" "radio_link.c" "radio_wifi.c" "radio_lan.c" "radio_util.c"
                            "${FW}/core/src/link/pn_radio_rl.c" "${FW}/common/src/pn_rl.c"     # 和模拟器、宿主测试共用一份
                       INCLUDE_DIRS "include" "${FW}/core/src/link"
                       REQUIRES plat_common
                       PRIV_REQUIRES bsp plat_store esp_wifi esp_netif esp_event esp_timer lwip nvs_flash esp_driver_gpio esp_driver_sdmmc esp_app_format)
# esp_hosted 收 C6 消息的队列默认 16 格，满了就丢，又没有配置项（pn_rl.h 开头）
target_compile_definitions(eh_host_feat_rpc PRIVATE EH_RPC_DEFAULT_QUEUE_DEPTH=128u)
# esp_hosted 的发送任务、收的任务各有一处毛病，从外面包住。理由见 radio_link.c 里两个 __wrap_ 函数
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=eh_host_port_task_create" "-Wl,--wrap=eh_host_port_sdio_wait_slave_intr")
