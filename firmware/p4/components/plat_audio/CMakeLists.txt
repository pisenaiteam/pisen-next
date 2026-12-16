idf_component_register(SRCS "src/plat_audio.c" "src/audio_in.c" "src/audio_out.c" "src/audio_codec.c"
                            "dsp/pau_dsp.c" "dsp/pau_mic.c" "dsp/pau_uplink.c" "dsp/pau_player.c" "dsp/pau_spk.c" "dsp/pau_meas.c"
                       INCLUDE_DIRS "include" "dsp"
                       PRIV_INCLUDE_DIRS "../bsp/include"    # 只要生成的引脚号，不把 bsp 的代码拉进来
                       REQUIRES plat_common
                       # esp_psram：没有任何组件点名它时，工程会悄悄不带 PSRAM，CONFIG_SPIRAM=y 写了也白写
                       PRIV_REQUIRES esp_driver_i2s esp_driver_gpio esp_timer esp_psram)
# 每 10 ms 都要跑完的活，不跟着工程的 -Og 走
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
