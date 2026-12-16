#!/bin/zsh
# 在官方仿真器 esp-emu 里从空片走到连上：P4 测试固件发现 C6 起不来 → 自己用串口把它烧好 → C6 用新固件和 P4 对上话。
# C6 那头的 ROM、stub、固件都是真的；怎么接的线见 emu_wire.py。先编好 C6：tools/fw_build.sh c6
# 用法：tools/emu.sh [线差|断电|不通]。线差 = 提速就不通，看它退到 115200；断电 = 烧到一半 P4 重启，看它接着烧好；
#       不通 = C6 的固件是好的、可 SDIO 连不上，看它认出「问题不在固件」、一个字节都不动。
# 复位和启动脚的时序、线的质量、烧一遍多久，仿真里都不算数，要上板看。
set -eu
HERE="${0:A:h}"; PROJ="${HERE:h}"; SRC="${PROJ:h:h:h:h}"
B="$HOME/esp/pisen-next-build/c6flash-app"; W="$HOME/esp/pisen-next-build/c6flash-emu"; mkdir -p "$B" "$W"
EMU="${PN_EMU:-$HOME/esp/pisen-next-build/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu}"
export IDF_TOOLS_PATH="${PN_IDF_TOOLS:-$HOME/esp/tools-mosaico-v6.1}"
. "${PN_IDF:-$HOME/esp/idf-mosaico-v6.1}/export.sh" >/dev/null 2>&1

"$SRC/tools/heavy.sh" idf.py -C "$PROJ" -B "$B" -DSDKCONFIG="$B/sdkconfig" -DT_EMU=1 build > "$B.log" 2>&1 \
  || { grep -E "error:|undefined reference|CMake Error" "$B.log" | head; echo "没编过，日志 $B.log"; exit 1; }
(cd "$B" && python -m esptool --chip esp32p4 merge-bin --pad-to-size 16MB -o "$W/p4.bin" @flash_args) > "$W/merge.log" 2>&1
FW="${PN_C6_BUILD:-$HOME/esp/pisen-next-build/fw-c6}"; C6="$W/blank.bin"
python -c "open('$C6', 'wb').write(b'\xff' * 0x400000)"
if [[ "${1:-}" == 不通 ]]; then
  C6="$W/good.bin"; (cd "$FW" && python -m esptool --chip esp32c6 merge-bin --pad-to-size 4MB -o "$C6" @flash_args) >> "$W/merge.log" 2>&1
fi

U1=39741; U0=39742; CB=39743; CR=39744; CP=39745; S="$W/hosted.sock"; rm -f "$S" "$W/run.log"; : > "$W/p4.log"      # 路径不能超过 104 个字符，这是 macOS 的上限
PIDS=(); trap 'kill $PIDS 2>/dev/null' EXIT
"$EMU" --chip esp32c6 --firmware "$C6" --strap-mode 0x02 --uart-tcp 127.0.0.1:$U0 --control-tcp 127.0.0.1:$CB \
  --timeout 900s --log-color never > "$W/burn.log" 2>&1 & PIDS+=$!
"$EMU" --chip esp32c6 --firmware "$C6" --elf "$FW/pisen_next_c6.elf" --hosted "bridge:slave:$S" \
  --net "user,net=10.0.2.0/24" --control-tcp 127.0.0.1:$CR --timeout 900s --log-color never \
  > >(grep -av --line-buffered "^invalid header" > "$W/run.log") 2>&1 & PIDS+=$!      # 空片的 ROM 会一直刷这一句
until grep -aq "slave listening" "$W/run.log" 2>/dev/null; do sleep 0.2; done            # 从机先听着，主机才连得上
python "$HERE/emu_wire.py" $U1 $U0 $CB $CR $CP "$W/p4.log" "$W" "${1:-不捣乱}" > "$W/wire.log" 2>&1 & PIDS+=$!
"$EMU" --chip esp32p4 --firmware "$W/p4.bin" --elf "$B/c6flash_test.elf" --psram-size 32M --hosted "bridge:host:$S" --hosted-reset-gpio 15 \
  --uart1-tcp 127.0.0.1:$U1 --control-tcp 127.0.0.1:$CP --timeout 800s --exit-on "C6FLASH-DONE" --log-color never > "$W/p4.log" 2>&1 || true
cat "$W/wire.log"
grep -aE "^(\[过|\[没过|  |C6FLASH-DONE)|c6flash:|panic|Guru|abort\(\)|assert" "$W/p4.log" | grep -v "^   [━┏┗ ╻╹]" | cut -c1-220
grep -aq "^C6FLASH-DONE 过 [0-9]* 没过 0" "$W/p4.log"
