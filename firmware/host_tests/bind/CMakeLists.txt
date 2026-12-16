# 身份、绑定、配对页、产线写号、清空。对面是假手机，编的是真的 link 和 bind。
set(PHONE ${CMAKE_SOURCE_DIR}/fake/fake_phone.c)
pn_core_test(bind_token SRCS test_token.c MODS link bind)
pn_core_test(bind_grant SRCS test_grant.c ${PHONE} MODS link bind)
pn_core_test(bind_bind  SRCS test_bind.c ${PHONE} MODS link bind)
pn_core_test(bind_pair  SRCS test_pair.c ${PHONE} MODS link bind)
pn_core_test(bind_fac   SRCS test_fac.c ${PHONE} MODS link bind)
pn_core_test(bind_wipe  SRCS test_wipe.c ${PHONE} MODS link bind)
# 和别人真的模块合在一起走：真的录音、盘、日程、设置、按键、导航，加一台假手机
pn_core_test(bind_whole  SRCS test_whole.c ${PHONE} MODS home ux agenda serve sys rec lib link bind)
