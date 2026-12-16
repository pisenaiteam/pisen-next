# 界面在 P4 上的组件。host/、tools/、icons/ 都是电脑上用的，不进固件
idf_component_register(SRC_DIRS "src" "src/w" "src/pages" "src/overlays" "p4"
                       INCLUDE_DIRS "include" "p4" "../core/include"
                       PRIV_INCLUDE_DIRS "src"
                       REQUIRES lvgl
                       PRIV_REQUIRES esp_mmap_assets esp_partition heap freertos pthread)
# fonts/ 里的四个字体打成一包，idf.py flash 时一起烧进 assets 分区。生成的头文件用不上，别让它落进源码目录
spiffs_create_partition_assets(assets fonts FLASH_IN_PROJECT MMAP_FILE_SUPPORT_FORMAT ".otf,.ttf"
                               IMPORT_INC_PATH ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(${COMPONENT_LIB} PRIVATE pn_set=pn_ui_set)
