# 界面：断行、手势、框架（换页、弹层、触摸变意图）、组件、字库够不够用。用 LVGL 的软件渲染真跑，不开窗口
include(${FW}/ui/host/pn_ui_host.cmake)
foreach(t text gest frame parts words)
  pn_add_test(ui_${t} SRCS test_${t}.c INCS ${FW}/ui/src LIBS pn_stage m)
endforeach()
