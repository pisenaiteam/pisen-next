idf_component_register(
    SRCS "plat_display.c" "disp_bright.c" "disp_link.c" "disp_mem.c" "disp_pattern.c" "disp_plan.c" "disp_power.c" "disp_touch.c"
         "panel_dxq325101.c" "panel_profile.c" "touch_cst3530.c"
    INCLUDE_DIRS "include"
    REQUIRES plat_common lvgl
    PRIV_REQUIRES bsp esp_lvgl_adapter esp_lcd esp_driver_gpio esp_driver_rmt esp_driver_i2c esp_hw_support esp_timer heap nvs_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-sign-compare)
# 图形库的内存函数在 disp_mem.c：它只被 lvgl 反向引用，不点名的话链接器不会把这个文件带进来
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
