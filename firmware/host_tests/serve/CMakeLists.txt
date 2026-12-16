pn_core_test(serve_ride SRCS test_ride.c MODS serve)
pn_core_test(serve_price SRCS test_price.c MODS serve)
pn_core_test(serve_badge SRCS test_badge.c MODS serve)
pn_core_test(serve_ai SRCS test_ai.c MODS serve)
# 和真的按键、导航、主页、推送卡、录音、语音、连接、配对一起跑，对面是一台说真协议的假手机
pn_core_test(serve_phone SRCS test_phone.c ${CMAKE_SOURCE_DIR}/fake/fake_phone.c MODS serve home ux agenda sys rec lib link bind xfer)
