import 'package:flutter/foundation.dart';

/// 开发版：带「能力调试」页。正式包默认没有；要在正式构建里带上，编译时加 `--dart-define=PN_DEV=true`。
const bool kDevBuild = bool.fromEnvironment('PN_DEV', defaultValue: !kReleaseMode);
