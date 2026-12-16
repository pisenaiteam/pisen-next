# 存储、线程、密码学、HTTP、升级的独立测试工程。怎么编、怎么跑见 docs/交接/plat_store.md
cmake_minimum_required(VERSION 3.22)
set(PLAT ${CMAKE_CURRENT_LIST_DIR}/../../components)
set(EXTRA_COMPONENT_DIRS ${PLAT}/bsp ${PLAT}/plat_common ${PLAT}/plat_jobs ${PLAT}/plat_store ${PLAT}/plat_crypto ${PLAT}/plat_http ${PLAT}/plat_ota)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(COMPILE_DEFINITIONS "PLAT_STORE_TEST=1" APPEND)     # 打开 sd_card.c 里的假故障
idf_build_set_property(COMPILE_DEFINITIONS "T_EMU=$<BOOL:${T_EMU}>" APPEND) # -DT_EMU=1：给仿真器编的，跳过开机判定
idf_build_set_property(COMPILE_DEFINITIONS "T_NET=$<BOOL:${T_NET}>" APPEND) # -DT_NET=1：改跑 HTTP，只能在仿真器里
project(pn_store_test)
