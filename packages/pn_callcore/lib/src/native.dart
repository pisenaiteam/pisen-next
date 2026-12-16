import 'dart:convert';
import 'dart:ffi';

import 'package:ffi/ffi.dart';

import 'bindings.dart' as c;

typedef Json = Map<String, Object?>;

/// C 给的 JSON 字段是固定的；缺了或类型不对一律当空，不抛。
extension JsonRead on Json {
  String str(String k) => this[k] is String ? this[k]! as String : '';
  int whole(String k) => this[k] is num ? (this[k]! as num).toInt() : 0;
  bool yes(String k) => this[k] == true;
  Duration ms(String k) => Duration(milliseconds: whole(k));

  /// 纪元秒；0 = 没有
  DateTime? at(String k) => whole(k) > 0 ? DateTime.fromMillisecondsSinceEpoch(whole(k) * 1000) : null;
  List<Json> maps(String k) => [for (final e in this[k] as List<Object?>? ?? const []) ?e as Json?];
  List<String> texts(String k) => [for (final e in this[k] as List<Object?>? ?? const []) ?e as String?];
}

/// C 那边不收：[code] 是 `bad_field:<字段>`、`too_long:<字段>`、`not_found`、`full` 这种，给程序看的，不是界面文案。
final class CoreError implements Exception {
  const CoreError(this.code);
  final String code;

  @override
  String toString() => 'CoreError($code)';
}

/// 喂给 C 的 JSON。半个表情（代理对缺了一半，流式切断时会有）jsonEncode 写成 `\ud83d`，C 那边的解析器整条都不收：换成 U+FFFD。
String toText(Json j) {
  final t = jsonEncode(j);
  return t.contains(r'\ud') ? jsonEncode(_whole(j)) : t;
}

Object? _whole(Object? v) => switch (v) {
  final String s => String.fromCharCodes([for (final r in s.runes) r >= 0xD800 && r < 0xE000 ? 0xFFFD : r]),
  final List<Object?> l => [for (final e in l) _whole(e)],
  final Map<String, Object?> m => {for (final e in m.entries) e.key: _whole(e.value)},
  _ => v,
};

/// src/pn_callcore.h 的 PN_ERR_N
const int errCap = 48;

/// 取走 C 给的一段字并放掉；NULL 返回 null。
String? takeText(Pointer<Utf8> p) {
  if (p == nullptr) return null;
  try {
    return peekText(p);
  } finally {
    c.free(p.cast());
  }
}

String peekText(Pointer<Utf8> p) => utf8.decode(p.cast<Uint8>().asTypedList(p.length), allowMalformed: true);

/// 新建一个句柄；建不出来抛 [CoreError]。
Pointer<Void> create(String? text, Pointer<Void> Function(Pointer<Utf8> text, Pointer<Utf8> err) make) {
  return using((arena) {
    final err = arena<Uint8>(errCap).cast<Utf8>();
    final p = make(text == null ? nullptr : text.toNativeUtf8(allocator: arena), err);
    if (p == nullptr) throw CoreError(peekText(err));
    return p;
  });
}

int epochOf(DateTime? t) => t == null ? 0 : t.millisecondsSinceEpoch ~/ 1000;
