# 用 P4 串口烧 C6：镜像解析、该不该自动救、整个烧写流程（对面是假的 C6）。跑法：tools/host_test.sh c6flash
set(CF ${FW}/p4/components/plat_c6flash)
find_package(OpenSSL REQUIRED)

# 烧录库原样拷了一份用得到的（不含 SPI、SDIO 两种接法）。和固件用的必须是同一个版本，换版本时两边一起换
set(LD ${CMAKE_CURRENT_SOURCE_DIR}/esp-serial-flasher)
file(STRINGS ${CF}/idf_component.yml have REGEX "version: \"2\\.1\\.0\"")
if(NOT have)
  message(FATAL_ERROR "plat_c6flash 用的 esp-serial-flasher 不是 2.1.0 了，host_tests/c6flash/esp-serial-flasher 也要换成同一版")
endif()
add_library(c6f_loader STATIC ${LD}/src/esp_loader.c ${LD}/src/esp_targets.c ${LD}/src/md5_hash.c ${LD}/src/protocol_serial.c
            ${LD}/src/protocol_uart.c ${LD}/src/slip.c ${LD}/src/stubs/esp_stub_esp32c6.c)
target_include_directories(c6f_loader PUBLIC ${LD}/include PRIVATE ${LD}/private_include)
target_compile_definitions(c6f_loader PRIVATE SERIAL_FLASHER_LOG_LEVEL=2 SERIAL_FLASHER_WRITE_BLOCK_RETRIES=3)
target_compile_options(c6f_loader PRIVATE -w -fno-sanitize=undefined)      # 它里面有 1 << 31，不是我们的代码不改；越界照查

set(INC stub ${CF} ${LD}/private_include ${FW}/host_common)
pn_add_test(c6flash_img SRCS test_img.c mk.c ${CF}/c6f_img.c ${CF}/c6f_why.c ${FW}/host_common/host_crypto.c
            INCS ${INC} LIBS c6f_loader OpenSSL::Crypto)
pn_add_test(c6flash_judge SRCS test_judge.c ${CF}/c6f_judge.c ${CF}/c6f_why.c INCS ${CF})
pn_add_test(c6flash_flow SRCS test_flow.c fake_c6.c mk.c ${CF}/c6f_flow.c ${CF}/c6f_img.c ${CF}/c6f_why.c ${FW}/host_common/host_crypto.c
            INCS ${INC} LIBS c6f_loader OpenSSL::Crypto)
