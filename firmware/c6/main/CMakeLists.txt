idf_component_register(
    SRCS "main.c"
    PRIV_REQUIRES rl ble ancs timekeep nfc_fd power diag nvs_flash app_update esp_app_format esp_event esp_timer)
