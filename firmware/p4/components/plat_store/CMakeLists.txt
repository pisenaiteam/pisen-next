idf_component_register(SRCS "plat_store.c" "plat_kv.c" "sd_card.c" "sd_guard.c" "store_path.c" "store_err.c"
                       INCLUDE_DIRS "include"
                       REQUIRES plat_common
                       PRIV_REQUIRES bsp fatfs vfs sdmmc esp_driver_sdmmc esp_driver_gpio esp_partition nvs_flash esp_timer esp_rom)
