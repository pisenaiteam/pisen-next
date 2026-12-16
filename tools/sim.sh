#!/bin/zsh
# 电脑模拟器：编译、启动、跑测试。怎么用见 docs/09-模拟器.md。
#   tools/sim.sh [版本] [做什么] [后面的参数…]
#   版本：asan（默认，带地址检查和未定义行为检查）  fast（不带检查，跑得快）  tsan（查线程）
#   做什么：
#     run    编好、启动、打印面板网址（默认）。参数原样给 pn_sim，例：tools/sim.sh run --data ~/另一台 --onboard
#     build  只编。程序在 ~/esp/pisen-next-build/sim/<版本>/pn_sim
#     test   编好、跑测试。参数是测试名，不写就全跑，例：tools/sim.sh test test_platform.Ble
#   哪个模块写到一半编不过，先用假的顶上：PN_SIM_SKIP='call;serve/pn_ai' tools/sim.sh
#   发布前确认一个都没顶：PN_SIM_STRICT=ON tools/sim.sh build
set -eu
ROOT="${0:A:h:h}"
KIND=asan; [[ "${1:-}" == (asan|fast|tsan) ]] && { KIND="$1"; shift; }
DO=run; [[ "${1:-}" == (run|build|test) ]] && { DO="$1"; shift; }
B="$HOME/esp/pisen-next-build/sim/$KIND"; mkdir -p "$B"
case "$KIND" in
  asan) OPT=(-DCMAKE_BUILD_TYPE=Debug -DPN_SIM_SAN=address,undefined);;
  fast) OPT=(-DCMAKE_BUILD_TYPE=Release -DPN_SIM_SAN=);;
  tsan) OPT=(-DCMAKE_BUILD_TYPE=Debug -DPN_SIM_SAN=thread);;
esac

cmake -S "$ROOT/firmware/sim" -B "$B" -G Ninja "${OPT[@]}" -DPN_SIM_SKIP="${PN_SIM_SKIP:-}" -DPN_SIM_STRICT="${PN_SIM_STRICT:-OFF}" > "$B.cfg.log" 2>&1 || { tail -30 "$B.cfg.log"; exit 1; }
grep "顶着" "$B.cfg.log" || true
cmake --build "$B" -j4 > "$B.log" 2>&1 || { grep -E "error|Undefined|referenced from|^  \"_" "$B.log" | head -40; echo "没编过，日志 $B.log"; exit 1; }
[[ "$DO" == build ]] && { echo "编好了：$B/pn_sim"; exit 0; }

if [[ "$DO" == test ]]; then
  cd "$ROOT/firmware/sim/test"
  export PN_SIM_BIN="$B/pn_sim" PYTHONDONTWRITEBYTECODE=1
  [[ $# -eq 0 ]] && set -- test_platform test_flows test_monkey
  exec python3 -m unittest -v "$@"
fi

[[ " $* " == *" --data"* ]] || set -- --data "$HOME/esp/pisen-next-build/sim/device" "$@"
# 每次开机、重启、关机它都打一行 JSON；这里翻成人看的
"$B/pn_sim" --die-with-parent "$@" | while IFS= read -r L; do
  get() { print -r -- "$L" | sed -nE "s/.*\"$1\":\"?([^\",}]*).*/\1/p"; }
  echo "面板    http://127.0.0.1:$(get http)/    （$(get power)，Ctrl-C 退出）"
  echo "App     flutter run -d macos --dart-define=PN_SIM=127.0.0.1:$(get ble)"
  echo "USB     $(get data)/usb    数据 $(get data)"
done
