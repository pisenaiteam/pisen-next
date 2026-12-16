# PISEN Next V3 的 C6 固件。编法：tools/fw_build.sh c6（产物不落在源码树里）
cmake_minimum_required(VERSION 3.22)
set(COMPONENTS main)
# 两颗芯片共用一个版本号。改了它会自动重新配置
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/../VERSION PROJECT_VER LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../VERSION)
# 启动时报给 P4（pn_rl_boot_t.fw）
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pisen_next_c6)
