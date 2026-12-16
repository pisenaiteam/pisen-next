idf_component_register(
    SRCS "plat_sys.c" "sys_sleep.c" "pl_sleep.c"
    INCLUDE_DIRS "include"
    REQUIRES plat_common
    PRIV_REQUIRES bsp esp_pm esp_hw_support heap)
