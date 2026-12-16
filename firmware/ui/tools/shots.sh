#!/bin/zsh
# 一条命令截图。用法：
#   tools/shots.sh                 全部场景 → ~/esp/pisen-next-build/ui-shots/
#   tools/shots.sh home_ card_     只截名字以这些开头的
#   tools/shots.sh --list          列出场景
#   tools/shots.sh --soak [次数]   地址检查版，连续切页看内存（默认 200 次）
#   tools/shots.sh --asan [前缀…]  地址检查版截图（输出到 ui-shots-asan/，别和正常图混）
# 几个人同时用：各自设 PN_TAG=自己的名字，编译目录就分开了。
set -eu
UI="${0:A:h:h}"
B0="$HOME/esp/pisen-next-build"
TAG="${PN_TAG:-ui_base}"
OUT="${PN_SHOTS:-$B0/ui-shots}"
asan=0; args=()
case "${1:-}" in
  --asan) asan=1; shift; OUT="$B0/ui-shots-asan"; args=("$@");;
  --soak) asan=1; shift; args=(-n "${1:-200}");;
  --list) args=(-l);;
  *) args=("$@");;
esac
B="$B0/$TAG-shot"; [[ $asan = 1 ]] && B="$B-asan"
cmake -S "$UI/tools/shot" -B "$B" -G Ninja -DPN_ASAN=$asan > "$B.cfg.log" 2>&1 || { tail -30 "$B.cfg.log"; exit 1; }
cmake --build "$B" -j6 > "$B.log" 2>&1 || { grep -E "error|warning:|undefined|ld:" "$B.log" | head -40; echo "没编过，全部输出在 $B.log"; exit 1; }
mkdir -p "$OUT"
ASAN_OPTIONS=detect_leaks=0 "$B/shot" -f "$UI/fonts" -o "$OUT" "${args[@]}"
