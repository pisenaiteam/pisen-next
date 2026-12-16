# 文件收发和上行语音。xfer_link 接真的线路和会话，手机是 fake/fake_phone.c。
set(PHONE ${CMAKE_SOURCE_DIR}/fake/fake_phone.c)
pn_core_test(xfer_send  SRCS test_send.c  MODS xfer)
pn_core_test(xfer_stop  SRCS test_stop.c  MODS xfer)
pn_core_test(xfer_recv  SRCS test_recv.c  MODS xfer)
pn_core_test(xfer_voice SRCS test_voice.c MODS xfer)
