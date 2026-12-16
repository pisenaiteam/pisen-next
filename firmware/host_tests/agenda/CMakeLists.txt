pn_core_test(core_agenda_merge SRCS test_merge.c MODS agenda)
# 样本是不是照现在的规则生成的（改了生成器忘了重跑就会红）
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME core_agenda_fixture COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/gen_todo_merge.py --check)
pn_core_test(core_agenda_sync SRCS test_sync.c MODS agenda)
pn_core_test(core_agenda_todo SRCS test_todo.c MODS agenda)
pn_core_test(core_agenda_remind SRCS test_remind.c MODS agenda)
pn_core_test(core_agenda_view SRCS test_view.c MODS agenda)
pn_core_test(core_agenda_store SRCS test_store.c MODS agenda)
pn_core_test(core_agenda_act SRCS test_act.c MODS agenda)
# 和真的推送卡模块一起跑
pn_core_test(core_agenda_card SRCS test_card.c MODS agenda home)
# 和真的线路、绑定、推送卡一起跑，对面是一台说真协议的假手机
pn_core_test(core_agenda_link SRCS test_link.c ${CMAKE_SOURCE_DIR}/fake/fake_phone.c MODS agenda home link bind)
