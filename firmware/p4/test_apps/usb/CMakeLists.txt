# USB 的独立测试工程。怎么编、怎么跑见 docs/交接/plat_usb.md
cmake_minimum_required(VERSION 3.22)
set(PLAT ${CMAKE_CURRENT_LIST_DIR}/../../components)
set(EXTRA_COMPONENT_DIRS ${PLAT}/bsp ${PLAT}/plat_common ${PLAT}/plat_jobs ${PLAT}/plat_store ${PLAT}/plat_usb)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(COMPILE_DEFINITIONS "T_EMU=$<BOOL:${T_EMU}>" APPEND) # -DT_EMU=1：给仿真器编的，跳过开机判定
project(pn_usb_test)
