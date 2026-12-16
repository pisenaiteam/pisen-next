# Mac 上编 LVGL 和界面。截图工具、宿主测试、模拟器都 include 这一份，然后 target_link_libraries(你的程序 PRIVATE pn_ui)。
# LVGL 源码和 P4 用同一版（9.6.0）：先看环境变量 PN_LVGL_DIR，再看 P4 工程拉下来的组件，再看组件管理器的缓存。
include_guard(GLOBAL)
set(PN_UI_DIR ${CMAKE_CURRENT_LIST_DIR}/..)
set(PN_LVGL_DIR "$ENV{PN_LVGL_DIR}" CACHE PATH "LVGL 9.6 源码目录")
if(NOT PN_LVGL_DIR)
  file(GLOB _c ${PN_UI_DIR}/../p4/managed_components/lvgl__lvgl
               $ENV{HOME}/Library/Caches/Espressif/ComponentManager/service_*/lvgl__lvgl_9.6.0*
               $ENV{HOME}/esp/pisen-next-ref/notes/tmp/lvgl_host/lvgl)
  if(NOT _c)
    message(FATAL_ERROR "找不到 LVGL 9.6 源码，设环境变量 PN_LVGL_DIR")
  endif()
  list(GET _c 0 PN_LVGL_DIR)
endif()
find_package(PkgConfig REQUIRED)
pkg_check_modules(FT REQUIRED IMPORTED_TARGET freetype2)

file(GLOB_RECURSE _lv ${PN_LVGL_DIR}/src/*.c)
add_library(pn_lvgl STATIC ${_lv})
target_include_directories(pn_lvgl SYSTEM PUBLIC ${PN_LVGL_DIR} ${PN_UI_DIR}/host)
target_compile_definitions(pn_lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE)
# 第三方源码不跟我们的告警标准；它有未对齐访问，未定义行为检查关掉，地址检查留着
target_compile_options(pn_lvgl PRIVATE -w -fno-sanitize=undefined)
target_link_libraries(pn_lvgl PUBLIC PkgConfig::FT)
if(PN_UI_SDL)
  pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
  target_compile_definitions(pn_lvgl PUBLIC PN_UI_SDL=1)
  target_include_directories(pn_lvgl SYSTEM PUBLIC /opt/homebrew/include)
  target_link_libraries(pn_lvgl PUBLIC PkgConfig::SDL2)
endif()

file(GLOB _ui CONFIGURE_DEPENDS ${PN_UI_DIR}/src/*.c ${PN_UI_DIR}/src/w/*.c ${PN_UI_DIR}/src/pages/*.c ${PN_UI_DIR}/src/overlays/*.c)
add_library(pn_ui STATIC ${_ui})
target_include_directories(pn_ui PUBLIC ${PN_UI_DIR}/include ${PN_UI_DIR}/../core/include PRIVATE ${PN_UI_DIR}/src)
target_link_libraries(pn_ui PUBLIC pn_lvgl)

# 假显示器、假手指、假时钟：截图工具和宿主测试用。模拟器有自己的窗口，不链它就不会编
add_library(pn_stage STATIC EXCLUDE_FROM_ALL ${PN_UI_DIR}/host/stage.c ${PN_UI_DIR}/host/stage_model.c)
target_include_directories(pn_stage PUBLIC ${PN_UI_DIR}/host)
target_link_libraries(pn_stage PUBLIC pn_ui)
