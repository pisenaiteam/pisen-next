# 板级驱动里不碰 IDF 的那部分（p4/components/bsp/logic）
set(BL ${FW}/p4/components/bsp/logic)
foreach(t boot keys fx batt ndef off)
  pn_add_test(bsp_${t} SRCS test_${t}.c ${BL}/bl_${t}.c INCS ${BL})
endforeach()
target_sources(bsp_boot PRIVATE ${BL}/bl_batt.c)
pn_add_test(bsp_sleep SRCS test_sleep.c ${FW}/p4/components/plat_sys/pl_sleep.c INCS ${FW}/p4/components/plat_sys)

# 引脚数据自洽、头文件是最新的；源码里的红线；检查脚本自己抓得住该抓的
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME bsp_pins COMMAND ${Python3_EXECUTABLE} ${FW}/tools/gen_pins.py --check)
add_test(NAME bsp_check_fw COMMAND ${Python3_EXECUTABLE} ${FW}/tools/check_fw.py)
add_test(NAME bsp_check_fw_self COMMAND ${Python3_EXECUTABLE} ${FW}/tools/check_fw.py --selftest)
