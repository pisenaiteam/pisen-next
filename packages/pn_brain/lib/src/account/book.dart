/// 账号这一块要记住的东西。令牌、私钥、手机编号、绑着哪台，都在密钥库；丢了能再问的在 account.json。
///
/// 密钥库里的在 iPhone 上删了 App 重装还在，文件不在；安卓两样都没了。换一部手机，两样都没有。
/// 密钥库还可能「读不出来」：iPhone 重启后没解锁过就是这样。读不出来不等于没有，这时什么都不许改。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../ids.dart';
import '../kernel.dart';
import 'consts.dart';

/// 现在绑着的那一次：是哪台、谁签的。解绑、换手机只有原来那一方签的才算数，所以绑好就记下。
class Held {
  const Held({required this.dev, required this.bid, required this.by, required this.signer, this.who = ''});

  static Held? read(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    final dev = j['dev'], bid = j['bid'], signer = j['signer'];
    if (dev is! String || bid is! String || signer is! String) return null;
    return Held(
      dev: dev,
      bid: bid,
      by: j['by'] == 'cloud' ? AccountMode.cloud : AccountMode.local,
      signer: signer,
      who: j['who'] is String ? j['who'] as String : '',
    );
  }

  final String dev, bid;
  final AccountMode by;

  /// 云端签的是账号编号；本机签的是公钥的指纹，用来发现私钥不是原来那一把了。
  final String signer;

  /// 绑在哪个账号名下，「138****6688」。
  final String who;

  /// 换手机换成了、登记那一步丢了：背夹身上的编号比这里记的新。
  Held at(String bid) => Held(dev: dev, bid: bid, by: by, signer: signer, who: who);

  Map<String, Object?> toJson() => {
    'dev': dev,
    'bid': bid,
    'by': by.name,
    'signer': signer,
    if (who.isNotEmpty) 'who': who,
  };
}

/// 一次登录。
class Login {
  const Login({
    required this.server,
    required this.access,
    required this.refresh,
    required this.account,
    required this.who,
  });

  /// 服务器的应答和存盘的内容都从这里进，缺一样就不算数。
  static Login? read(Map<String, dynamic>? j, Uri? server) {
    final a = j?['access'], r = j?['refresh'], id = j?['account_id'], who = j?['acct_mask'];
    bool ok(Object? v, int max) => v is String && v.isNotEmpty && v.length <= max;
    if (server == null || !ok(a, kTokenMax) || !ok(r, kTokenMax) || !ok(id, kAccountIdMax)) return null;
    return Login(
      server: server,
      access: a as String,
      refresh: r as String,
      account: id as String,
      who: who is String ? cut(who, kWhoMax) : '',
    );
  }

  /// 令牌是哪台服务器发的，只许发回给它。
  final Uri server;
  final String access, refresh, account, who;

  Map<String, Object?> toJson() => {
    'server': '$server',
    'access': access,
    'refresh': refresh,
    'account_id': account,
    'acct_mask': who,
  };

  @override
  String toString() => 'Login';
}

/// 云端记着的一台背夹。[state] 见接口.md 第 3 节。
class CloudDevice {
  const CloudDevice({
    required this.id,
    required this.state,
    required this.phoneId,
    required this.phone,
    this.seen,
  });

  static const String bound = 'BOUND', pending = 'UNBIND_PENDING', reclaim = 'RECLAIM';

  static CloudDevice? read(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    final id = j['device_id'],
        st = j['state'],
        pid = j['phone_id'],
        name = j['phone_name'],
        at = j['last_seen'];
    if (id is! String || !deviceIdOk(id) || st is! String || pid is! String) return null;
    return CloudDevice(
      id: id,
      state: cut(st, 24),
      phoneId: cut(pid, 64),
      phone: name is String ? cut(name, kModelMax) : '',
      seen: at is int && at > 0 && at < _farMs ? DateTime.fromMillisecondsSinceEpoch(at) : null,
    );
  }

  /// 2100 年。再往后的时间一定是错的，DateTime 也放不下太大的数。
  static const int _farMs = 4102444800000;

  final String id, state, phoneId, phone;
  final DateTime? seen;

  Map<String, Object?> toJson() => {
    'device_id': id,
    'state': state,
    'phone_id': phoneId,
    'phone_name': phone,
    'last_seen': ?seen?.millisecondsSinceEpoch,
  };
}

/// 背夹编号的样子，和服务器收的一样（cloud/lib/src/tickets.dart）。编号是背夹报的，要拼进地址，先看一眼。
bool deviceIdOk(String id) => RegExp(r'^[A-Z0-9][A-Z0-9-]{3,15}$').hasMatch(id);

/// 该告诉云端、还没说成的一件事。
class Owed {
  const Owed(this.path, this.body, this.key, this.account);

  static Owed? read(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    final p = j['path'], b = j['body'], k = j['key'], a = j['account'];
    return p is String && b is Map<String, dynamic> && k is String
        ? Owed(p, b, k, a is String ? a : '')
        : null;
  }

  final String path;
  final Map<String, Object?> body;

  /// 幂等键：同一件事不管发几次都是同一个。
  final String key;

  /// 只有这个账号能说；空 = 谁登录着都行。
  final String account;

  Map<String, Object?> toJson() => {
    'path': path,
    'body': body,
    'key': key,
    if (account.isNotEmpty) 'account': account,
  };
}

/// 交上去的一张放开申请：单号、哪台背夹、哪个账号交的。
typedef Ticket = ({String id, String dev, String account});

class Book {
  Book(this._k);
  final Kernel _k;

  /// 密钥库还没读出来过。
  bool locked = true;

  /// 用户选了只用本机。没选过的，有云端地址就用云端。
  bool alone = false;

  /// 用户自己填的服务器；null = 用编译时给的那个。
  Uri? server;
  Held? held;

  /// 云端签过、还不知道背夹收没收下的换手机命令，[bid] 是换成以后的编号。
  ({String dev, String bid})? renewed;
  Login? login;
  String _phone = '';

  List<CloudDevice> devices = const [];
  List<Owed> owed = const [];
  List<Ticket> tickets = const [];

  /// 对账时提醒过什么，同一件事只提醒一次。两处会提醒：心跳、名下的背夹，各记各的。
  Map<String, String> said = const {};

  Future<void> load() async {
    final j = await _k.store.json(kAccountFile) ?? const {};
    devices = [for (final d in _list(j['devices'])) ?CloudDevice.read(d)];
    owed = [for (final o in _list(j['owed'])) ?Owed.read(o)];
    tickets = [
      for (final t in _list(j['tickets']))
        if (t case {'id': final String id, 'dev': final String dev, 'account': final String a})
          (id: id, dev: dev, account: a),
    ];
    said = {
      if (j['said'] case final Map<String, dynamic> m)
        for (final e in m.entries)
          if (e.value case final String v) e.key: v,
    };
    await unlock();
  }

  /// 读密钥库。已经读出来过就什么也不做。返回 false = 还锁着。
  Future<bool> unlock() async {
    if (!locked) return true;
    final Map<String, dynamic>? me, l;
    try {
      me = _decode(await _k.host.vault.read(kVaultMe));
      l = _decode(await _k.host.vault.read(kVaultLogin));
    } on Object {
      return false;
    }
    // 读的时候别处已经读好了，甚至改过了，别拿旧的盖上去
    if (!locked) return true;
    _meFrom(me ?? const {});
    login = Login.read(l, _uri(l?['server']));
    locked = false;
    return true;
  }

  /* ---------------- 密钥库：me ---------------- */

  Map<String, dynamic> _me() => {
    'v': 1,
    'phone': _phone,
    if (alone) 'alone': true,
    if (server != null) 'server': '$server',
    'held': ?held?.toJson(),
    if (renewed case final r?) 'renewed': {'dev': r.dev, 'bid': r.bid},
  };

  void _meFrom(Map<String, dynamic> j) {
    _phone = j['phone'] is String ? j['phone'] as String : '';
    alone = j['alone'] == true;
    server = _uri(j['server']);
    held = Held.read(j['held']);
    final r = j['renewed'];
    renewed = r is Map<String, dynamic> && r['dev'] is String && r['bid'] is String
        ? (dev: r['dev'] as String, bid: r['bid'] as String)
        : null;
  }

  Future<void> _turn = Future.value();

  /// 写密钥库一次只办一件，免得两处同时写，后写的把先写的盖掉。
  Future<T> _inTurn<T>(Future<T> Function() f) {
    final r = _turn.then((_) => f());
    _turn = r.then((_) {}, onError: (Object _) {});
    return r;
  }

  /// 改 [f] 里的几样，存好才算数；存不进去就恢复原样，把错抛给调用方。
  Future<void> change(void Function() f) => _inTurn(() async {
    // 还没读出来就写，会把原来的绑定盖掉
    if (!await unlock()) throw StateError('密钥库还锁着');
    final old = _me();
    f();
    try {
      await _k.host.vault.write(kVaultMe, jsonEncode(_me()));
    } on Object {
      _meFrom(old);
      rethrow;
    }
  });

  /// 这部手机的编号，第一次用时生成，以后不变。只放密钥库不放文件：
  /// 文件会跟着备份搬到新手机上，两部手机用同一个编号，云端会把它们当成一部。
  Future<String> phone() async {
    if (_phone.isEmpty) {
      await change(() {
        if (_phone.isEmpty) _phone = newId('ph');
      });
    }
    return _phone;
  }

  /// 已经有编号就给，没有给空的：只看不生成。
  String get phoneNow => _phone;

  /* ---------------- 密钥库：login、key ---------------- */

  /// 登录成了。存不进去就当没登录成，错抛给调用方。
  Future<void> signIn(Login l) => _inTurn(() async {
    await _k.host.vault.write(kVaultLogin, jsonEncode(l.toJson()));
    login = l;
  });

  bool _loose = false;

  /// 换了新令牌。服务器那边旧的已经作废，所以存不进去也要先用着，以后再存。
  Future<void> rotate(Login l) {
    login = l;
    return _inTurn(() async {
      // 排队的时候用户可能退出了，别又写回去
      if (!identical(login, l)) return;
      try {
        await _k.host.vault.write(kVaultLogin, jsonEncode(l.toJson()));
        _loose = false;
      } on Object {
        _loose = true;
      }
    });
  }

  /// 上次没存进去的新令牌，再存一次。
  Future<void> settle() async {
    if (login case final l? when _loose) await rotate(l);
  }

  Future<void> dropLogin() => _inTurn(() async {
    await _k.host.vault.delete(kVaultLogin);
    login = null;
    _loose = false;
  });

  /// 本机签发用的私钥。没有返回 null，读不出来抛错：这两样要分清，读不出来时生成一把新的，旧绑定就解不了了。
  Future<P256KeyPair?> key() async {
    final d = hexTryDecode(await _k.host.vault.read(kVaultKey), length: 32);
    if (d == null) return null;
    try {
      return P256KeyPair.fromPrivate(d);
    } on ArgumentError {
      return null;
    }
  }

  Future<P256KeyPair> keyOrNew() => _inTurn(() async {
    if (await key() case final k?) return k;
    final p = P256KeyPair.generate();
    await _k.host.vault.write(kVaultKey, hexEncode(p.privateKey));
    return p;
  });

  /* ---------------- 文件 ---------------- */

  /// 存不进去（手机存满了）会抛错。
  Future<void> save() => _k.store.putJson(kAccountFile, {
    'v': 1,
    if (devices.isNotEmpty) 'devices': [for (final d in devices) d.toJson()],
    if (owed.isNotEmpty) 'owed': [for (final o in owed) o.toJson()],
    if (tickets.isNotEmpty)
      'tickets': [
        for (final t in tickets) {'id': t.id, 'dev': t.dev, 'account': t.account},
      ],
    if (said.isNotEmpty) 'said': said,
  });

  /// 丢了也能从云端再问一遍、再说一遍的用它：存不进去不耽误正事。
  Future<void> saveSoft() async {
    try {
      await save();
    } on Object {
      return;
    }
  }

  /// 从云端问来的、要对那个账号说的，全丢掉。
  void blank() {
    devices = const [];
    owed = const [];
    tickets = const [];
    said = const {};
  }

  /// 清空手机上的全部数据。文件由 prefs 统一删，这里删密钥库里的三项：一项删不掉不耽误别的。
  Future<void> wipe() => _inTurn(() async {
    _meFrom(const {});
    login = null;
    _loose = false;
    blank();
    var left = 0;
    for (final k in const [kVaultLogin, kVaultMe, kVaultKey]) {
      try {
        await _k.host.vault.delete(k);
      } on Object {
        left++;
      }
    }
    // 没删干净的，下次要用时重新读，别当成已经空了
    locked = left > 0;
    if (locked) throw StateError('密钥库里有 $left 项没删掉');
  });

  /* ---------------- 小工具 ---------------- */

  static List<Object?> _list(Object? v) => v is List ? v : const [];
  static Uri? _uri(Object? v) => v is String && v.isNotEmpty ? Uri.tryParse(v) : null;

  static Map<String, dynamic>? _decode(String? s) {
    if (s == null) return null;
    try {
      final j = jsonDecode(s);
      return j is Map<String, dynamic> ? j : null;
    } on FormatException {
      return null;
    }
  }
}
