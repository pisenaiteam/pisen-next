idf_component_register(
    SRCS "nfc_fd.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES rl power bt esp_driver_gpio)
