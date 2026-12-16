import 'dart:async';
import 'dart:convert';
import 'dart:ffi';

import 'package:ffi/ffi.dart';

import 'bindings.dart' as c;
import 'book_data.dart';
import 'native.dart';

/// 配置存在哪。App 用文件，云端用数据库，测试用内存。
abstract interface class CallBookStore {
  /// 没存过返回 null。读不出来要抛，别返回 null：那样会拿默认值盖掉用户的。
  Future<String?> read();

  /// 写完整了才算成（先写临时文件再改名），没写成要抛。
  Future<void> write(String json);

  /// 读出来的内容坏了：原样另存一份，供找回。
  Future<void> keepBroken(String json);
}

/// 电话助理的配置簿。每次改动先在副本上做、存成功了才换上；没存成就抛，内存里和盘上都还是旧的。
final class CallBook implements Finalizable {
  CallBook._(this._store, this._now, this._p, this._text, this.problem) : dropped = c.bookDropped(_p) {
    _attach();
  }

  /// 读不了（[CallBookStore.read] 抛了）会原样抛出来，这时候别用默认的顶上。
  static Future<CallBook> open(CallBookStore store, {DateTime Function() now = DateTime.now}) async {
    final text = await store.read();
    Pointer<Void> make(String? t) => create(t, (p, err) => c.bookNew(p, epochOf(now()), err));
    Pointer<Void> p;
    String? problem;
    try {
      p = make(text);
    } on CoreError catch (e) {
      await store.keepBroken(text!);
      problem = e.code;
      p = make(null);
    }
    if (problem == null && c.bookDropped(p) > 0) {
      try {
        await store.keepBroken(text!);
      } on Object {
        c.bookFree(p);
        rethrow;
      }
    }
    return CallBook._(store, now, p, _textOf(p), problem);
  }

  /// 六个内置人设：亲和、朋友、工作、干脆、中性、冷静。只读。
  static final List<BookPersona> builtinPersonas = [
    for (final e in (jsonDecode(takeText(c.personas())!) as List<Object?>).cast<Json>())
      BookPersona.fromJson(e),
  ];

  final CallBookStore _store;
  final DateTime Function() _now;
  Pointer<Void> _p;
  String _text;
  Future<void> _tail = Future.value();
  final _changes = StreamController<BookData>.broadcast();

  /// 上次存的内容读不出来时的原因（`bad_json` `bad_schema`），现在用的是默认值，坏的那份交给过 [CallBookStore.keepBroken]。
  final String? problem;

  /// 读入时有几条坏的没要。
  final int dropped;

  late BookData _data = BookData.fromJson(jsonDecode(_text) as Json);
  BookData get data => _data;

  /// 每次改成功来一份新的。
  Stream<BookData> get changes => _changes.stream;

  /// 全文，和存下去的一样。要同步到别处（云端）就发它。
  String get text => _text;

  /// 一次改一样或几样，要么全成要么全不成。前一次没存完，后一次排队等。
  ///
  /// 抛 [CoreError]：内容不对；抛别的：没存成。
  Future<T> edit<T>(T Function(BookEdit e) change) {
    final done = _tail.then((_) => _edit(change));
    _tail = done.then((_) {}, onError: (_) {});
    return done;
  }

  /// 一通电话收尾时把 `OutSummary.ops` 记进来。其中一条做不成（比如那条人设刚被删了）不影响别的；
  /// 返回没做成的原因，只供日志。
  Future<List<String>> record(List<Json> ops) async {
    if (ops.isEmpty) return const [];
    return edit((e) => [for (final op in ops) ?e._try(op)]);
  }

  Future<T> _edit<T>(T Function(BookEdit e) change) async {
    if (_p == nullptr) throw StateError('CallBook 已经 dispose');
    final now = epochOf(_now());
    var copy = create(_text, (p, err) => c.bookNew(p, now, err));
    try {
      final e = BookEdit._(copy, now);
      final result = change(e);
      e._p = nullptr;
      final text = _textOf(copy);
      if (text != _text) {
        await _store.write(text);
        if (_p == nullptr) return result;
        c.bookFinalizer.detach(this);
        final old = _p;
        _p = copy;
        copy = old;
        _attach();
        _text = text;
        _data = BookData.fromJson(jsonDecode(text) as Json);
        _changes.add(_data);
      }
      return result;
    } finally {
      c.bookFree(copy);
    }
  }

  void _attach() => c.bookFinalizer.attach(this, _p, detach: this, externalSize: 32 << 10);

  /// 正在进行的通话不受影响，它们各自拿着一份。
  void dispose() {
    if (_p == nullptr) return;
    c.bookFinalizer.detach(this);
    c.bookFree(_p);
    _p = nullptr;
    unawaited(_changes.close());
  }
}

/// 只给 session.dart 用。
Pointer<Void> handleOf(CallBook b) => b._p == nullptr ? throw StateError('CallBook 已经 dispose') : b._p;

String _textOf(Pointer<Void> p) => takeText(c.bookJson(p)) ?? (throw const CoreError('no_mem'));

/// [CallBook.edit] 里用的：一次改动中的那份副本。出了那个函数就不能再用（所以那个函数里不能 await）。
final class BookEdit {
  BookEdit._(this._p, this._now);
  Pointer<Void> _p;
  final int _now;

  Json _op(String op, Json body) {
    if (_p == nullptr) throw StateError('改动已经结束，edit() 里不能 await');
    final r = using((arena) {
      final t = toText({'op': op, ...body}).toNativeUtf8(allocator: arena);
      return jsonDecode(takeText(c.bookOp(_p, t, _now)) ?? '{}') as Json;
    });
    if (r['ok'] != true) throw CoreError(r.str('error'));
    return r;
  }

  String? _try(Json op) {
    try {
      _op(op.str('op'), op);
      return null;
    } on CoreError catch (e) {
      return '${op.str('op')}: ${e.code}';
    }
  }

  /// 只改给出来的几项。
  BookSettings setSettings({
    String? mode,
    Duration? typedWait,
    bool? polish,
    String? salesMode,
    int? salesMaxTurns,
    String? interests,
    String? persona,
    String? voice,
    String? opener,
    bool? learnMyCalls,
    bool? tellAddress,
    String? ownerCall,
    String? ownerName,
    List<String>? secrets,
  }) {
    final r = _op('settings_set', {
      'settings': {
        'mode': ?mode,
        'typed_wait_s': ?typedWait?.inSeconds,
        'polish': ?polish,
        'sales_mode': ?salesMode,
        'sales_max_turns': ?salesMaxTurns,
        'interests': ?interests,
        'persona': ?persona,
        'voice': ?voice,
        'opener': ?opener,
        'learn_my_calls': ?learnMyCalls,
        'tell_address': ?tellAddress,
        'owner_call': ?ownerCall,
        'owner_name': ?ownerName,
        'private': ?secrets,
      },
    });
    return BookSettings.fromJson(r['settings']! as Json);
  }

  /// 编号空 = 新建，有 = 整条换掉（使用次数保留）。返回存下的那条。
  BookScene putScene(BookScene s) =>
      BookScene.fromJson(_op('scene_put', {'scene': s.toJson()})['scene']! as Json);

  /// 采用草稿、关掉、再打开。
  BookScene setSceneStatus(String id, String status) =>
      BookScene.fromJson(_op('scene_put', {'id': id, 'status': status})['scene']! as Json);
  void removeScene(String id) => _op('scene_remove', {'id': id});

  /// [fromDraft]：这条是照着哪条草稿建的，一并把草稿删掉。
  BookPersona putPersona(BookPersona p, {String? fromDraft}) => BookPersona.fromJson(
    _op('persona_put', {'persona': p.toJson(), 'from_draft': ?fromDraft})['persona']! as Json,
  );
  BookPersona acceptDraft(String id) =>
      BookPersona.fromJson(_op('persona_put', {'id': id, 'status': 'confirmed'})['persona']! as Json);

  /// 删人设，或者忽略一条草稿。
  void removePersona(String id) => _op('persona_remove', {'id': id});

  /// 同一个号码、或者同名而有一边没号码，就是改原来那条。来往记录保留；以前判的诈骗不再算数。
  BookPerson putPerson(BookPerson p) =>
      BookPerson.fromJson(_op('person_put', {'person': p.toJson()})['person']! as Json);
  void removePerson({String number = '', String name = ''}) =>
      _op('person_remove', {'number': number, 'name': name});

  void setHotwords(List<String> words) => _op('hotwords_set', {'hotwords': words});
}
