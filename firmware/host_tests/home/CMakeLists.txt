pn_core_test(home_card SRCS test_card.c MODS home)
pn_core_test(home_card_edge SRCS test_card_edge.c MODS home)
pn_core_test(home_card_store SRCS test_card_store.c MODS home)
pn_core_test(home_home SRCS test_home.c MODS home)
pn_core_test(home_scene SRCS test_scene.c MODS home)
pn_core_test(home_walk SRCS test_walk.c MODS home)
# 和别人真的模块合在一起走，对面一台说真协议的假手机
pn_core_test(home_phone SRCS test_phone.c ${CMAKE_SOURCE_DIR}/fake/fake_phone.c MODS home ux agenda serve sys rec lib link bind)
