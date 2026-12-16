pn_core_test(sys_settings SRCS test_settings.c MODS sys)
pn_core_test(sys_state SRCS test_state.c MODS sys)
pn_core_test(sys_power SRCS test_power.c MODS sys)
# 没连上的原因靠平台报的文字认，所以把平台那张表编进来对着核
pn_core_test(sys_net SRCS test_net.c ${FW}/p4/components/plat_radio/radio_util.c MODS sys)
target_include_directories(sys_net PRIVATE ${FW}/p4/components/plat_radio)
# 和别人真的模块合在一起走：真的连接加一台假手机；真的导航、确认、按键、屏
pn_core_test(sys_phone SRCS test_phone.c ${CMAKE_SOURCE_DIR}/fake/fake_phone.c MODS sys link bind)
pn_core_test(sys_ux SRCS test_ux.c MODS sys ux)
