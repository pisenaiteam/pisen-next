# USB：外层拆包、发送队列、插拔、录音盘状态，和电脑端工具 tools/pn_usb.py。跑法：tools/host_test.sh usb
set(PLAT_USB ${FW}/p4/components/plat_usb)
pn_add_test(usb_logic
    SRCS test_usb_logic.c ${PLAT_USB}/usb_logic.c ${FW}/core/src/link/pn_outer.c ${FW}/core/src/base/pn_base.c
    INCS ${PLAT_USB} ${FW}/core/src/link ${FW}/core/src/base
    LIBS pn_cjson)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME usb_tool COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_pn_usb.py)
set_tests_properties(usb_tool PROPERTIES TIMEOUT 120)
