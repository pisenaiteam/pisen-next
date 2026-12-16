# plat_audio 的信号处理部分（firmware/p4/components/plat_audio/dsp，纯 C）在电脑上验证。
set(PAU ${FW}/p4/components/plat_audio/dsp)
add_library(pau_dsp STATIC ${PAU}/pau_dsp.c ${PAU}/pau_mic.c ${PAU}/pau_uplink.c ${PAU}/pau_player.c ${PAU}/pau_spk.c ${PAU}/pau_meas.c)
target_include_directories(pau_dsp PUBLIC ${PAU} ${FW}/core/include)

pn_add_test(audio_dsp    SRCS test_dsp.c    LIBS pau_dsp m)
pn_add_test(audio_mic    SRCS test_mic.c    LIBS pau_dsp m)
pn_add_test(audio_uplink SRCS test_uplink.c LIBS pau_dsp m)
pn_add_test(audio_player SRCS test_player.c LIBS pau_dsp m)
pn_add_test(audio_spk    SRCS test_spk.c    LIBS pau_dsp m)
pn_add_test(audio_meas   SRCS test_meas.c   LIBS pau_dsp m)

# 和真的 libopus 对照。只在宿主测试里用，没装就跳过（brew install opus ffmpeg）
find_path(OPUS_INC opus/opus.h PATHS /opt/homebrew/include /usr/local/include)
find_library(OPUS_LIB opus PATHS /opt/homebrew/lib /usr/local/lib)
find_program(FFMPEG ffmpeg PATHS /opt/homebrew/bin /usr/local/bin)
if(OPUS_INC AND OPUS_LIB)
  pn_add_test(audio_opus SRCS test_opus.c INCS ${OPUS_INC} LIBS pau_dsp ${OPUS_LIB} m
              DEFS FFMPEG="${FFMPEG}" OUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
else()
  message(WARNING "没有 libopus，跳过 audio_opus")
endif()
