#!/bin/zsh
# 一条命令跑完全部检查，最后给一张表。用法：
#   tools/check_all.sh            生成物、固件宿主测试、Dart 包、App
#   tools/check_all.sh fw         另外整编两颗芯片的固件（各要几分钟）
#   tools/check_all.sh app        另外编三个平台的 App（iPhone 只查能不能编过）
#   tools/check_all.sh e2e        另外跑「真固件核心 + 真 App 大脑」的端到端测试
#   tools/check_all.sh all        全部
# 每一步的完整输出在 ~/esp/pisen-next-build/check/<步骤>.log。有一步没过就返回 1，但会把后面的跑完。
set -u
ROOT="${0:A:h:h}"; OUT="$HOME/esp/pisen-next-build/check"; mkdir -p "$OUT"
FL="${PN_FLUTTER:-$HOME/development/flutter/bin}"; WANT=" ${*:-} "
typeset -a ROWS; BAD=0

# step 名字 目录 命令…
step() {
  local name="$1" dir="$2"; shift 2
  local log="$OUT/${name//\//_}.log" t0=$SECONDS
  if [[ ! -d "$dir" ]]; then BAD=1; ROWS+=("缺目录 ✗  ${name}  $dir"); echo "${ROWS[-1]}"; return; fi
  if (cd "$dir" && "$@") > "$log" 2>&1; then
    # 把测试数带出来，方便看是不是漏跑了
    local n="$(grep -aoE '([0-9]+ tests? passed|\+[0-9]+(: All tests passed| ~[0-9]+: All (other )?tests passed)|[0-9]+% tests passed.*out of [0-9]+|No issues found|Ran [0-9]+ tests)' "$log" | tail -1)"
    ROWS+=("过      ${name}  $((SECONDS - t0))s  ${n}")
  else
    BAD=1; ROWS+=("没过 ✗  ${name}  $((SECONDS - t0))s  看 ${log}")
  fi
  echo "${ROWS[-1]}"
}
want() { [[ "$WANT" == *" $1 "* || "$WANT" == *" all "* ]]; }

# 样本里的签名和加密要用 cryptography 包来验，IDF 的 Python 里有；没有就退回系统的，只验得了一部分
PYX="${PN_IDF_TOOLS:-$HOME/esp/tools-mosaico-v6.1}/python_env/idf6.1_py3.11_env/bin/python"; [[ -x "$PYX" ]] || PYX=python3

step 协议生成物 "$ROOT" python3 protocol/gen.py --check
step 自检生成物 "$ROOT" python3 protocol/gen_diag.py --check
step 样本核对   "$ROOT" "$PYX" -I protocol/fixtures/verify.py
step 差距表和用例 "$ROOT" python3 tools/check_docs.py
step 发布检查测试 "$ROOT" python3 -B tools/test_release_check.py
step 升级包工具 "$ROOT" "$PYX" -I tools/test_pn_pack.py
step 引脚生成物 "$ROOT" python3 firmware/tools/gen_pins.py --check
step 固件静态检查 "$ROOT" python3 firmware/tools/check_fw.py
step 固件宿主测试 "$ROOT" tools/host_test.sh
for p in pn_protocol pn_services pn_callcore pn_brain; do
  step "$p/静态" "$ROOT/packages/$p" "$FL/dart" analyze
  step "$p/测试" "$ROOT/packages/$p" "$FL/dart" test -j 4
done
if [[ -f "$ROOT/cloud/pubspec.yaml" ]]; then
  step cloud/静态 "$ROOT/cloud" "$FL/dart" analyze
  step cloud/测试 "$ROOT/cloud" "$FL/dart" test -j 4
fi
step app/静态 "$ROOT/app" "$FL/flutter" analyze
step app/测试 "$ROOT/app" "$FL/flutter" test -j 4
if want e2e; then
  step 模拟器 "$ROOT" env PN_SIM_STRICT=ON tools/sim.sh build
  step 端到端静态 "$ROOT/packages/pn_e2e" "$FL/dart" analyze
  step 端到端 "$ROOT/packages/pn_e2e" "$FL/dart" test -j 1
fi
if want app; then
  # 装在别处就先自己设好这三个
  export ANDROID_HOME="${ANDROID_HOME:-$HOME/.cache/backclip-android/sdk}" GRADLE_USER_HOME="${GRADLE_USER_HOME:-$HOME/.cache/backclip-android/gradle}"
  export JAVA_HOME="${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}"
  step app/macOS  "$ROOT/app" "$ROOT/tools/heavy.sh" "$FL/flutter" build macos --debug
  step app/安卓   "$ROOT/app" "$ROOT/tools/heavy.sh" "$FL/flutter" build apk --debug
  step app/iPhone "$ROOT" tools/heavy.sh tools/ios_check.sh
fi
if want fw; then
  step 固件/c6 "$ROOT" tools/fw_build.sh c6
  step 固件/p4 "$ROOT" tools/fw_build.sh p4
fi
echo; echo "—— 结果 ——"; printf '%s\n' "${ROWS[@]}"
exit $BAD
