# 只在仿真器里跑的假 P4，给 ../emu_test.py 用，不进产品。编法见 ../run_emu.sh
cmake_minimum_required(VERSION 3.22)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# esp_hosted 给收到的消息只留 16 格，满了就丢，也没给配置项。C6 攒着的最多 64 条会一口气补发过来，真的 P4 也要这么加深
idf_build_set_property(COMPILE_DEFINITIONS "EH_RPC_DEFAULT_QUEUE_DEPTH=128u" APPEND)
project(c6_relay)
