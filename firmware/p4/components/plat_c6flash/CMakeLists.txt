idf_component_register(SRCS "plat_c6flash.c" "c6f_flow.c" "c6f_img.c" "c6f_judge.c" "c6f_why.c" INCLUDE_DIRS "include"
                       REQUIRES plat_common
                       PRIV_REQUIRES bsp plat_radio plat_crypto esp_driver_gpio esp_driver_uart esp_partition esp_rom nvs_flash)

# 出厂时 c6img 里就要有东西：C6 是空片，第一次开机全靠它。所以烧 P4 时一起烧进去，idf.py flash、merge-bin、flash_args 都会带上。
# C6 的固件要先编好。默认拿 tools/fw_build.sh c6 的产物，别处的用环境变量 PN_C6_BUILD 指过去
set(FW ${CMAKE_CURRENT_LIST_DIR}/../../..)
set(c6 "$ENV{PN_C6_BUILD}")
if(NOT c6)
    set(c6 "$ENV{HOME}/esp/pisen-next-build/fw-c6")
    if(NOT "$ENV{PN_RELEASE}" STREQUAL "")
        string(APPEND c6 "-release")
    endif()
endif()
set(parts ${c6}/bootloader/bootloader.bin ${c6}/partition_table/partition-table.bin ${c6}/pisen_next_c6.bin)
foreach(f ${parts})
    if(NOT EXISTS ${f})
        message(FATAL_ERROR "没有 ${f}。P4 的镜像里要带上 C6 的固件，先编 C6：tools/fw_build.sh c6")
    endif()
endforeach()
idf_build_get_property(python PYTHON)
set(c6img ${CMAKE_BINARY_DIR}/c6img.bin)
add_custom_command(OUTPUT ${c6img} COMMAND ${python} ${FW}/tools/pack_c6img.py -o ${c6img} --c6 ${c6}
                   DEPENDS ${parts} ${FW}/tools/pack_c6img.py VERBATIM)
add_custom_target(c6img_bin ALL DEPENDS ${c6img})       # 要 ALL：烧录清单里有它，光 build 就得打出来
esp_partition_register_target(c6img ${c6img} FLASH_IN_PROJECT DEPENDS c6img_bin)
