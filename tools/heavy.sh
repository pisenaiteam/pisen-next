#!/bin/zsh
# 给重的构建排队：同时最多 PN_HEAVY_SLOTS 个（默认 2）。用法：tools/heavy.sh <命令…>
# 持有者被杀掉时，锁会在下一次有人来排队时自动清掉。
set -u
D="${TMPDIR:-/tmp}/pisen-next-heavy"; mkdir -p "$D"
N="${PN_HEAVY_SLOTS:-2}"
while true; do
  for i in $(seq 1 "$N"); do
    L="$D/slot$i"
    if mkdir "$L" 2>/dev/null; then
      echo $$ > "$L/pid"
      trap 'rm -rf "$L"' EXIT INT TERM
      "$@"; exit $?
    fi
    P="$(cat "$L/pid" 2>/dev/null || echo)"
    if [[ -n "$P" ]] && ! kill -0 "$P" 2>/dev/null; then rm -rf "$L"; fi
  done
  sleep 3
done
