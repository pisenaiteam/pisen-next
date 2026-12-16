# 自检项总表、埋点总表（protocol/gen_diag.py 的生成物）
pn_add_test(diag_tables SRCS test_tables.c ${FW}/core/src/gen/pn_diag_gen.c LIBS pn_cjson)

# 生成物是最新的；表写错时检查真的拦得住
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME diag_tables_fresh COMMAND ${Python3_EXECUTABLE} ${FW}/../protocol/gen_diag.py --check)
add_test(NAME diag_tables_gen COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/test_gen.py)

# 「断在哪一步」的诊断函数。没装 Dart 的机器上跳过
find_program(DART dart HINTS $ENV{HOME}/development/flutter/bin)
if(DART)
  add_test(NAME diag_tables_diagnose COMMAND ${DART} ${CMAKE_CURRENT_SOURCE_DIR}/diagnose_test.dart)
else()
  message(WARNING "没找到 dart，diag_tables_diagnose 没有加进来")
endif()
