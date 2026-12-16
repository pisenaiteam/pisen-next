# 电脑模拟器 pn_sim：真核心 + 真界面 + 假硬件。平时用 tools/sim.sh，不用手动敲。
#   -DPN_SIM_SAN=address,undefined   默认：带地址和未定义行为检查
#   -DPN_SIM_SAN=thread              线程检查
#   -DPN_SIM_SAN= -DCMAKE_BUILD_TYPE=Release   不带检查的快版本
#   -DPN_SIM_STRICT=ON               还有模块是顶着的就配置失败
#   -DPN_SIM_SKIP="bind;serve/pn_ai"  core/src 下以这些开头的当成还没写（同事正改到一半、编不过时用）
cmake_minimum_required(VERSION 3.20)
project(pn_sim C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()
set(PN_SIM_SAN "address,undefined" CACHE STRING "运行时检查，空 = 不带")
set(PN_SIM_SKIP "" CACHE STRING "core/src 下当成还没写的目录或文件开头")
option(PN_SIM_STRICT "不许有顶着的模块" OFF)

get_filename_component(FW ${CMAKE_CURRENT_LIST_DIR}/.. ABSOLUTE)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  add_compile_options(-O1 -g)
endif()
if(PN_SIM_SAN)
  add_compile_options(-fsanitize=${PN_SIM_SAN} -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=${PN_SIM_SAN})
endif()
if(PN_SIM_SAN STREQUAL "thread")
  # 看过、确实没事的两处，不查：界面故意不拿锁就拨它那只表（pn_ui.c 的 pn_ui_update 写了为什么丢不了）；
  # cJSON 把「解析到哪出的错」记在一个全局变量里，没有人读它
  file(WRITE ${CMAKE_BINARY_DIR}/tsan.ignore "[thread]\nfun:lv_timer_ready\nfun:lv_timer_handler_resume\nfun:cJSON_ParseWithLengthOpts\n")
  add_compile_options(-fsanitize-ignorelist=${CMAKE_BINARY_DIR}/tsan.ignore)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(OPUS REQUIRED IMPORTED_TARGET opus)
set(OPENSSL_ROOT_DIR /opt/homebrew/opt/openssl@3 CACHE PATH "")
find_package(OpenSSL REQUIRED)
find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)
include(${FW}/ui/host/pn_ui_host.cmake)

# ---------- 哪些模块还没写好 ----------
# 看的是有没有人定义 pn_mod_xxx，不看目录空不空：link/ 里早就有翻译层，连接、会话却还没写
file(GLOB_RECURSE CORE CONFIGURE_DEPENDS ${FW}/core/src/*.c)
foreach(d ${PN_SIM_SKIP})
  list(FILTER CORE EXCLUDE REGEX "/core/src/${d}")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CORE})
file(READ ${FW}/core/src/pn_core.c _t)
string(REGEX MATCHALL "&pn_mod_[a-z0-9_]+" MODS "${_t}")
list(REMOVE_DUPLICATES MODS)
set(_defs "")
foreach(f ${CORE})
  file(STRINGS ${f} _l REGEX "^const pn_module_t +pn_mod_[a-z0-9_]+")
  string(APPEND _defs "${_l}\n")
endforeach()
set(STUBS "")
foreach(m ${MODS})
  string(REPLACE "&pn_mod_" "" m ${m})
  if(NOT _defs MATCHES "pn_mod_${m}[ =\n]")
    list(APPEND STUBS ${m})
  endif()
endforeach()
list(JOIN STUBS " " STUBS_TEXT)
if(STUBS)
  list(LENGTH STUBS _n)
  message(STATUS "用假的顶着的模块 ${_n} 个：${STUBS_TEXT}")
  if(PN_SIM_STRICT)
    message(FATAL_ERROR "PN_SIM_STRICT=ON：还有 ${_n} 个模块没写好：${STUBS_TEXT}")
  endif()
else()
  message(STATUS "核心模块全是真的")
endif()

# 默认认 protocol/fixtures 里那套公开的测试公钥：kid 1、2 云端，3 升级包。可以用命令行换掉
file(READ ${FW}/../protocol/fixtures/sign.json _j)
string(JSON _n LENGTH "${_j}" keys)
math(EXPR _n "${_n} - 1")
foreach(i RANGE ${_n})
  string(JSON _kid GET "${_j}" keys ${i} kid)
  string(JSON PUB_${_kid} GET "${_j}" keys ${i} pub)
endforeach()
file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/gen/sim_gen.h CONTENT
"#pragma once
#define SIM_STUBS \"@STUBS_TEXT@\"                 /* 顶着的模块，空格隔开 */
#define SIM_FONT_DIR \"@FW@/ui/fonts\"
#define SIM_WEB_DIR \"@CMAKE_CURRENT_LIST_DIR@/web\"
#define SIM_PUB_1 \"@PUB_1@\"
#define SIM_PUB_2 \"@PUB_2@\"
#define SIM_PUB_3 \"@PUB_3@\"
" @ONLY)

# ---------- 别人的代码 ----------
set(PN_DEFS PN_HOST=1)
add_library(sim_cjson STATIC ${FW}/third_party/cJSON/cJSON.c)
target_include_directories(sim_cjson PUBLIC ${FW}/third_party/cJSON)
target_compile_options(sim_cjson PRIVATE -w)

# 一定要是 OBJECT：放进静态库的话，已经被 stubs.c 的弱符号满足的引用不会再去库里找真的，真模块就悄悄没编进去
add_library(sim_core OBJECT ${CORE} ${FW}/common/src/pn_rl.c ${FW}/host_common/host_crypto.c)
target_include_directories(sim_core PUBLIC ${FW}/core/src ${FW}/core/include ${FW}/common/include ${FW}/host_common)
target_compile_definitions(sim_core PUBLIC ${PN_DEFS})
target_compile_options(sim_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(sim_core PUBLIC sim_cjson OpenSSL::Crypto)

# 界面和核心各有一个叫 pn_set 的全局函数（界面的是「把字写到标签上」，核心的是「读设置」），放进一个程序就撞名。
# 这里给界面那个换个名字；固件里要由两边商量改掉一个
target_compile_definitions(pn_ui PRIVATE pn_set=pn_ui_set)

# ---------- 模拟器 ----------
file(GLOB SIM CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/src/*.c)
list(FILTER SIM EXCLUDE REGEX "/shim\\.c$")
add_executable(pn_sim ${SIM})
if(STUBS)
  target_sources(pn_sim PRIVATE src/shim.c ${FW}/host_tests/fake/stubs.c)
  set_source_files_properties(src/shim.c ${FW}/host_tests/fake/stubs.c PROPERTIES INCLUDE_DIRECTORIES "${FW}/host_tests;${FW}/host_tests/fake" COMPILE_OPTIONS "-Wno-unused-parameter")
endif()
target_include_directories(pn_sim PRIVATE src ${CMAKE_BINARY_DIR}/gen)
target_compile_options(pn_sim PRIVATE -Wall -Wextra -Werror)
target_link_libraries(pn_sim PRIVATE sim_core pn_ui PkgConfig::OPUS CURL::libcurl ZLIB::ZLIB Threads::Threads m)
