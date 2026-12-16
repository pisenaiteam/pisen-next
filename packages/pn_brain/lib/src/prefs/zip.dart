/// 打一个 ZIP（PKWARE 的 APPNOTE 6.3 第 4.3 节）：文件名用 UTF-8，一个文件接一个文件，最后一份目录。
///
/// 写法上限是 65535 个文件、4 GB；手机上的内容离这两个数很远（见 pack.dart 的上限）。
library;

import 'dart:convert';
import 'dart:io' show ZLibEncoder;
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart' show crc32;

final class Zip {
  final _body = BytesBuilder(copy: false), _index = BytesBuilder(copy: false);

  int get count => _count;
  int _count = 0;

  /// [name] 用「/」分文件夹。[squeeze]：压一下。声音本来就是压过的，再压只会白费电。
  void add(String name, Uint8List data, DateTime at, {bool squeeze = false}) {
    final n = utf8.encode(name), small = squeeze ? ZLibEncoder(raw: true).convert(data) : data;
    final (how, body) = small.length < data.length ? (8, small) : (0, data);
    // 文件前面一份、目录里一份，这一段两边一样。
    final head = _pack([
      (2, 20), // 2.0 版就能解
      (2, 0x0800), // 文件名是 UTF-8
      (2, how),
      (2, at.hour << 11 | at.minute << 5 | at.second ~/ 2),
      (2, (at.year.clamp(1980, 2107) - 1980) << 9 | at.month << 5 | at.day),
      (4, crc32(data)),
      (4, body.length),
      (4, data.length),
      (2, n.length),
      (2, 0),
    ]);
    _index
      ..add(_pack([(4, 0x02014b50), (2, 0x0314)])) // 照 Unix 的规矩写权限
      ..add(head)
      ..add(_pack([(2, 0), (2, 0), (2, 0), (4, 0x81a40000), (4, _body.length)])) // 普通文件，自己能改、别人能读
      ..add(n);
    _body
      ..add(_pack([(4, 0x04034b50)]))
      ..add(head)
      ..add(n)
      ..add(body);
    _count++;
  }

  /// 收尾。[note] 写在压缩包自己的备注里。之后不能再加。
  Uint8List close(String note) {
    final at = _body.length, size = _index.length, n = utf8.encode(note);
    _body
      ..add(_index.takeBytes())
      ..add(
        _pack([(4, 0x06054b50), (2, 0), (2, 0), (2, _count), (2, _count), (4, size), (4, at), (2, n.length)]),
      )
      ..add(n);
    return _body.takeBytes();
  }

  /// （几个字节，数），低位在前。
  static Uint8List _pack(List<(int, int)> l) {
    final out = BytesBuilder();
    for (final (n, v) in l) {
      for (var i = 0; i < n; i++) {
        out.addByte(v >> (8 * i) & 0xff);
      }
    }
    return out.takeBytes();
  }
}
