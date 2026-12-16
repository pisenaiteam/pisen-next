#!/bin/zsh
# iPhone 版能不能编过、能不能链接。给没装「iOS 平台组件」的电脑用：flutter build ios 这时会停在「iOS xx is not installed」。
# 做法：在副本里按工程目标直接编，跳过要那个组件才能处理的启动图和图标。只证明代码没问题，出来的东西装不到手机上。
# 用法：tools/ios_check.sh
set -e -o pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$HOME/esp/pisen-next-build/ios-chk"
FL="${PN_FLUTTER:-$HOME/development/flutter/bin}"
export PATH="$FL:$PATH"

mkdir -p "$B/sym/Release-iphoneos"
for d in app packages; do
  rsync -a --delete --exclude build --exclude .dart_tool --exclude .gradle --exclude ephemeral --exclude Generated.xcconfig "$ROOT/$d" "$B/"
done
cd "$B/app"
flutter pub get --offline > "$B/pub.log" 2>&1 || flutter pub get > "$B/pub.log" 2>&1

# 平时由 Xcode 方案的预处理步骤放进来；按目标编不跑那一步，插件会找不到 Flutter.h。引擎没下载过就先下
E="$FL/cache/artifacts/engine/ios-release/Flutter.xcframework/ios-arm64/Flutter.framework"
[[ -d "$E" ]] || flutter precache --ios
rsync -a --delete "$E" "$B/sym/Release-iphoneos/"

cd ios
if xcodebuild -project Runner.xcodeproj -target Runner -sdk iphoneos -configuration Release \
    CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO 'EXCLUDED_SOURCE_FILE_NAMES=*.storyboard *.xcassets' \
    SYMROOT="$B/sym" OBJROOT="$B/obj" COMPILER_INDEX_STORE_ENABLE=NO > "$B/xcode.log" 2>&1; then
  echo "iPhone 版编过了，没编图标和启动图（$(du -sh "$B/sym/Release-iphoneos/Runner.app" | cut -f1 | tr -d ' ')）"
else
  grep -E "error:|BUILD FAILED" "$B/xcode.log" | sort -u | head -20
  echo "iPhone 版没编过，全部输出在 $B/xcode.log"
  exit 1
fi
