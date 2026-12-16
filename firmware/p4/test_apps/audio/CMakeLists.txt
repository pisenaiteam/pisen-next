# 收音、放音、编解码的测试工程。怎么编、怎么跑见 docs/交接/plat_audio.md
cmake_minimum_required(VERSION 3.22)
set(P4_COMP ${CMAKE_CURRENT_LIST_DIR}/../../components)
set(EXTRA_COMPONENT_DIRS ${P4_COMP}/plat_common ${P4_COMP}/plat_audio)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(audio_test)
