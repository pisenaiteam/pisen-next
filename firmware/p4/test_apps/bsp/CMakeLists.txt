# 首板点亮：逐项点外设。怎么编、怎么用见 docs/交接/bsp.md
cmake_minimum_required(VERSION 3.22)
# 只点名用到的两个：指到整个 components 的话，组件管理器会把别人的依赖也拉下来
set(P4_COMP ${CMAKE_CURRENT_LIST_DIR}/../../components)
set(EXTRA_COMPONENT_DIRS ${P4_COMP}/plat_common ${P4_COMP}/bsp)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(bsp_test)
