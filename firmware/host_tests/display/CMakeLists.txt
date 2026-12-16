# plat_display 的纯 C 部分：屏参数表、上下电步骤、ELV 脉冲、触摸协议、帧率统计
set(D ${FW}/p4/components/plat_display)
pn_add_test(display_panel SRCS test_panel.c ${D}/panel_profile.c ${D}/panel_dxq325101.c INCS ${D})
pn_add_test(display_power SRCS test_power.c ${D}/disp_plan.c INCS ${D})
pn_add_test(display_touch SRCS test_touch.c ${D}/touch_cst3530.c INCS ${D})
