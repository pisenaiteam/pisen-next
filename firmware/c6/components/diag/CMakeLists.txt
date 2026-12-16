idf_component_register(
    SRCS "diag.c"
    INCLUDE_DIRS "include"
    REQUIRES rl
    PRIV_REQUIRES ble power bt esp_driver_gpio esp_driver_tsens esp_hw_support)
