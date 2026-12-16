# PISEN Next V3 · App 与嵌入式源码

2026-12-16 团队联调版。App 版本 0.1.0+1，固件版本 0.1.0。此版本供内部研发和验证使用，尚未完成实板验收和正式签名。

## 目录

| 目录 | 内容 |
| --- | --- |
| [app](app/) | Flutter 手机端、Android 与 Apple 原生适配、macOS 开发端 |
| [packages](packages/) | 业务核心、服务适配、电话对话引擎、协议库和端到端测试 |
| [firmware](firmware/) | ESP32-P4 主控、ESP32-C6 无线、C 核心、LVGL 界面、宿主测试与模拟器 |
| [protocol](protocol/) | 协议定义、诊断表、生成器和固定测试样本 |
| [tools](tools/) | 构建、验收检查、USB 与模拟器工具 |
| [cloud/docs](cloud/docs/) | App 需要的服务端接口说明。独立后端源码、部署配置和业务数据不在本次交付中 |
| [docs](docs/) | 设计文档、验收清单、[联调说明](docs/14-联调交接.md)和[屏幕初始化记录](docs/15-屏幕初始化.md) |

请将整个目录解压至本机无空格路径，保留各子目录的相对位置。开发机备份、调研原档、原始日志和厂商工具链单独保管。文档中的历史路径、旧项目目录和内部调研编号仅供溯源。无需运行会覆盖文件的 `tools/sync.py`。

## 启动 App

本次使用 Flutter 3.47.6，Dart SDK 要求见各包的 pubspec.yaml。安装相应平台的 Android SDK / JDK 或 Xcode / CocoaPods。以下命令从仓库根目录执行。

```sh
cd app
flutter pub get
flutter analyze
flutter test
flutter devices
flutter run -d macos
```

连接 Android 设备后使用 `flutter run -d 设备编号`。iOS 安装需自行配置开发者签名。各平台插件注册文件、依赖、Gradle 包装器及本机配置由 Flutter 工具生成。本包不包含 APK 或量产固件。

## 编译固件

使用 ESP-IDF 6.1.0，需安装 P4 与 C6 工具链。以下为 macOS 的 zsh 示例。将两个环境变量换成实际安装目录。C6 要先编译，P4 的出厂镜像需要读取它。

```zsh
export PN_IDF="$HOME/esp/idf-mosaico-v6.1"
export PN_IDF_TOOLS="$HOME/esp/tools-mosaico-v6.1"
tools/fw_build.sh c6
tools/fw_build.sh p4
```

首次构建需下载 IDF 组件。默认产物在 `~/esp/pisen-next-build/` 下。当前未配置生产公钥。调试环境的本机签发实验版禁止用于量产。

## 验证

在根目录运行以下命令。宿主测试需 CMake、Ninja、C 编译器、OpenSSL、pkg-config、FreeType 和 LVGL 9.6.0。先编一次 P4 获取 LVGL，或将 `PN_LVGL_DIR` 指向本地 LVGL 9.6.0 源码目录。各 Dart 包单独测试前，在相应目录执行 `dart pub get`。

```sh
python3 protocol/gen.py --check
python3 protocol/gen_diag.py --check
python3 firmware/tools/gen_pins.py --check
python3 tools/check_docs.py
cmake -S firmware/host_tests -B build/host -G Ninja
cmake --build build/host -j 4
ctest --test-dir build/host --output-on-failure -j 4
python3 tools/release_check.py
```

发布检查预计会报告阻塞项。SD5207 已接入五条初始化命令，仍缺实际行场时序及 DSI 像素格式。主工程保留无屏模式。模拟屏参数不得用于实板。请按 [验收用例](docs/06-验收用例.md) 区分软件、真实服务和实板结果。

## 凭据与发布

`app/release.json` 仅含空字段。请把环境配置和正式签名材料留在受控环境。不要提交真实密钥、账号数据或可用于发布的配置。协议样本中的签名测试向量可由固定文本复现，仅供自动化测试，严禁拿来签发真实设备。保留第三方授权文件。
