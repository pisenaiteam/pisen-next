# 用串口烧 C6 的独立工程。第一块板拿它把 C6 烧起来，也拿它验 plat_c6flash。怎么编、怎么跑见 docs/交接/plat_c6flash.md
cmake_minimum_required(VERSION 3.22)
set(P4_COMP ${CMAKE_CURRENT_LIST_DIR}/../../components)
set(EXTRA_COMPONENT_DIRS ${P4_COMP}/plat_common ${P4_COMP}/bsp ${P4_COMP}/plat_crypto ${P4_COMP}/plat_store ${P4_COMP}/plat_radio
                         ${P4_COMP}/plat_ota ${P4_COMP}/plat_c6flash)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(c6flash_test)
