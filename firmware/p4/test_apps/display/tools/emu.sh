#!/bin/zsh
# 在仿真器里把自检跑一遍，并把最后的画面存成图。用法：tools/emu.sh [假屏|低电]
#   不带参数 = 无屏模式；假屏 = 用一份编的屏参数走有屏那条路（触摸芯片由仿真器假扮，ELV 脉冲从 RMT 回环收回来数）；
#   低电 = 同上，但开机时不让点屏
#   产物在 ~/esp/pisen-next-build/plat_display-emu/：emu.log 和 png
set -eu
HERE="${0:A:h}"; APP="${HERE:h}"; HEAVY="${APP:h:h:h:h}/tools/heavy.sh"
B="$HOME/esp/pisen-next-build/plat_display-emu"; mkdir -p "$B"
EMU="$HOME/esp/pisen-next-build/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu"
export IDF_TOOLS_PATH="$HOME/esp/tools-mosaico-v6.1"; . "$HOME/esp/idf-mosaico-v6.1/export.sh" >/dev/null 2>&1
"$HEAVY" idf.py -C "$APP" -B "$B" -DSDKCONFIG="$B/sdkconfig" -DIDF_TARGET=esp32p4 \
    "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.emu" build > "$B.log" 2>&1 || { tail -30 "$B.log"; exit 1; }
cd "$B"
python -m esptool --chip esp32p4 merge-bin -o merged.bin @flash_args > /dev/null
ARG=(); NAME="${1:-无屏}"
typeset -A KEY=(假屏 y 低电 l)
[[ -n "${KEY[$NAME]:-}" ]] && ARG=(--inject-on "Calling app_main" --inject "$KEY[$NAME]" --rmt-loopback 0:4
    --i2c-dev "0:0x58,width=2,fill=0x00,reg=0xD005=0x0E,reg=0xD006=0x22,reg=0xD007=0xCA,reg=0xD008=0xCA")
"$EMU" --chip esp32p4 --firmware merged.bin --elf display_test.elf --timeout 260s --exit-on "CHECK END" $ARG > emu.log 2>&1 || true
LC_ALL=C tr -d '\r' < emu.log > emu.txt
grep -a "过\] \|^起动\|^屏：\|^画\|^内部\|^栈\|^关机前\|^自检完" emu.txt
python3 "$HERE/shot2png.py" emu.txt "$B/$NAME.png"
python3 "$HERE/check_sd5207.py" emu.txt "$NAME"
