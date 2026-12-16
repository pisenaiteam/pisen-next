# PISEN Next V3 的 P4 固件。编法：tools/fw_build.sh p4（产物不落在源码树里）
cmake_minimum_required(VERSION 3.22)
# 只编 main 用得到的：写进 main/CMakeLists.txt 的组件才会进镜像
set(COMPONENTS main)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../ui")
# 两颗芯片共用一个版本号。改了它会自动重新配置
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/../VERSION PROJECT_VER LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/../VERSION)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pisen_next_p4)
