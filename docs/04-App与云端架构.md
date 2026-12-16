# 04 App 与云端架构

日期：2026-12-16。对象：写 Dart 包、App、云端的人。先读 [01](01-架构与决策.md) 和 [02](02-协议.md)。

## 1. 包的边界

```
app（Flutter）──► pn_brain ──► pn_services（外部服务）
      │              ├───────► pn_protocol（和背夹说话）
      │              └───────► pn_callcore（电话对话规则，C + FFI）
cloud（Dart 服务端）─► pn_protocol、pn_services、pn_callcore
pn_services ─► pn_protocol（只借它的 Ogg Opus 拆装、SHA-256、随机数）
```

| 包 | 装什么 | 不许有 |
| --- | --- | --- |
| `packages/pn_protocol` | 生成的消息类、分帧、请求应答和重发、会话校验、绑定流程、签名字节、传文件、语音切包；线路：TCP、局域网加密、USB 串口编解码 | Flutter、平台插件、业务规则 |
| `packages/pn_services` | `src/api.dart` 里的接口（契约）和各家实现、MCP 客户端、OAuth、配置和测试按钮、出错文案 | Flutter、业务规则 |
| `packages/pn_callcore` | 电话对话规则的 C 代码、FFI 绑定、Dart 封装 | Flutter、网络 |
| `packages/pn_brain` | 全部业务：同步、推送卡、语音办事、打车、比价、入会、听记流水线、待办主库、名片、电话编排、设备管理、埋点诊断。对外只给状态流和命令 | Flutter、平台插件 |
| `app` | 界面；平台能力的实现：蓝牙线路、钥匙串、手机日历、定位、通知、打开别的 App、安卓接打电话 | 业务规则。页面里不许直接调外部服务 |
| `cloud` | 绑定签发、名片页、比价中转、升级清单、自检上报、电话中继 | 用户的长期 key |

为什么把业务放进纯 Dart 包：不开 Flutter、不装手机就能用 `dart test` 把「真业务代码 + 真固件核心（模拟器）」连起来跑端到端测试。

## 2. 契约文件

- `packages/pn_protocol/lib/src/gen/messages.g.dart`：生成物，不要手改。
- `packages/pn_protocol/lib/src/link.dart`：线路抽象。
- `packages/pn_services/lib/src/api.dart`：外部服务接口。
- `packages/pn_brain/lib/src/host.dart`：业务要用到的手机能力（由 App 或测试实现）。

改契约要在 `docs/契约变更.md` 记一行：日期、改了什么、影响谁。

## 3. 密钥

- 长期密钥只存在 `SecretVault`：iOS、macOS 用钥匙串（首次解锁后可用、仅本机），安卓用系统密钥库加密。不写普通设置，不进日志，不发给背夹。
- 批量导入格式 `pisen-next.provision/1` 见调研 02 §5.5；空字符串表示不改。导入成功后提示删掉原文件。
- 界面只显示后 4 位。

## 4. 没有云端时

`pn_brain` 里有两种签发方：`HttpCloud`（云端服务）和 `LocalCloud`（本机生成 P-256 钥匙，kid 255）。两者实现同一个接口，绑定流程不变。
没有云端时少这些：换手机时不用旧手机确认、名片网页、飞猪和同程比价、升级清单自动检查、电话云端代接。其余功能都能用。

## 5. 依赖版本

| 包 | 版本 | 说明 |
| --- | --- | --- |
| Flutter / Dart | 3.47.6 / 3.13.5 | `~/development/flutter/bin` |
| flutter_blue_plus | **1.36.8，锁死** | 2.x 起是商业许可 |
| 其余 | 用当前稳定版，只选 MIT、BSD、Apache-2.0 | 加依赖前写清楚用途，能不加就不加 |

## 6. 端到端测试怎么跑

`firmware/sim` 编出 `pn_sim`（无窗口模式），监听两个本机端口：一个当蓝牙（第 02 号文档第 9 节的 TCP），一个当遥控器（按键、点屏、时间快进、断线、断电、读当前界面）。`packages/pn_brain/test/e2e/` 起一个 `pn_sim`，用真的 `Brain` 连上去跑业务。
外部服务一律用假实现；真接口另有一组默认跳过的测试，要设环境变量才跑，永远不下单、不付款。
