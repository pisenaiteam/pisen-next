pn_core_test(lib_fs SRCS test_fs.c MODS lib)
pn_core_test(lib_rec SRCS test_rec.c MODS lib)
pn_core_test(lib_disk SRCS test_disk.c MODS lib)
pn_core_test(lib_page SRCS test_page.c MODS lib)
pn_core_test(lib_play SRCS test_play.c MODS lib)
# 和真的录音模块编在一起：盘上的格式、谁先说存好了、盘坏了怎么让，两边各测各的看不出来
pn_core_test(lib_with_rec SRCS test_with_rec.c MODS lib rec)
pn_core_test(lib_with_xfer SRCS test_with_xfer.c MODS lib rec xfer)
