#!/bin/zsh
# 真的 P4 测试固件和真的 C6 固件在官方仿真器 esp-emu 里连起来跑一遍。先编好 C6：tools/fw_build.sh c6
# 用法：tools/emu.sh [C6 的构建目录，默认 ~/esp/pisen-next-build/fw-c6]
# 仿真器里没有信号强弱、没有睡眠，速度也不算数，那些要上板看。电脑闲着时 4 分钟左右，忙的时候久得多。
set -eu
HERE="${0:A:h}"; PROJ="${HERE:h}"; SRC="${PROJ:h:h:h:h}"; C6="${1:-$HOME/esp/pisen-next-build/fw-c6}"
B="$HOME/esp/pisen-next-build/plat_radio-p4"; W="$HOME/esp/pisen-next-build/plat_radio-emu"; mkdir -p "$B" "$W"
EMU="${PN_EMU:-$HOME/esp/pisen-next-build/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu}"
export IDF_TOOLS_PATH="${PN_IDF_TOOLS:-$HOME/esp/tools-mosaico-v6.1}"
. "${PN_IDF:-$HOME/esp/idf-mosaico-v6.1}/export.sh" >/dev/null 2>&1

"$SRC/tools/heavy.sh" idf.py -C "$PROJ" -B "$B" -DSDKCONFIG="$B/sdkconfig" -DT_EMU=1 build > "$B.log" 2>&1 \
  || { grep -E "error:|undefined reference|CMake Error" "$B.log" | head; echo "没编过，日志 $B.log"; exit 1; }
(cd "$B" && python -m esptool --chip esp32p4 merge-bin --pad-to-size 16MB -o "$W/p4.bin" @flash_args) > "$W/merge.log" 2>&1
(cd "$C6" && python -m esptool --chip esp32c6 merge-bin --pad-to-size 4MB -o "$W/c6.bin" @flash_args) >> "$W/merge.log" 2>&1
cp "$C6"/*.elf "$W/c6.elf"

S="$W/hosted.sock"; CTL=39715; rm -f "$S" "$W/p4.log"      # 路径不能超过 104 个字符，这是 macOS 的上限
"$EMU" --chip esp32c6 --firmware "$W/c6.bin" --elf "$W/c6.elf" --hosted "bridge:slave:$S" --net "user,net=10.0.2.0/24" \
  --control-tcp 127.0.0.1:$CTL --timeout 3000s --log-color never > "$W/c6.log" 2>&1 & C6PID=$!
trap "kill $C6PID 2>/dev/null; kill %2 2>/dev/null" EXIT
until [[ -S "$S" ]]; do                 # 从机先起来听着，主机才连得上
  kill -0 $C6PID 2>/dev/null || { tail -5 "$W/c6.log"; echo "C6 那边没起来"; exit 1; }
  sleep 0.2
done
n=0; for how in "reset --soft" "reset --soft" "reset --soft" "reset --soft" "reset"; do n=$((n + 1))       # 测试喊「复位 C6」时，从外面复位它
  until grep -aq "^EMU 复位 C6（$n）" "$W/p4.log" 2>/dev/null; do kill -0 $C6PID 2>/dev/null || exit; sleep 0.2; done
  echo "$how" | nc -w 2 127.0.0.1 $CTL
done > "$W/ctl.log" 2>&1 &
"$EMU" --chip esp32p4 --firmware "$W/p4.bin" --elf "$B/radio_test.elf" --psram-size 32M --hosted "bridge:host:$S" \
  --hosted-reset-gpio 15 --timeout 2700s --exit-on "RADIO-DONE" --log-color never > "$W/p4.log" 2>&1 || true
grep -aE "^(\[过|\[没过|  |RADIO-DONE)|panic|Guru|abort\(\)|assert" "$W/p4.log" | grep -v "^   [━┏┗ ╻╹]" | cut -c1-200
grep -aq "^RADIO-DONE 过 [0-9]* 没过 0" "$W/p4.log"
