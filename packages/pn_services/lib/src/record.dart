/// 一个服务在本机记着的东西，和怎么存进 vault。最多三份：
/// - `pn.svc.名字`：用户填的；
/// - `pn.svc.名字.auth`：网页授权拿到的令牌；
/// - `pn.svc.名字.run`：今天用了几次、上次成功、现在的毛病、对方的工具表。丢了不影响使用。
library;

import 'dart:async';
import 'dart:convert';

import 'api.dart';
import 'dingtalk.dart';
import 'mcp.dart';
import 'net.dart';
import 'oauth.dart';
import 'provision.dart';
import 'relay.dart';

/// 现在的一个毛病。[day] 是哪一天出的：「今天的次数用完了」过了夜就不算了。
typedef Trouble = ({ServiceException why, String day});

class ServiceRecord {
  ServiceRecord(this.id, this._vault, this._net);
  final ServiceId id;
  final SecretVault _vault;
  final Net _net;

  /// 用户填的，键见 [serviceFields]。
  Map<String, String> get set => _set;
  var _set = const <String, String>{};

  /// 拿到的授权。钉钉五块可能共用一份，也可能各要一份，[uses] 记哪一块用哪一份。
  var grants = const <String, OAuthGrant>{};
  var uses = const <String, String>{};

  var day = '', used = 0;
  DateTime? lastOk;

  /// 哪一部分 → 现在的毛病。
  final bad = <String, Trouble>{};

  /// 「测试」没过、又说不上是哪一部分的，记在这个名字下面。只管到关机，不存。
  static const tested = '测试';
  final tools = <String, McpTools>{};
  final relay = <RelayPlatform, RelayStatus>{};
  DingMe? me;

  /// 存好了才换上：没存成的话，再按一次「保存」还能再存。
  Future<void> putSet(Map<String, String> next) async {
    await _write('', next.isEmpty ? null : next);
    _set = next;
  }

  /// 先换上再存：旧令牌多半已经作废，就算存不下来，这次开着的时候也得用新的。
  Future<void> putAuth(Map<String, OAuthGrant> grants, Map<String, String> uses) {
    this
      ..grants = grants
      ..uses = uses;
    return _write('.auth', {
      'grants': {for (final g in grants.entries) g.key: g.value.toJson()},
      'uses': uses,
    });
  }

  /// 存不下来只是重启后少一点记录，不用管。
  void saveRun() {
    final me = this.me;
    _write('.run', {
      'day': day,
      'used': used,
      'last_ok': ?lastOk?.millisecondsSinceEpoch,
      'bad': {
        for (final b in bad.entries)
          if (b.key != tested)
            b.key: {
              'kind': b.value.why.kind.name,
              'text': b.value.why.userText,
              'code': ?b.value.why.code,
              'next': ?b.value.why.next,
              'day': b.value.day,
            },
      },
      'tools': {for (final t in tools.entries) t.key: t.value.toJson()},
      'relay': {for (final r in relay.entries) r.key.name: r.value.name},
      if (me != null) 'me': {'user_id': me.userId, 'open_id': me.openId, 'name': me.name, 'org': me.org},
    }).ignore();
  }

  /// 全部删掉。
  Future<void> wipe() async {
    for (final part in const ['.auth', '.run', '']) {
      await _write(part, null);
    }
    _set = const {};
    grants = const {};
    uses = const {};
    used = 0;
    forget();
  }

  /// 换了 Key 或重新授权：以前的好坏、工具表都不算数了。次数留着，同一天还是同一个人在用。
  void forget() {
    bad.clear();
    tools.clear();
    relay.clear();
    me = null;
    lastOk = null;
  }

  final _wanted = <String, Object?>{};
  final _writing = <String, Future<void>>{};

  /// 同一个键一次只写一份；写的时候又来了几份，只写最后那份。null = 删掉。
  Future<void> _write(String part, Object? json) async {
    _wanted[part] = json;
    try {
      // 不能写成 =>：那样会把正在等的这个 Future 当返回值，变成自己等自己。
      await (_writing[part] ??= _drain(part).whenComplete(() {
        _writing.remove(part);
      }));
    } catch (e) {
      _net.log('${id.name}$part 存不下来 ${e.runtimeType}');
      throw ServiceException(
        id,
        ServiceErr.unknown,
        '没存下来，再试一次',
        code: '${e.runtimeType}',
        retriable: true,
        next: 'retry',
      );
    }
  }

  Future<void> _drain(String part) async {
    final key = 'pn.svc.${id.name}$part';
    Object? failed;
    while (_wanted.containsKey(part)) {
      final json = _wanted.remove(part);
      failed = null;
      try {
        json == null ? await _vault.delete(key) : await _vault.write(key, jsonEncode(json));
      } catch (e) {
        failed = e;
      }
    }
    if (failed != null) throw failed;
  }

  /// vault 读不出来会原样抛出去。内容坏了的那一项当没有。
  Future<void> load() async {
    Future<Map<String, dynamic>> read(String part) async {
      final text = await _vault.read('pn.svc.${id.name}$part');
      return text == null ? const {} : tryJsonMap(text) ?? const {};
    }

    Map<String, dynamic> obj(Object? v) => v is Map<String, dynamic> ? v : const {};
    String? str(Object? v) => v is String ? v : null;

    final [set, auth, run] = await Future.wait([read(''), read('.auth'), read('.run')]);
    _set = {for (final k in serviceFields[id]!.keys) k: ?str(set[k])};
    grants = {for (final g in obj(auth['grants']).entries) g.key: ?OAuthGrant.fromJson(g.value)};
    uses = {
      for (final u in obj(auth['uses']).entries)
        if (grants.containsKey(u.value)) u.key: '${u.value}',
    };
    if (run case {'day': final String day, 'used': final int used}) {
      this
        ..day = day
        ..used = used;
    }
    if (run['last_ok'] case final int ms) lastOk = DateTime.fromMillisecondsSinceEpoch(ms);
    for (final MapEntry(:key, value: b) in obj(run['bad']).entries) {
      if (b case {'kind': final String kind, 'text': final String text, 'day': final String day}) {
        final known = ServiceErr.values.asNameMap()[kind] ?? ServiceErr.unknown;
        bad[key] = (
          why: ServiceException(id, known, text, code: str(b['code']), next: str(b['next'])),
          day: day,
        );
      }
    }
    for (final t in obj(run['tools']).entries) {
      if (McpTools.fromJson(t.value) case final known?) tools[t.key] = known;
    }
    for (final p in RelayPlatform.values) {
      if (RelayStatus.values.asNameMap()[obj(run['relay'])[p.name]] case final s?) relay[p] = s;
    }
    if (run['me'] case {
      'user_id': final String userId,
      'open_id': final String openId,
      'name': final String name,
      'org': final String org,
    }) {
      me = (userId: userId, openId: openId, name: name, org: org);
    }
  }
}
