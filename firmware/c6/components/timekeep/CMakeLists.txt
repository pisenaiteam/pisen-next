idf_component_register(
    SRCS "timekeep.c" "alarm_tab.c"
    INCLUDE_DIRS "include"
    REQUIRES rl
    PRIV_REQUIRES bt esp_timer esp_hw_support)
