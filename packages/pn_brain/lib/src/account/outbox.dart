/// 该告诉云端、还没说成的：换手机后的登记、解绑回执、绑定结束的证明。
///
/// 存了盘再发。没网就留着，网回来、连上背夹、回到前台、登录以后、每半小时再发；服务器明说不收的就丢掉，再发也是不收。
/// 这三个接口发几次都和发一次一样（接口.md 第 3 节），所以敢重发。
library;

import 'dart:async';
import 'dart:convert';

import '../ids.dart';
import 'book.dart';
import 'consts.dart';
import 'errors.dart';
import 'session.dart';

class Outbox {
  Outbox(this._book, this._net, {required void Function() sent}) : _sent = sent;
  final Book _book;
  final Session _net;

  /// 说成了一件，名下的背夹跟着变了。
  final void Function() _sent;

  Future<void>? _run;
  bool _more = false;

  /// 存好就返回，不等网络。存不进去会抛错，不过这一次照样会去说。
  /// [account]：只有这个账号能说；空 = 谁登录着都行。
  Future<void> add(String path, Map<String, Object?> body, {String account = ''}) async {
    final text = jsonEncode(body);
    // 同一件事又来一次，还用原来那个幂等键
    if (!_book.owed.any((o) => o.path == path && jsonEncode(o.body) == text)) {
      final all = [..._book.owed, Owed(path, body, newId('ik'), account)];
      _book.owed = all.length > kOwedKeep ? all.sublist(all.length - kOwedKeep) : all;
    }
    try {
      await _book.save();
    } finally {
      unawaited(flush());
    }
  }

  /// 能发的都发一遍，发完才返回。正在发的时候又来叫，就等那一趟，它会把新加的一起带上。
  Future<void> flush() {
    _more = true;
    return _run ??= _go();
  }

  Future<void> _go() async {
    // 先让一步，等 flush 把 _run 记上
    await null;
    try {
      while (_more) {
        _more = false;
        for (final o in _book.owed) {
          if (!await _tell(o)) return;
        }
      }
    } finally {
      _run = null;
    }
  }

  /// 返回 false = 后面几份这会儿也发不出去。
  Future<bool> _tell(Owed o) async {
    final me = _net.login;
    if (me == null) return false;
    if (o.account.isNotEmpty && o.account != me.account) return true;
    var ok = false;
    try {
      await _net.call('POST', o.path, body: o.body, key: o.key, again: true);
      ok = true;
    } on CloudFail catch (e) {
      if (_down.contains(e.code)) return false;
      // 偏偏这一份服务器现在办不了，别挡着后面的
      if (e.later) return true;
    }
    final left = [
      for (final x in _book.owed)
        if (x.key != o.key) x,
    ];
    // 等的时候被清空了
    if (left.length == _book.owed.length) return false;
    _book.owed = left;
    await _book.saveSoft();
    if (ok) _sent();
    return true;
  }

  static const Set<String> _down = {
    CloudFail.offline,
    CloudFail.silent,
    CloudFail.tls,
    CloudFail.broken,
    CloudFail.needLogin,
  };
}
