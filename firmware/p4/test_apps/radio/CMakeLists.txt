# 无线的独立测试工程：和 C6 的链路、Wi-Fi、局域网直连。怎么编、怎么跑见 docs/交接/plat_radio.md
cmake_minimum_required(VERSION 3.22)
set(P4_COMP ${CMAKE_CURRENT_LIST_DIR}/../../components)
set(EXTRA_COMPONENT_DIRS ${P4_COMP}/plat_common ${P4_COMP}/bsp ${P4_COMP}/plat_store ${P4_COMP}/plat_radio)
set(COMPONENTS main)
set(SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/../../sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")   # 主工程那份打底
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(radio_test)
