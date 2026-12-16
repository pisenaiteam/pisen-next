idf_component_register(
    SRCS "src/bsp_early.c" "src/bsp_off.c" "src/bsp_keys.c" "src/bsp_fx.c" "src/bsp_power.c" "src/bsp_nfc.c" "src/bsp_sleep.c" "src/bsp_svc.c"
         "logic/bl_boot.c" "logic/bl_keys.c" "logic/bl_fx.c" "logic/bl_batt.c" "logic/bl_ndef.c" "logic/bl_off.c"
    INCLUDE_DIRS "include" "logic"
    REQUIRES plat_common esp_driver_gpio
    PRIV_REQUIRES esp_adc esp_driver_i2c esp_driver_ledc esp_driver_tsens esp_hw_support esp_timer nvs_flash)
