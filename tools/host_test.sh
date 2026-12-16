#!/bin/zsh
# 宿主测试。用法：tools/host_test.sh [子目录…]   不写就全跑。例：tools/host_test.sh c6 core
set -eu
ROOT="${0:A:h:h}"
TAG="${(j:-:)@:-all}"; B="$HOME/esp/pisen-next-build/host-${TAG//;/-}"
[[ $# -gt 0 ]] && export PN_ONLY="${(j:;:)@}"
cmake -S "$ROOT/firmware/host_tests" -B "$B" -G Ninja -DPN_ONLY="${PN_ONLY:-}" -DOPENSSL_ROOT_DIR="${OPENSSL_ROOT_DIR:-/opt/homebrew/opt/openssl@3}" > "$B.cfg.log" 2>&1 || { tail -30 "$B.cfg.log"; exit 1; }
cmake --build "$B" -j4 2>&1 | grep -E "error|warning|FAILED|undefined" | grep -v "was built for newer version" | head -60 || true
cmake --build "$B" -j4 >/dev/null 2>&1 || { echo "没编过"; exit 1; }
ctest --test-dir "$B" --output-on-failure -j4
