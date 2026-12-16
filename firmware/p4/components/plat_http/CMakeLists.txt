idf_component_register(SRCS "plat_http.c" "http_url.c" INCLUDE_DIRS "include"
                       REQUIRES plat_common PRIV_REQUIRES bsp plat_store esp_http_client mbedtls esp_timer)
