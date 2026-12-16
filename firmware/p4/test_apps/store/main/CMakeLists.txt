idf_component_register(SRCS "main.c" "t_base.c" "t_store.c" "t_ota.c" "t_http.c"
                       PRIV_INCLUDE_DIRS "../../../components/plat_store"     # 要用 sd_card.h 里的假故障
                       PRIV_REQUIRES bsp plat_common plat_jobs plat_store plat_crypto plat_http plat_ota app_update esp_partition esp_timer bootloader_support
                                     esp_eth esp_netif esp_event)
