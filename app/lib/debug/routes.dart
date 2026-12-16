/// 能力调试页，只在开发版出现（见 app/dev.dart）。每一页都能手动触发一种手机能力，
/// 看到原始结果，给真机验证用。结果里的号码只留后 4 位，密钥不显示。
library;

import 'package:flutter/widgets.dart';

import '../app/page_spec.dart';
import 'ble.dart';
import 'gallery.dart';
import 'pages.dart';
import 'wires.dart';

const List<PageSpec> debugPages = [
  PageSpec('/debug', '能力调试', back: '设备', build: _index),
  PageSpec('/debug/ble', '蓝牙', back: '能力调试', build: _ble),
  PageSpec('/debug/perms', '权限', back: '能力调试', build: _perms),
  PageSpec('/debug/vault', '钥匙串', back: '能力调试', build: _vault),
  PageSpec('/debug/calendar', '日历', back: '能力调试', build: _calendar),
  PageSpec('/debug/place', '定位和联网', back: '能力调试', build: _place),
  PageSpec('/debug/notes', '通知', back: '能力调试', build: _notes),
  PageSpec('/debug/open', '打开别的 App', back: '能力调试', build: _open),
  PageSpec('/debug/phone', '电话', back: '能力调试', build: _phone),
  PageSpec('/debug/audio', '放音', back: '能力调试', build: _audio),
  PageSpec('/debug/scan', '扫码', back: '能力调试', build: _scan),
  PageSpec('/debug/usb', 'USB 串口', back: '能力调试', build: _usb),
  PageSpec('/debug/background', '后台', back: '能力调试', build: _background),
  PageSpec('/debug/design', '设计系统', back: '能力调试', build: _design),
];

Widget _index(BuildContext c, Map<String, String> a) => const DebugIndexPage(debugPages);
Widget _ble(BuildContext c, Map<String, String> a) => const BleDebugPage();
Widget _perms(BuildContext c, Map<String, String> a) => const PermsDebugPage();
Widget _vault(BuildContext c, Map<String, String> a) => const VaultDebugPage();
Widget _calendar(BuildContext c, Map<String, String> a) => const CalendarDebugPage();
Widget _place(BuildContext c, Map<String, String> a) => const PlaceDebugPage();
Widget _notes(BuildContext c, Map<String, String> a) => const NotesDebugPage();
Widget _open(BuildContext c, Map<String, String> a) => const OpenDebugPage();
Widget _phone(BuildContext c, Map<String, String> a) => const PhoneDebugPage();
Widget _audio(BuildContext c, Map<String, String> a) => const AudioDebugPage();
Widget _scan(BuildContext c, Map<String, String> a) => const ScanDebugPage();
Widget _usb(BuildContext c, Map<String, String> a) => const UsbDebugPage();
Widget _background(BuildContext c, Map<String, String> a) => const BackgroundDebugPage();
Widget _design(BuildContext c, Map<String, String> a) => const GalleryPage();
