idf_component_register(SRCS "plat_crypto.c" INCLUDE_DIRS "include"
                       REQUIRES plat_common PRIV_REQUIRES mbedtls esp_hw_support)
