#!/bin/zsh
# 编好这个测试工程，在官方仿真器 esp-emu 里跑一遍。用法：tools/emu.sh [net]
#   不带参数  线程、小数据、密码学、两个盘、升级。挂一张空白的 96 MB 卡，约 3 分钟
#   net       HTTP。对面是本机的 http_peer.py，证书现场生成，不连外网
# 仿真器里的速度、时序、供电都不算数，那些要上板看。
set -eu
HERE="${0:A:h}"; PROJ="${HERE:h}"; SRC="${PROJ:h:h:h:h}"
KIND="${1:-all}"; B="$HOME/esp/pisen-next-build/plat_store-$KIND"; mkdir -p "$B"
EMU="${PN_EMU:-$HOME/esp/pisen-next-build/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu}"
export IDF_TOOLS_PATH="${PN_IDF_TOOLS:-$HOME/esp/tools-mosaico-v6.1}"
. "${PN_IDF:-$HOME/esp/idf-mosaico-v6.1}/export.sh" >/dev/null 2>&1
cd "$PROJ"

args=(-B "$B" -DSDKCONFIG="$B/sdkconfig" -DT_EMU=1)
if [[ $KIND == net ]]; then
  "$HERE/http_peer.py" "$B/certs" --certs
  print -l 'CONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE=y' "CONFIG_MBEDTLS_CUSTOM_CERTIFICATE_BUNDLE_PATH=\"$B/certs/ca.pem\"" > "$B/net.defaults"
  args+=(-DT_NET=1 "-DSDKCONFIG_DEFAULTS=$PROJ/sdkconfig.defaults;$B/net.defaults")
fi
"$SRC/tools/heavy.sh" idf.py "${args[@]}" build > "$B.log" 2>&1 || { grep -E "error:|undefined reference|CMake Error" "$B.log" | head; echo "没编过，日志 $B.log"; exit 1; }
(cd "$B" && python -m esptool --chip esp32p4 merge-bin --pad-to-size 16MB -o flash.bin @flash_args) >> "$B.log" 2>&1

if [[ $KIND == net ]]; then
  "$HERE/http_peer.py" "$B/certs" > "$B.peer.log" 2>&1 & trap "kill $!" EXIT
fi
rm -f "$B/card.img"; truncate -s 96M "$B/card.img"
"$EMU" --chip esp32p4 --firmware "$B/flash.bin" --elf "$B/pn_store_test.elf" --psram-size 32M --sd "$B/card.img,slot=0" \
  --net "user,net=10.0.2.0/24" --timeout 900s --exit-on "STORE-" --log-color never > "$B.emu.log" 2>&1 || true
grep -E "^(==|--|   |  没过|STORE-)|panic|Guru" "$B.emu.log" | grep -v "^   [━┏┗ ╻╹]" | cut -c1-200
grep -q "^STORE-ALL-PASS" "$B.emu.log"
