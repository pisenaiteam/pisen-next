idf_component_register(SRCS "main.c" "t_codec.c"
                       PRIV_REQUIRES plat_common plat_audio espressif__esp_audio_codec esp_timer heap mbedtls)
