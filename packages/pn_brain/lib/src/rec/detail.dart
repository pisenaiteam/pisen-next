/// 一条记录的详情，跟着记录变。文字存在文件里，有人看了才读。
library;

import 'dart:async';

import '../api.dart';
import '../live.dart';
import 'book.dart';
import 'model.dart';
import 'pipe.dart';
import 'text.dart';
import 'view.dart';

class Details {
  Details(this.book, this.view, this.pipe);
  final Book book;
  final View view;
  final Pipe pipe;
  final _open = <String, _Detail>{};

  /// 没人看的最多留几个。一场 4 小时的全文有几兆，不能越积越多。
  static const int _keep = 4;

  /// 同一条给同一个：页面每次重画都会来要。
  Live<RecordDetail?> of(String id) {
    final d = _open.remove(id) ?? _Detail(this, id);
    _open[id] = d;
    final idle = [
      for (final e in _open.entries)
        if (!e.value.watched && e.key != id) e.key,
    ];
    for (final x in idle.take(idle.length - _keep < 0 ? 0 : idle.length - _keep)) {
      _open.remove(x);
    }
    return d;
  }

  /// 数据清空了。还有人看着的那一个自己会变成「没有这条」。
  void clear() => _open.clear();
}

class _Detail implements Live<RecordDetail?> {
  _Detail(this._all, this._id);
  final Details _all;
  final String _id;

  /// 有人看的时候才跟着记录变；没人看时，谁来要就现算。
  late final _c = StreamController<RecordDetail?>.broadcast(
    onListen: () {
      _sub = _all.book.changed.listen((id) {
        if (id == _id) _emit();
      });
      _compute();
    },
    onCancel: () => _sub?.cancel(),
  );
  StreamSubscription<String>? _sub;
  bool get watched => _c.hasListener;

  List<Line> _text = const [];

  /// 手上的文字是第几版；正在读的是第几版。
  int _no = 0, _reading = 0;
  RecordDetail? _value;

  @override
  RecordDetail? get value {
    if (!watched) _compute();
    return _value;
  }

  @override
  Stream<RecordDetail?> get changes => _c.stream;

  void _emit() {
    _compute();
    _c.add(_value);
  }

  void _compute() {
    final r = _all.book[_id];
    if (r == null) {
      _no = _reading = 0;
      _text = const [];
    } else if (r.textNo != _no && r.textNo != _reading) {
      unawaited(_read(r));
    }
    _value = r == null ? null : _all.view.detail(r, _text);
  }

  Future<void> _read(Rec r) async {
    final no = _reading = r.textNo;
    final t = await _all.pipe.readText(r, r.textRun);
    if (_reading != no) return;
    _no = no;
    _text = t?.lines ?? const [];
    _emit();
  }
}
