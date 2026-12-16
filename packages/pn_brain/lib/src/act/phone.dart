/// 要动到手机屏幕的：打开别的 App、弹通知、请人到 App 里接着看。
///
/// iPhone 和安卓都不许 App 在后台直接拉起别的 App（调研 02 第 1.10、1.11 节）。背夹贴在手机背面，按键那一刻
/// 手机多半锁着屏，所以在后台一律弹一条通知，人点了再打开；背夹上照实写「去手机上点一下」。
library;

import 'dart:async';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../api.dart';
import '../cards/card_rec.dart' show cardIdOk;
import '../host.dart';
import '../ids.dart';
import '../kernel.dart';
import '../live.dart';

/// 「点一下，打开某某」用的通知编号。只有一条：后按的盖掉先按的。App 的 host/opener.dart 用的也是它。
const String kOpenNote = 'open';

/// 「点一下，到 App 里接着看」用的通知编号。
const String kPageNote = 'page';

/// 内容一模一样的通知隔多久才会再弹。防的是重启、重连以后又算出同一条。待样机定。
const Duration kNoteSame = Duration(hours: 1);

/// 「去手机上点一下」这种通知留多久。过了这么久多半已经用别的办法办了，留着只会点错。待样机定。
const Duration kNoteStay = Duration(minutes: 30);

/// App 里那条横幅留多久，够从背夹看到手机、再点一下。待样机定。
const Duration kBannerStay = Duration(seconds: 10);

const int _kNotesKept = 50;

// 通知在锁屏上大约显示两行标题、四行正文，再长也看不见。
const int _titleMax = 96;
const int _textMax = 240;
const int _placeMax = 120;

/// 不许交给系统打开的。链接来自日历备注、第三方接口：有的能读手机里的文件，有的一点就拨号、发短信，
/// 最后一个会绕回自己的授权回跳。拨号走 [CallPort.callback]。
const Set<String> _kBadSchemes = {
  'file', 'content', 'intent', 'javascript', 'data', 'about', 'blob', //
  'tel', 'telprompt', 'sms', 'smsto', 'facetime', 'facetime-audio', //
  'pisennext',
};

final RegExp _link = RegExp(r'(?:[A-Za-z][A-Za-z0-9+.-]*://|www\.)[!-~]+');

/// 七位以上连着的数字，或写成 138 0013 8000、123 456 789 这样分段的号码、会议号。
final RegExp _number = RegExp(
  r'\+?\d{7,}|(?<!\d)1\d{2}[ -]\d{4}[ -]\d{4}(?!\d)|(?<!\d)\d{3}[ -]\d{3}[ -]\d{3,4}(?!\d)',
);

/// 锁着屏谁都看得见：网址去掉，长号码只留后四位。
String maskNote(String s, int maxBytes) => cut(
  s.replaceAll(_link, '').replaceAllMapped(_number, (m) {
    final d = m[0]!.replaceAll(RegExp(r'\D'), '');
    return '尾号 ${d.substring(d.length - 4)}';
  }),
  maxBytes,
);

/// 点了通知以后打开 [to]。写法和 App 的 host/opener.dart 里的 openRoute 一致。
String openRoute(Uri to, Uri? fallback) =>
    'open:${fallback == null ? '' : '${Uri.encodeComponent('$fallback')} '}$to';

/// open_phone 的 arg（docs/02 第 13 节）对应 App 的哪一页，和横幅、通知上写的字。
/// 页面路径见 docs/交接/app_base.md 第 3 节。认不出的回「今天」。
({String route, String title}) phonePage(String arg) {
  final i = arg.indexOf(':');
  final kind = i < 0 ? arg : arg.substring(0, i);
  final id = i < 0 ? '' : arg.substring(i + 1);
  String at(String path, String key) => Uri(path: path, queryParameters: {key: id}).toString();
  switch (kind) {
    case 'rec' when cardIdOk(id):
      final page = switch (id[0]) {
        'r' => 'minutes',
        'm' => 'memo',
        'c' => 'talk',
        'p' => 'call',
        _ => null,
      };
      if (page != null) return (route: at('/records/$page', 'id'), title: '接着看这条记录');
    case 'todo' when cardIdOk(id):
      return (route: at('/records/todo', 'id'), title: '打开这条待办');
    case 'event' when cardIdOk(id):
      return (route: at('/today/event', 'id'), title: '打开这场日程');
    case 'wifi':
      return (route: id.isEmpty ? '/device/wifi' : at('/device/wifi', 'ssid'), title: '让背夹连上 Wi-Fi');
    case 'badge':
      return (route: '/card', title: '打开我的名片');
    case 'setup':
      for (final s in ServiceId.values) {
        if (s.name == id) return (route: at('/services/edit', 'id'), title: '把「${serviceName(s)}」填好');
      }
      return (route: '/services', title: '打开「连接与授权」');
  }
  return (route: '/today', title: '打开「今天」');
}

final class PhoneDesk {
  PhoneDesk(this.k, this._keep);
  final Kernel k;

  /// 弹过什么要记下来，重启后才认得；和办过的事存在同一个文件里。
  final Future<void> Function() _keep;

  /// 编号 → 最后一次弹的内容（只留摘要，不留原文）和时刻。最近的在后面。
  final _notes = <String, ({String sum, int at})>{};
  Timer? _sweeper;
  Timer? _bannerOff;

  /// 停掉以后不再定闹钟，没收走的下次启动补上。
  bool _live = true;

  int get _now => toSec(k.now());

  /* ================= 存盘 ================= */

  Map<String, dynamic> toJson() => {
    for (final MapEntry(:key, :value) in _notes.entries) key: {'sum': value.sum, 'at': value.at},
  };

  void load(Object? v) {
    if (v is! Map<String, dynamic>) return;
    for (final MapEntry(:key, :value) in v.entries) {
      if (value case {'sum': final String sum, 'at': final int at}) _notes[key] = (sum: sum, at: at);
    }
    _sweep();
  }

  void stop() {
    _live = false;
    _sweeper?.cancel();
    _bannerOff?.cancel();
  }

  /// [all] = 用户清空了手机上的数据，弹过的全撤；否则只撤还等着点的那两条。
  Future<void> clear({required bool all}) async {
    _sweeper?.cancel();
    for (final id in all ? [..._notes.keys] : const [kOpenNote, kPageNote]) {
      if (_notes.remove(id) != null) await _cancel(id);
    }
  }

  /* ================= 通知 ================= */

  Future<void> notify(String id, NoteKind kind, String title, String text, {String? route}) async {
    final old = _notes[id];
    // 时钟可能往回拨，所以比的是差多远，不是过没过。
    if (old != null &&
        old.sum == _sum(kind, title, text, route) &&
        (_now - old.at).abs() < kNoteSame.inSeconds) {
      return;
    }
    await _show(id, kind, title, text, route: route);
  }

  Future<void> unnotify(String id) async {
    final had = _notes.remove(id) != null;
    // 没记着也撤：可能是很久以前弹的，记录已经清掉了。
    await _cancel(id);
    if (had) await _keep();
  }

  static String _sum(NoteKind kind, String title, String text, String? route) =>
      shortId('n', '${kind.name}\n$title\n$text\n$route');

  /// 返回弹出去了没有。弹不出去不抛错：通知只是提个醒，不能连累正在办的事。
  Future<bool> _show(String id, NoteKind kind, String title, String text, {String? route}) async {
    final t = maskNote(title, _titleMax), b = maskNote(text, _textMax);
    if (t.isEmpty && b.isEmpty) return false;
    final me = (sum: _sum(kind, title, text, route), at: _now);
    _notes
      ..remove(id)
      ..[id] = me;
    while (_notes.length > _kNotesKept) {
      _notes.remove(_notes.keys.first);
    }
    try {
      await k.host.notifier.show(id, kind, t, b, route: route);
    } on Object {
      if (_notes[id] == me) _notes.remove(id);
      return false;
    }
    await _keep();
    _sweep();
    return true;
  }

  Future<void> _cancel(String id) async {
    try {
      await k.host.notifier.cancel(id);
    } on Object {
      // 撤不掉就留着，点了也只是打开一页过时的。
    }
  }

  /// 没人点的「去手机上点一下」，到时间收走。App 没在跑时没人收，下次启动补上。
  void _sweep() {
    _sweeper?.cancel();
    final stay = kNoteStay.inSeconds;
    int? next;
    for (final id in const [kOpenNote, kPageNote]) {
      final at = _notes[id]?.at;
      if (at == null) continue;
      final left = at + stay - _now;
      if (left <= 0 || left > stay) {
        unawaited(unnotify(id));
      } else if (next == null || left < next) {
        next = left;
      }
    }
    if (next != null && _live) _sweeper = Timer(Duration(seconds: next), _sweep);
  }

  /* ================= 打开别的 App ================= */

  static bool _safe(Uri? u) =>
      u != null &&
      u.scheme.isNotEmpty &&
      !_kBadSchemes.contains(u.scheme) &&
      (u.scheme != 'http' && u.scheme != 'https' || u.host.isNotEmpty);

  Future<EActSt> open(Uri uri, {Uri? fallback, required String title, required String text}) async {
    final ok = [uri, fallback].where(_safe).nonNulls.toList();
    if (ok.isEmpty) {
      throw const BrainError('这个链接手机打不开。到发链接的 App 里，点原来那条试试。', code: 'bad_link');
    }
    final to = ok.first, alt = ok.length > 1 ? ok.last : null;
    final o = k.host.opener;
    if (o.foreground) {
      if (await o.open(to, fallback: alt)) {
        // 早先弹的「点一下」没用了。
        if (_notes.containsKey(kOpenNote)) await unnotify(kOpenNote);
        return EActSt.handedOff;
      }
      if (o.foreground) {
        throw const BrainError('没打开。手机上可能没装这个 App，装好再按一次。', code: 'not_installed');
      }
      // 正要打开，人锁屏了或切走了：和在后台一样，改弹通知。
    }
    // 又按了一次就是又要一次，内容一样也重新弹。
    if (!await _show(kOpenNote, NoteKind.confirm, title, text, route: openRoute(to, alt))) throw _noNote;
    return EActSt.needPhone;
  }

  static const _noNote = BrainError('手机没弹出提示。打开手机上的 PISEN Next，再按一次。', code: 'no_note');

  /* ================= 自己办的三件 ================= */

  /// open_phone：请人到 App 里接着看。
  Future<void> page(Act a) async {
    final p = phonePage(a.req.arg ?? '');
    final String text;
    if (k.host.opener.foreground) {
      final b = AppBanner(p.title, '点这里接着看', route: p.route);
      k.banner.value = b;
      _bannerOff?.cancel();
      _bannerOff = Timer(kBannerStay, () {
        if (identical(k.banner.value, b)) k.banner.value = null;
      });
      text = '点手机屏幕最上面那一条，就能接着看。';
    } else {
      if (!await _show(kPageNote, NoteKind.confirm, p.title, '点一下，在手机上接着看。', route: p.route)) {
        throw _noNote;
      }
      text = '点手机上的通知，就能接着看。';
    }
    await a.put(EActSt.needPhone, title: '去手机上点一下', text: text);
  }

  /// 导航。平时归 trip 办，它有坐标；它没起来时才走到这里：按地名在地图里搜，让人自己挑。
  Future<void> nav(Act a) async {
    // arg 是地名，也可能是日程的编号；都没写就看按钮在哪场日程上。
    final said = a.req.arg ?? '', ev = k.agenda.byId(said);
    final at = said.isEmpty || ev != null ? (ev ?? k.agenda.byId(a.req.ref ?? ''))?.raw.place ?? '' : said;
    final place = cut(at, _placeMax);
    if (place.isEmpty) {
      throw const BrainError('还不知道要去哪。给这场日程填上地点，再按一次。', code: 'no_dest');
    }
    final st = await open(
      Uri.https('uri.amap.com', '/search', {'keyword': place, 'callnative': '1'}),
      title: '在地图里看怎么去',
      text: '点一下，打开地图。',
    );
    await a.put(st, title: st == EActSt.handedOff ? '已在手机上打开地图' : '去手机上点一下', text: '去$place');
  }

  /// 回拨。号码只有 call 那边知道；这里只管分派和把话说清楚。
  Future<void> callback(Act a) async {
    // 按钮在待办上时，ref 是那条待办，arg 写着是哪一通电话。
    final said = a.req.arg ?? '', ref = cardIdOk(said) ? said : a.req.ref;
    if (ref == null) throw const BrainError('不知道要回拨给谁。到手机的「通话」里点回拨。', code: 'no_number');
    final st = await k.calls.callback(ref);
    final (title, text) = switch (st) {
      EActSt.handedOff => ('已在手机上打开拨号盘', '在手机上按一下拨号键，才会打出去。'),
      EActSt.needPhone => ('去手机上点一下', '点手机上的通知，打开拨号盘。'),
      EActSt.failed => ('没打开拨号盘', '到手机自带的通话记录里直接拨。'),
      _ => (null, null),
    };
    await a.put(st, title: title, text: text);
  }
}
