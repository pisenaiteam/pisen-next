# 在 P4 的工具链和仿真器里跑界面。怎么跑见 run.sh
cmake_minimum_required(VERSION 3.22)
set(FW ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(EXTRA_COMPONENT_DIRS ${FW}/p4/components/plat_common ${FW}/p4/components/bsp ${FW}/p4/components/plat_display ${FW}/ui)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ui_test)
