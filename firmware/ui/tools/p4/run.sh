#!/bin/zsh
# 用 P4 的工具链编一遍，在官方仿真器里跑一遍，把画面存成图，再和 Mac 上截的逐张比。
# 用法：tools/p4/run.sh        先跑过 tools/shots.sh 才有得比
#   产物在 ~/esp/pisen-next-build/<PN_TAG>-p4/：emu.txt、shots/*.png。编出来的固件不许刷板子
# 仿真器不算 PSRAM 和图形加速的等待，时间只能当下限看。
set -eu
HERE="${0:A:h}"; FW="${HERE:h:h:h}"; B0="$HOME/esp/pisen-next-build"; B="$B0/${PN_TAG:-ui_base}-p4"; mkdir -p "$B/shots"
EMU="${PN_EMU:-$B0/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu}"
PY="$(command -v python3)"      # 比图要 numpy 和 PIL，IDF 自己那套 Python 里没有
export IDF_TOOLS_PATH="${PN_IDF_TOOLS:-$HOME/esp/tools-mosaico-v6.1}"
. "${PN_IDF:-$HOME/esp/idf-mosaico-v6.1}/export.sh" > /dev/null 2>&1
"$FW/../tools/heavy.sh" idf.py -C "$HERE" -B "$B" -DSDKCONFIG="$B/sdkconfig" -DIDF_TARGET=esp32p4 \
    "-DSDKCONFIG_DEFAULTS=$FW/p4/sdkconfig.defaults;sdkconfig.emu" build > "$B.log" 2>&1 \
    || { grep -nE "error:|Error|undefined reference|FAILED" "$B.log" | head -30; echo "没编过，日志 $B.log"; exit 1; }
cd "$B"
python -m esptool --chip esp32p4 merge-bin --pad-to-size 16MB -o merged.bin @flash_args > /dev/null
# 不用它的 --exit-on：1.5.0 拿它找结束标记时会把汉字从中间切断，自己先崩了（run.rs:1613）
"$EMU" --chip esp32p4 --firmware merged.bin --elf ui_test.elf --timeout "${PN_EMU_TIMEOUT:-3000s}" --log-color never > emu.log 2>&1 &
E=$!
trap 'kill $E 2> /dev/null || true' EXIT
while kill -0 $E 2> /dev/null && ! LC_ALL=C grep -aq "^UI-TEST-DONE" emu.log; do sleep 2; done
kill $E 2> /dev/null || true
wait $E 2> /dev/null || true
LC_ALL=C tr -d '\r' < emu.log > emu.txt
"$PY" "$HERE/shots.py" emu.txt shots "$B0/ui-shots"
grep -a "过\] \|^屏和\|^模型\|^挂\|^起界面\|^界面\|^栈\|^量\|^抄\|^切\|^UI-TEST\|  收到\|panic\|Guru\|abort()\|assert" emu.txt || true
grep -aq "^UI-TEST-DONE 不过 0" emu.txt
