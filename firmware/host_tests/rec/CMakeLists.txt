# 录音模块（core/src/rec）。
# 封装是纯函数，单独编，顺便证明它不依赖核心
set(REC ${PN_CORE}/src/rec)
pn_add_test(rec_ogg SRCS test_ogg.c ${REC}/pn_rec_ogg.c INCS ${REC} ${PN_CJSON_DIR} LIBS pn_cjson)

# 用真的 Opus 包封成文件，让 ffprobe、ffmpeg 来认。没装就跳过（brew install opus ffmpeg）
find_path(OPUS_INC opus/opus.h PATHS /opt/homebrew/include /usr/local/include)
find_library(OPUS_LIB opus PATHS /opt/homebrew/lib /usr/local/lib)
find_program(FFMPEG ffmpeg PATHS /opt/homebrew/bin /usr/local/bin)
find_program(FFPROBE ffprobe PATHS /opt/homebrew/bin /usr/local/bin)
if(OPUS_INC AND OPUS_LIB AND FFMPEG AND FFPROBE)
  pn_add_test(rec_play SRCS test_play.c ${REC}/pn_rec_ogg.c INCS ${REC} ${OPUS_INC} LIBS ${OPUS_LIB} m
              DEFS FFMPEG="${FFMPEG}" FFPROBE="${FFPROBE}" OUT_DIR="${CMAKE_CURRENT_BINARY_DIR}")
else()
  message(WARNING "没有 libopus 或 ffmpeg，跳过 rec_play")
endif()

pn_core_test(rec_core SRCS test_rec.c MODS rec)
pn_core_test(rec_io SRCS test_rec_io.c MODS rec)
pn_core_test(rec_ui SRCS test_rec_ui.c MODS rec)
pn_core_test(rec_crash SRCS test_crash.c MODS rec)
