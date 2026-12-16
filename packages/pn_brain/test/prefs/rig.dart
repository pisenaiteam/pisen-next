/// 偏好测试共用：装好真偏好模块的假世界，一张会记账的假地图，一个读 ZIP 的小工具。
library;

import 'dart:convert';
import 'dart:io' show ZLibDecoder;
import 'dart:typed_data';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/prefs/prefs.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

class Rig {
  Rig(
    this.t, {
    Map<String, String> files = const {},
    Rig? from,
    bool locked = false,
    List<BrainModule> Function(Kernel k)? others,
  }) : w = FakeWorld(at: from?.w.now(), real: {'cloud', 'todos'}) {
    w.k
      ..cloud = w.cloud
      ..todos = w.todos;
    if (from != null) w.store.files.addAll(from.w.store.files);
    for (final e in files.entries) {
      w.store.files[e.key] = utf8.encode(e.value);
    }
    w.store.locked = locked;
    m = PrefsModule(w.k);
    w.k.modules.addAll([m, ...?others?.call(w.k)]);
    for (final x in w.k.modules) {
      x.start();
      t.flushMicrotasks();
    }
  }

  final FakeAsync t;
  final FakeWorld w;
  late final PrefsModule m;

  Prefs get prefs => w.k.prefs.value;

  Rig restart() {
    m.stop();
    t.flushMicrotasks();
    return Rig(t, from: this);
  }

  V run<V>(Future<V> Function() f, {int seconds = 2}) {
    V? v;
    Object? err;
    var done = false;
    () async {
      try {
        v = await f();
      } on Object catch (e) {
        err = e;
      }
      done = true;
    }();
    t.flushMicrotasks();
    for (var i = 0; i < seconds * 100 && !done; i++) {
      t.elapse(const Duration(milliseconds: 10));
    }
    if (!done) throw StateError('没办完');
    if (err != null) throw err!;
    return v as V;
  }

  BrainError fail(Future<Object?> Function() f, {int seconds = 2}) {
    try {
      run(f, seconds: seconds);
    } on BrainError catch (e) {
      return e;
    }
    throw StateError('应该报错，却成功了');
  }

  void save(Prefs p) => run(() => m.save(p));
}

/// 记下每次在哪个城市搜的什么，按城市给结果。
class AskMap extends FakeMap {
  final asked = <(String, String)>[];
  final found = <String, List<Place>>{};
  final failIn = <String, ServiceException>{};
  @override
  Future<List<Place>> search(String keywords, {String city = '', Place? near}) async {
    asked.add((keywords, city));
    if (fail ?? failIn[city] case final e?) throw e;
    return found[city] ?? const [];
  }
}

typedef ZipFile = ({String name, Uint8List data, DateTime at, int method});

/// 照目录把每个文件解出来，两份开头、校验都对一遍。
({List<ZipFile> files, String note}) unzip(Uint8List b) {
  final d = ByteData.sublistView(b);
  int u16(int at) => d.getUint16(at, Endian.little);
  int u32(int at) => d.getUint32(at, Endian.little);
  var end = b.length - 22;
  while (u32(end) != 0x06054b50) {
    end--;
  }
  final n = u16(end + 10), size = u32(end + 12), index = u32(end + 16);
  final whole = u16(end + 8) == n && index + size == end && end + 22 + u16(end + 20) == b.length;
  if (!whole) throw StateError('目录不对');
  final files = <ZipFile>[];
  var at = index;
  for (var i = 0; i < n; i++) {
    if (u32(at) != 0x02014b50) throw StateError('第 $i 条目录不对');
    final method = u16(at + 10), time = u16(at + 12), date = u16(at + 14);
    final crc = u32(at + 16),
        packed = u32(at + 20),
        full = u32(at + 24),
        name = u16(at + 28),
        from = u32(at + 42);
    if (u32(from) != 0x04034b50) throw StateError('第 $i 个文件的开头不对');
    for (var k = 0; k < 26; k++) {
      if (b[from + 4 + k] != b[at + 6 + k]) throw StateError('两份开头不一样');
    }
    if (u16(at + 8) & 0x0800 == 0) throw StateError('文件名没说是 UTF-8');
    final raw = b.sublist(from + 30 + name, from + 30 + name + packed);
    final data = method == 8 ? Uint8List.fromList(ZLibDecoder(raw: true).convert(raw)) : raw;
    if (data.length != full || crc32(data) != crc) throw StateError('第 $i 个文件解出来不对');
    files.add((
      name: utf8.decode(b.sublist(at + 46, at + 46 + name)),
      data: data,
      at: DateTime(
        (date >> 9) + 1980,
        date >> 5 & 15,
        date & 31,
        time >> 11,
        time >> 5 & 63,
        (time & 31) * 2,
      ),
      method: method,
    ));
    at += 46 + name;
  }
  return (files: files, note: utf8.decode(b.sublist(end + 22)));
}
