# 屏、触摸、图形库的测试工程。怎么编、怎么跑见 docs/交接/plat_display.md
cmake_minimum_required(VERSION 3.22)
# 只点名用到的三个：指到整个 components 的话，组件管理器会把别人的依赖也拉下来
set(P4_COMP ${CMAKE_CURRENT_LIST_DIR}/../../components)
set(EXTRA_COMPONENT_DIRS ${P4_COMP}/plat_common ${P4_COMP}/bsp ${P4_COMP}/plat_display)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(display_test)
