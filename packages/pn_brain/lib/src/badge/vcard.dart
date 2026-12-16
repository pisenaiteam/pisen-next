/// 存进通讯录用的文件。vCard 3.0（RFC 2426），苹果和安卓自带的通讯录都认这一版。
/// 写法和云端给对方下载的那份一样（cloud/lib/src/badge_page.dart）。
library;

import 'dart:convert';

/// 一行最多多少字节，多的折到下一行（RFC 2425 第 5.8.1 节）。
const int _kLine = 75;

String vcard({
  required String name,
  String org = '',
  String title = '',
  String phone = '',
  String email = '',
  String note = '',
}) => [
  'BEGIN:VCARD',
  'VERSION:3.0',
  // 中文名不分姓和名，整个放进「姓」，两边显示出来都对。
  'N:${_esc(name)};;;;',
  'FN:${_esc(name)}',
  if (org.isNotEmpty) 'ORG:${_esc(org)}',
  if (title.isNotEmpty) 'TITLE:${_esc(title)}',
  if (phone.isNotEmpty) 'TEL;TYPE=CELL:${_esc(phone)}',
  if (email.isNotEmpty) 'EMAIL;TYPE=INTERNET:${_esc(email)}',
  if (note.isNotEmpty) 'NOTE:${_esc(note)}',
  'END:VCARD',
].map((l) => '${_fold(l)}\r\n').join();

/// 反斜杠、逗号、分号、换行有特别的意思。别人填的内容不转，就能多塞出一行来。
String _esc(String s) =>
    s.replaceAllMapped(RegExp(r'[\\,;]'), (m) => '\\${m[0]}').replaceAll(RegExp(r'\r\n|\r|\n'), r'\n');

/// 续行开头加一个空格。不能从一个汉字中间切开。
String _fold(String s) {
  final out = StringBuffer();
  var n = 0;
  for (final r in s.runes) {
    final c = String.fromCharCode(r), w = utf8.encode(c).length;
    if (n + w > _kLine) {
      out.write('\r\n ');
      n = 1;
    }
    out.write(c);
    n += w;
  }
  return '$out';
}
