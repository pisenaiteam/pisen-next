#!/bin/zsh
# 编固件。用法：tools/fw_build.sh p4|c6 [额外的 idf.py 参数，默认 build]
#   产物在 ~/esp/pisen-next-build/fw-<芯片>[-$PN_BUILD_TAG]/，日志在同名 .log
#   PN_RELEASE=1 编正式版：再叠上 sdkconfig.release（见 docs/13），目录名带 -release。
#   多人同时编时用 PN_BUILD_TAG=名字 各用各的目录。源码树里不会留下 build/ 和 sdkconfig。
set -eu
HERE="${0:A:h}"; ROOT="${HERE:h}"
CHIP="${1:?用法：fw_build.sh p4|c6}"; shift
case "$CHIP" in p4) TARGET=esp32p4;; c6) TARGET=esp32c6;; *) echo "不认识的芯片 $CHIP"; exit 2;; esac
[[ "$ROOT" == *" "* ]] && { echo "路径里有空格，IDF 编不了。先跑 tools/sync.py 再到 ~/esp/pisen-next-src 里编"; exit 2; }
IDF="${PN_IDF:-$HOME/esp/idf-mosaico-v6.1}"
export IDF_TOOLS_PATH="${PN_IDF_TOOLS:-$HOME/esp/tools-mosaico-v6.1}"
B="$HOME/esp/pisen-next-build/fw-$CHIP${PN_RELEASE:+-release}${PN_BUILD_TAG:+-$PN_BUILD_TAG}"; mkdir -p "$B"
DEFAULTS="sdkconfig.defaults"
if [[ "$CHIP" == p4 && -n "${PN_RELEASE:-}" ]]; then
  # CMake accepts PN_C6_BUILD from the shell. A leftover lab path must not
  # override the matching release image, even in a reused build directory.
  C6_RELEASE="$HOME/esp/pisen-next-build/fw-c6-release${PN_BUILD_TAG:+-$PN_BUILD_TAG}"
  if [[ -n "${PN_C6_BUILD:-}" && "$PN_C6_BUILD" != "$C6_RELEASE" ]]; then
    echo "正式构建的 PN_C6_BUILD 必须指向 $C6_RELEASE"; exit 2
  fi
  export PN_C6_BUILD="$C6_RELEASE"
  python3 "$HERE/release_check.py" fw
  # Defaults do not replace cached sdkconfig entries. Never reuse a release config after a key change.
  CFG_ID="$(shasum -a 256 "$ROOT/firmware/p4/sdkconfig.release" | cut -c1-16)"
  B="$B-$CFG_ID"
  mkdir -p "$B"
fi
if [[ -n "${PN_DEV_LOCAL:-}" && "$CHIP" == p4 ]]; then
  [[ -z "${PN_RELEASE:-}" ]] || { echo "发布构建不能开启本机绑定"; exit 2; }
  B="$B-local"; mkdir -p "$B"
  echo CONFIG_PN_ALLOW_LOCAL_ISSUER=y > "$B/local.defaults"
  DEFAULTS+=";$B/local.defaults"
fi
[[ -n "${PN_RELEASE:-}" && -f "$ROOT/firmware/$CHIP/sdkconfig.release" ]] && DEFAULTS+=";sdkconfig.release"
LOG="$B.log"
# 编译缓存：大家各编各的目录，编的多半是同一份 IDF 源码，命中后一个文件从 6 秒变 0.4 秒。
# 没开缓存编过的目录不动它（一开就要整个重编）；正式版不用缓存，免得调试信息里混进别的目录。
if [[ -z "${PN_RELEASE:-}" ]] && command -v ccache >/dev/null \
   && { [[ ! -f "$B/CMakeCache.txt" ]] || grep -qE '^CCACHE_ENABLE:.*=(1|True|ON)$' "$B/CMakeCache.txt"; }; then
  export IDF_CCACHE_ENABLE=1 CCACHE_DIR="$HOME/esp/pisen-next-build/ccache" CCACHE_MAXSIZE=2G CCACHE_BASEDIR="$HOME/esp" CCACHE_NOHASHDIR=1
fi
run() {
  . "$IDF/export.sh" >/dev/null 2>&1
  cd "$ROOT/firmware/$CHIP"
  idf.py -B "$B" -DSDKCONFIG="$B/sdkconfig" -DSDKCONFIG_DEFAULTS="$DEFAULTS" -DIDF_TARGET="$TARGET" "$@"
}
[[ $# -eq 0 ]] && set -- build
if [[ "${PN_IN_HEAVY:-}" != 1 ]]; then PN_IN_HEAVY=1 exec "$HERE/heavy.sh" "$0" "$CHIP" "$@"; fi
if run "$@" > "$LOG" 2>&1; then
  if [[ "$CHIP" == p4 && -n "${PN_RELEASE:-}" && " $* " == *" build "* ]]; then
    python3 "$ROOT/firmware/tools/pack_c6img.py" --check "$B/c6img.bin" --c6 "$PN_C6_BUILD"
  fi
  grep -E "warning:" "$LOG" | sort | uniq -c | head -20 || true
  ls -l "$B"/*.bin 2>/dev/null | awk '{print $5, $NF}'; echo "通过，日志 $LOG"
else
  grep -nE "error:|Error|undefined reference|FAILED" "$LOG" | head -40; echo "失败，日志 $LOG"; exit 1
fi
