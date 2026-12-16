/// 演示的名片：我的一张，和收来的几张。
library;

import '../api.dart';
import '../ids.dart';
import '../live.dart';
import 'world.dart';

/* 名片各项的字节数（02a 的 badge）。网页开头那一段用 .example，永远打不开。 */
const int _kNameBytes = 48;
const int _kLineBytes = 96;
const int _kTitleBytes = 64;
const int _kNoteBytes = 120;
const String _kPage = 'https://card.pisen.example/c/';

final class DemoBadge implements BadgeApi {
  DemoBadge(this.w) {
    if (w.seeded) _seed();
    publish();
  }

  void _seed() {
    _mine = MyBadge(
      name: '林先生',
      org: 'PISEN 品胜',
      title: '产品经理',
      phone: '138****6688',
      email: 'lin@pisen.example',
      note: '做会干活的手机配件',
      on: true,
      // 随机的一串，不用设备编号，免得被人挨个猜（调研 02 第 6.2 节）。
      url: Uri.parse('${_kPage}k7m2xq'),
      opened: 3,
    );
    final p = w.plan;
    peers.value = [
      PeerView(
        'pe-zhouqi',
        '周琪',
        org: '云帆包装',
        title: '客户经理',
        phone: '136****5521',
        email: 'zhou@yunfan.example',
        at: p.ago(11, 48),
      ),
      PeerView(
        'pe-zhaoning',
        '赵宁',
        org: '远山模具',
        title: '工程经理',
        phone: '135****9036',
        note: '磨砂那一道找他问排期',
        at: p.supply.subtract(const Duration(hours: 4, minutes: 40)),
        eventTitle: '模具厂沟通',
      ),
      PeerView(
        'pe-wangmin',
        '王敏',
        org: '星河智能',
        title: '采购总监',
        phone: '139****2207',
        email: 'wangmin@xinghe.example',
        at: p.at(-8, 15, 40),
        eventTitle: '秋季配件展',
      ),
      // 名字和公司都很长的、什么都没填的，各放一张，看排版挤不挤。
      PeerView(
        'pe-long',
        '亚历山大·欧阳明月',
        org: '示例精密五金制品（华南）有限公司深圳分公司',
        title: '高级大客户经理 兼 海外渠道负责人',
        phone: '137****4410',
        email: 'alexander.ouyang.mingyue@precision-hardware.example',
        note: '想要 5000 件以上的阶梯报价，让我们先寄两台样机过去，收件地址他回头发邮件。',
        at: p.at(-8, 14, 12),
        eventTitle: '秋季配件展',
      ),
      PeerView('pe-heyi', '何一', at: p.at(-12, 10, 3)),
    ];
  }

  final DemoWorld w;

  /// 用户存下的。网页开没开、为什么用不了，显示的时候再算。
  MyBadge _mine = const MyBadge();

  @override
  final Cell<MyBadge> mine = Cell(const MyBadge());
  @override
  final Cell<List<PeerView>> peers = Cell(const []);

  /// 换过几次链接。写成数出来的而不是随机的，截图才每次一样。
  int _links = 0;

  bool get _cloud => w.account.view.value.signedIn;

  (Level, String, Fix, String?) _web() {
    final b = _mine, now = w.now(), until = b.until;
    if (!_cloud) return (Level.plain, '还没有云端服务，扫码和碰一碰先用不了。', Fix.configure, 'cloud');
    if (until != null && now.isAfter(DateTime(until.year, until.month, until.day + 1))) {
      return (Level.warn, '过了你设的日子，网页已经自己关掉。', Fix.none, null);
    }
    if (!b.on) return (Level.plain, '网页关着，对方打不开。', Fix.none, null);
    if (!w.online) return (Level.warn, '手机没网，刚改的内容连上后再更新到网页。', Fix.retry, null);
    return (Level.ok, '网页开着，对方扫码或碰一碰就能看到。', Fix.none, null);
  }

  /// 登录、退出以后，网页能不能用会变。
  void publish() {
    final b = _mine;
    final (level, text, fix, arg) = _web();
    mine.value = MyBadge(
      name: b.name,
      org: b.org,
      title: b.title,
      phone: b.phone,
      email: b.email,
      note: b.note,
      showPhone: b.showPhone,
      showEmail: b.showEmail,
      until: b.until,
      // 没有云端就没有网页，名片只在背夹上亮，开关开着也没用。
      on: b.on && _cloud,
      url: b.url,
      opened: b.opened,
      webLevel: level,
      webText: text,
      webFix: fix,
      webArg: arg,
    );
  }

  @override
  Future<void> save(MyBadge b) async {
    final name = cut(b.name, _kNameBytes);
    if (name.isEmpty) throw const BrainError('名字不能空着。对方先看的就是名字。', code: 'empty_name');
    final on = b.on && _cloud;
    _mine = MyBadge(
      name: name,
      org: cut(b.org, _kLineBytes),
      title: cut(b.title, _kTitleBytes),
      phone: cut(b.phone, _kNameBytes),
      email: cut(b.email, _kLineBytes),
      note: cut(b.note, _kNoteBytes),
      showPhone: b.showPhone,
      showEmail: b.showEmail,
      until: b.until,
      on: b.on,
      url: _mine.url ?? (on ? _newLink() : null),
      opened: _mine.opened,
    );
    publish();
    if (b.on && !on) w.say('名片存好了', '名片网页要登录以后才有。背夹上照样能亮出来。');
  }

  Uri _newLink() => Uri.parse('$_kPage${shortId('c', 'demo-${_links++}').substring(2, 8)}');

  @override
  Future<void> renew() async {
    if (!_cloud) throw const BrainError('名片网页要登录以后才有。先去「账号」里登录。', code: 'no_cloud');
    w.needNet();
    await w.pause(kOverNet);
    final b = _mine;
    // 新链接还没有人打开过，次数从头数。
    _mine = MyBadge(
      name: b.name,
      org: b.org,
      title: b.title,
      phone: b.phone,
      email: b.email,
      note: b.note,
      showPhone: b.showPhone,
      showEmail: b.showEmail,
      until: b.until,
      on: b.on,
      url: _newLink(),
    );
    publish();
  }

  @override
  Future<void> removePeer(String id) async {
    peers.value = [
      for (final p in peers.value)
        if (p.id != id) p,
    ];
    w.today.dropPeer(id);
  }

  @override
  Future<String> peerCard(String id) async {
    final p = peers.value.where((p) => p.id == id).firstOrNull;
    if (p == null) throw const BrainError('这张名片已经删掉了。', code: 'gone');
    // vCard 里逗号、分号、反斜杠、换行有特别的意思，要转一下（RFC 2426 第 4 节）。
    String esc(String s) =>
        s.replaceAllMapped(RegExp(r'[\\,;]'), (m) => '\\${m[0]}').replaceAll(RegExp(r'\r?\n'), r'\n');
    final body = [
      'BEGIN:VCARD',
      'VERSION:3.0',
      'N:${esc(p.name)};;;;',
      'FN:${esc(p.name)}',
      if (p.org.isNotEmpty) 'ORG:${esc(p.org)}',
      if (p.title.isNotEmpty) 'TITLE:${esc(p.title)}',
      if (p.phone.isNotEmpty) 'TEL;TYPE=CELL:${esc(p.phone)}',
      if (p.email.isNotEmpty) 'EMAIL:${esc(p.email)}',
      'NOTE:${esc(['演示数据，号码打了星', if (p.note.isNotEmpty) p.note].join('。'))}',
      'END:VCARD',
      '',
    ].join('\r\n');
    return w.write('${p.name} 演示', 'vcf', body);
  }

  /// 导出用：我的名片，和收来的名片。
  Map<String, Object?> exportJson() => {
    'mine': {
      'name': _mine.name,
      'org': _mine.org,
      'title': _mine.title,
      'phone': _mine.phone,
      'email': _mine.email,
      'note': _mine.note,
    },
    'peers': [
      for (final p in peers.value)
        {
          'name': p.name,
          'org': p.org,
          'title': p.title,
          'phone': p.phone,
          'email': p.email,
          'note': p.note,
          'at': p.at.toIso8601String(),
        },
    ],
  };

  void wipe() {
    _mine = const MyBadge();
    peers.value = const [];
    publish();
  }
}
