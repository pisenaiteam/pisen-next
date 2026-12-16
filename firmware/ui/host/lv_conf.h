/*
 * Mac 上编 LVGL 用的配置：截图工具、宿主测试、模拟器共用。
 * 和 p4/sdkconfig.defaults 里「图形库」那一段保持同样的颜色格式和字体后端，截图才作数。
 * 没写的项都取 LVGL 9.6 的默认值。
 */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_NONE
#define LV_DPI_DEF 396
#define LV_DEF_REFR_PERIOD 16

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

#define LV_FONT_MONTSERRAT_14 1
#define LV_USE_FREETYPE 1
#define LV_FREETYPE_USE_LVGL_PORT 0
#define LV_FREETYPE_CACHE_FT_GLYPH_CNT 256
#define LV_USE_QRCODE 1
#define LV_USE_LODEPNG 1   /* 只给截图工具写 PNG 用 */

#ifdef PN_UI_SDL           /* 模拟器开窗口时由 CMake 定义 */
#define LV_USE_SDL 1
#define LV_SDL_INCLUDE_PATH <SDL2/SDL.h>
#define LV_SDL_RENDER_MODE LV_DISPLAY_RENDER_MODE_DIRECT
#endif

#endif
