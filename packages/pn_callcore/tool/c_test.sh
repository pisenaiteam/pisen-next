#!/bin/sh
# 编译并运行 C 侧测试（asan + ubsan）。用法：tool/c_test.sh [输出目录] [只跑的测试名…]
# 不带参数时输出到 .dart_tool/c_test（已被 gitignore）。dart test 里的 c_tests_test.dart 也是跑这个脚本。
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$here/.dart_tool/c_test}
[ $# -gt 0 ] && shift
mkdir -p "$out"
CC=${CC:-cc}
san="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all"
inc="-I$here/src -I$here/src/third_party/cJSON -I$here/test/c"
flags="-std=c11 -g -O1 -DCJSON_NESTING_LIMIT=32 $san $inc"
objs=
# 第三方代码不套自己的警告等级
$CC $flags -Wno-deprecated-declarations -c "$here/src/third_party/cJSON/cJSON.c" -o "$out/cJSON.o"
for f in "$here"/src/*.c; do
    o="$out/$(basename "$f" .c).o"
    $CC $flags -Wall -Wextra -Werror -c "$f" -o "$o"
    objs="$objs $o"
done
fail=0
for t in "$here"/test/c/*.c; do
    n=$(basename "$t" .c)
    if [ $# -gt 0 ]; then
        case " $* " in *" $n "*) ;; *) continue ;; esac
    fi
    $CC $flags -Wall -Wextra -Werror "$t" $objs "$out/cJSON.o" -lm -o "$out/$n"
    "$out/$n" || fail=1
done
exit $fail
