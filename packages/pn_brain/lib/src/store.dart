/// 手机上存业务数据的地方。模块只认 [Store]，不直接碰文件，测试才能快进时钟。
/// 密钥不许存这里，走 Host.vault。
library;

import 'dart:async';
import 'dart:collection';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

class StoreItem {
  const StoreItem(this.name, this.bytes, this.at);
  final String name;
  final int bytes;
  final DateTime at;
}

/// 名字写成「rec/r261216-1430-7f3a/seg_0001.opus」，只许字母、数字、点、减号、下划线和斜杠。
abstract interface class Store {
  /// 没有、内容坏了都返回 null，坏文件改名留着，方便查。
  /// **文件在、只是这会儿打不开**（手机刚开机还没解锁、同时开的文件太多）会抛错：不能当成「没有」，
  /// 不然接着一存就把用户的数据盖掉了。
  Future<Map<String, dynamic>?> json(String name);

  /// 连着写同一个名字时只落最后一次，合并掉的那几次也等到落盘，没写成一样会抛错。断电只会剩新的或旧的。
  Future<void> putJson(String name, Map<String, dynamic> v);

  /// 同 [json]：没有返回 null，打不开抛错。
  Future<Uint8List?> bytes(String name);
  Future<void> putBytes(String name, Uint8List b);

  /// 名字以「/」结尾 = 整个目录。没有也算成功。
  Future<void> remove(String name);

  /// 目录下（含子目录）的全部文件。
  Future<List<StoreItem>> list(String dir);

  /// 放一个给用户拿走的文件，返回系统路径。一天后自动清。
  Future<String> export(String fileName, Uint8List b);
  Future<void> wipe();
}

bool storeNameOk(String n) =>
    n.isNotEmpty &&
    n.length <= 200 &&
    !n.startsWith('/') &&
    !n.contains('..') &&
    RegExp(r'^[A-Za-z0-9._/-]+$').hasMatch(n);

final class FileStore implements Store {
  FileStore(this.root);

  /// 末尾不带斜杠。
  final String root;

  /// 同一个文件的写要排队：值是「排在最后的那次写」，出错了也往下走。
  final _tail = <String, Future<void>>{};

  /// 排着、还没开始的那次写：内容，和它自己的结果（会抛错）。
  final _next = <String, (Uint8List, Future<void>)>{};

  /// 正在往盘上写的内容。没写完之前来读，给新的。
  final _now = <String, Uint8List>{};

  /// 同时读的文件数。iPhone 一个 App 最多开 256 个文件，蓝牙、网络也要用。
  static const _kReads = 16;
  int _reads = 0;
  final _readers = Queue<Completer<void>>();

  File _f(String n) {
    if (!storeNameOk(n)) throw ArgumentError('存储名不合法：$n');
    return File('$root/$n');
  }

  @override
  Future<Map<String, dynamic>?> json(String name) async {
    final b = await bytes(name);
    if (b == null) return null;
    try {
      return jsonDecode(utf8.decode(b)) as Map<String, dynamic>;
    } on Object {
      final f = _f(name);
      if (f.existsSync()) await f.rename('${f.path}.bad');
      return null;
    }
  }

  @override
  Future<void> putJson(String name, Map<String, dynamic> v) => putBytes(name, utf8.encode(jsonEncode(v)));

  @override
  Future<Uint8List?> bytes(String name) async {
    final f = _f(name);
    final wait = _next[name]?.$1 ?? _now[name];
    if (wait != null) return wait;
    // 出来一个放进去一个，名额直接交给排队的，不会被后来的插队。
    if (_reads >= _kReads) {
      final c = Completer<void>();
      _readers.add(c);
      await c.future;
    } else {
      _reads++;
    }
    try {
      for (var left = 4; ; left--) {
        try {
          return await f.readAsBytes();
        } on PathNotFoundException {
          return null;
        } on FileSystemException catch (e) {
          // 23、24：整台手机或本 App 开的文件太多，别处关掉几个就好了。
          if (left == 0 || (e.osError?.errorCode != 23 && e.osError?.errorCode != 24)) rethrow;
          await Future<void>.delayed(const Duration(milliseconds: 50));
        }
      }
    } finally {
      _readers.isEmpty ? _reads-- : _readers.removeFirst().complete();
    }
  }

  @override
  Future<void> putBytes(String name, Uint8List b) {
    final f = _f(name);
    if (_next[name] case (_, final run)) {
      _next[name] = (b, run);
      return run;
    }
    final run = (_tail[name] ?? Future<void>.value()).then((_) async {
      final v = _next.remove(name)?.$1;
      if (v == null) return;
      _now[name] = v;
      try {
        await f.parent.create(recursive: true);
        final tmp = File('${f.path}.tmp');
        await tmp.writeAsBytes(v, flush: true);
        await tmp.rename(f.path);
      } finally {
        _now.remove(name);
      }
    });
    _next[name] = (b, run);
    late final Future<void> tail;
    tail = run.catchError((Object _) {}).whenComplete(() {
      if (identical(_tail[name], tail)) _tail.remove(name);
    });
    _tail[name] = tail;
    return run;
  }

  @override
  Future<void> remove(String name) async {
    if (name.endsWith('/')) {
      final d = Directory('$root/${name.substring(0, name.length - 1)}');
      if (!storeNameOk(name)) throw ArgumentError('存储名不合法：$name');
      _next.removeWhere((k, _) => k.startsWith(name));
      await Future.wait([
        for (final e in _tail.entries)
          if (e.key.startsWith(name)) e.value,
      ]);
      if (d.existsSync()) await d.delete(recursive: true);
      return;
    }
    _next.remove(name);
    await _tail[name];
    final f = _f(name);
    if (f.existsSync()) await f.delete();
  }

  @override
  Future<List<StoreItem>> list(String dir) async {
    final d = Directory('$root/$dir');
    if (!d.existsSync()) return const [];
    final out = <StoreItem>[];
    await for (final e in d.list(recursive: true)) {
      if (e is! File || e.path.endsWith('.tmp') || e.path.endsWith('.bad')) continue;
      final s = await e.stat();
      out.add(StoreItem(e.path.substring(root.length + 1), s.size, s.modified));
    }
    return out;
  }

  @override
  Future<String> export(String fileName, Uint8List b) async {
    final d = Directory('$root/export');
    await d.create(recursive: true);
    final old = DateTime.now().subtract(const Duration(days: 1));
    await for (final e in d.list()) {
      if (e is File && (await e.stat()).modified.isBefore(old)) await e.delete();
    }
    // 文件名是给人看的，可能有中文；只挡住会跳出目录的写法。
    final f = File('${d.path}/${fileName.replaceAll(RegExp(r'[/\\:\x00-\x1f]'), '_')}');
    await f.writeAsBytes(b, flush: true);
    return f.path;
  }

  @override
  Future<void> wipe() async {
    _next.clear();
    await Future.wait(_tail.values);
    final d = Directory(root);
    if (d.existsSync()) {
      await for (final e in d.list()) {
        await e.delete(recursive: true);
      }
    }
  }
}
