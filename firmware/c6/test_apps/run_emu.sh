#!/bin/zsh
# 在乐鑫仿真器里跑真的 C6 镜像：电脑上的 emu_test.py 一头扮手机（HCI 走 TCP），一头扮 P4（经 relay/ 这个假 P4 固件走 SDIO）。
# 先跑过 tools/fw_build.sh c6。用法：
#   run_emu.sh relay            编假 P4，只用编一次（产物在 ~/esp/pisen-next-build/c6-relay/）
#   run_emu.sh [用例名的一部分…]  跑测试，日志在 ~/esp/pisen-next-build/c6-emu/
set -eu
HERE="${0:A:h}"; ROOT="${HERE:h:h:h}"; BUILD="$HOME/esp/pisen-next-build"; RELAY="$BUILD/c6-relay"
export IDF_TOOLS_PATH="${PN_IDF_TOOLS:-$HOME/esp/tools-mosaico-v6.1}"
. "${PN_IDF:-$HOME/esp/idf-mosaico-v6.1}/export.sh" >/dev/null 2>&1
if [[ "${1:-}" == relay ]]; then
  mkdir -p "$RELAY"; cd "$HERE/relay"
  "$ROOT/tools/heavy.sh" idf.py -B "$RELAY" -DSDKCONFIG="$RELAY/sdkconfig" -DIDF_TARGET=esp32p4 build > "$BUILD/c6-relay.log" 2>&1 \
    || { grep -nE "error:|undefined reference|FAILED" "$BUILD/c6-relay.log" | cut -c1-300 | head -20; exit 1; }
  cd "$RELAY" && python -m esptool --chip esp32p4 merge-bin -o merged_flash.bin @flash_args > /dev/null
  exit 0
fi
(cd "$BUILD/fw-c6" && python -m esptool --chip esp32c6 merge-bin -o merged_flash.bin @flash_args > /dev/null)
exec python "$HERE/emu_test.py" "$@"
