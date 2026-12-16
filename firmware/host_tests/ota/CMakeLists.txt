# 升级：收包、验包、换上、试运行。*_link 接真的线路、会话和传输，手机是 fake/fake_phone.c。
set(PHONE ${CMAKE_SOURCE_DIR}/fake/fake_phone.c)
pn_core_test(ota_recv  SRCS test_recv.c MODS ota)
