# pn_rl.c 和 P4、模拟器、宿主测试共用一份，直接从 common/ 编
idf_component_register(
    SRCS "rl.c" "p4_link.c" "park.c" "../../../common/src/pn_rl.c"
    INCLUDE_DIRS "include" "../../../common/include"
    REQUIRES bt
    PRIV_REQUIRES power esp_event espressif__esp_hosted
                  esp_driver_sdio)    # esp_hosted 用了它却没声明
