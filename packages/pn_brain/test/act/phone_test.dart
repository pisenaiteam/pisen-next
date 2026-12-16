import 'dart:async';
import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/act/phone.dart';
import 'package:pn_brain/testing.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'act_rig.dart';

final Uri _meet = Uri.parse('dingtalk://dingtalkclient/page/join?code=abc 1');
final Uri _web = Uri.parse('https://meeting.example.com/j/a%20b?x=1%2B1&y=2');

extension on ActRig {
  List<({String id, NoteKind kind, String title, String body, String? route})> get notes => w.host.notes;

  Object? open(Uri uri, {Uri? fallback, String title = '去开会', String text = '点一下，打开钉钉会议。'}) {
    Object? out;
    unawaited(() async {
      try {
        out = await m.openOnPhone(uri, fallback: fallback, title: title, text: text);
      } on BrainError catch (e) {
        out = e;
      }
    }());
    settle();
    return out;
  }

  void notify(String id, String title, String text, {NoteKind kind = NoteKind.result, String? route}) {
    m.notify(id, kind, title, text, route: route);
    settle();
  }
}

/// 记下叫过几次「打开」，还能让通知弹不出来的手机。
class _Host extends FakeHost {
  _Host(super.now);
  final tries = <(Uri, Uri?)>[];
  bool mute = false;
  @override
  Future<bool> open(Uri uri, {Uri? fallback}) {
    tries.add((uri, fallback));
    return super.open(uri, fallback: fallback);
  }

  @override
  Future<void> show(String id, NoteKind kind, String title, String body, {String? route}) =>
      mute ? Future.error(StateError('denied')) : super.show(id, kind, title, body, route: route);
  @override
  Future<void> cancel(String id) => mute ? Future.error(StateError('denied')) : super.cancel(id);
}

(ActRig, _Host) _withHost(FakeAsync t) {
  final w = FakeWorld(at: t0, real: {'acts'});
  final h = _Host(w.now);
  final k = Kernel(host: h, hub: w.hub, store: w.store)..clip = w.bus;
  return (ActRig(t, world: w, kernel: k)..up(), h);
}

void main() {
  group('在手机上打开别的 App', () {
    actTest('手机正开着 App：直接打开，连同备用的网址；在后台一次都不去试', (t) {
      final (r, h) = _withHost(t);
      expect(r.open(_meet, fallback: _web), EActSt.handedOff);
      expect(h.opened, [_meet]);
      expect(h.tries, [(_meet, _web)]);
      expect(h.notes, isEmpty);
      // 在后台去试，App 那边会自己弹一条写不清楚的通知，盖住我们这条。
      h.front = false;
      expect(r.open(_meet, fallback: _web), EActSt.needPhone);
      expect(h.tries, hasLength(1));
      expect(h.notes.single.title, '去开会');
    });

    actTest('在后台：不硬开，弹一条能点的通知，点了先开 App、没装再开网页', (t) {
      final r = ActRig(t);
      r.w.host.front = false;
      expect(r.open(_meet, fallback: _web), EActSt.needPhone);
      expect(r.w.host.opened, isEmpty);
      final n = r.notes.single;
      expect((n.id, n.kind, n.title, n.body), ('open', NoteKind.confirm, '去开会', '点一下，打开钉钉会议。'));
      // App 的 host/opener.dart 按空格拆开：前面是编码过的备用网址，后面是要打开的。
      expect(n.route, startsWith('open:'));
      final parts = n.route!.substring(5).split(' ');
      expect(parts, hasLength(2));
      expect(Uri.decodeComponent(parts.first), '$_web');
      expect(Uri.parse(parts.last), _meet);

      // 又按了一次，就是又要一次：内容一样也重新弹。没有备用的就不带。
      r.open(_meet);
      expect(r.notes, hasLength(2));
      expect(r.notes.last.route, 'open:$_meet');

      // 后来直接打开了，那条通知撤掉。
      r.w.host.front = true;
      expect(r.open(_meet), EActSt.handedOff);
      expect(r.w.host.cancelled, ['open']);
      r.open(_meet);
      expect(r.w.host.cancelled, ['open']);
    });

    actTest('没装对方的 App：说清楚，不假装打开了', (t) {
      final r = ActRig(t);
      r.w.host.canOpen = false;
      final e = r.open(_meet)! as BrainError;
      expect((e.text, e.code), ('没打开。手机上可能没装这个 App，装好再按一次。', 'not_installed'));
      expect(r.notes, isEmpty);
    });

    actTest('正要打开时手机锁屏了：改弹通知', (t) {
      final r = ActRig(t);
      r.w.host.canOpen = false;
      scheduleMicrotask(() => scheduleMicrotask(() => r.w.host.front = false));
      expect(r.open(_meet), EActSt.needPhone);
      expect(r.notes.single.id, 'open');
    });

    actTest('会读文件、直接拨号、绕回自己的链接一律不开；备用的没问题就开备用的', (t) {
      final r = ActRig(t);
      for (final front in [true, false]) {
        r.w.host.front = front;
        for (final bad in [
          'file:///etc/hosts',
          'content://sms/inbox',
          'intent://x#Intent;end',
          'javascript:alert(1)',
          'data:text/html,x',
          'tel:13800138000',
          'TEL:13800138000',
          'sms:10086?body=x',
          'facetime:a@b.c',
          'pisennext://auth?code=1',
          'https:///nohost',
          '/no/scheme',
          '',
        ]) {
          final e = r.open(Uri.parse(bad))! as BrainError;
          expect((e.text, e.code), ('这个链接手机打不开。到发链接的 App 里，点原来那条试试。', 'bad_link'), reason: bad);
        }
      }
      expect((r.w.host.opened.length, r.notes.length), (0, 0));
      r.w.host.front = true;
      expect(r.open(Uri.parse('tel:13800138000'), fallback: _web), EActSt.handedOff);
      expect(r.open(_web, fallback: Uri.parse('file:///x')), EActSt.handedOff);
      expect(r.w.host.opened, [_web, _web]);
    });

    test('通知也弹不出来：不说「去手机上点一下」', () {
      fakeAsync((t) {
        final (r, h) = _withHost(t);
        h
          ..front = false
          ..mute = true;
        final e = r.open(_meet)! as BrainError;
        expect((e.text, e.code), ('手机没弹出提示。打开手机上的 PISEN Next，再按一次。', 'no_note'));
        r.press(ERun.openPhone, arg: 'badge');
        expect((r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.text), (EActSt.failed, e.text));
        // 别的模块弹通知失败，不会连累它。
        r.notify('ride', '司机到了', '公司南门');
        // 没弹出去的不算弹过。
        h.mute = false;
        r.notify('ride', '司机到了', '公司南门');
        expect(h.notes.single.title, '司机到了');
      });
    });

    actTest('没点的那条半小时后收走，重启也记得；时钟往回跳也不会一直留着', (t) {
      final a = ActRig(t);
      a.w.host.front = false;
      a.open(_meet);
      a.settle(const Duration(minutes: 29));
      expect(a.w.host.cancelled, isEmpty);
      a.settle(const Duration(minutes: 2));
      expect(a.w.host.cancelled, ['open']);

      a.open(_meet);
      a.settle(const Duration(minutes: 10));
      final b = ActRig(t, old: a);
      expect(b.w.host.cancelled, isEmpty);
      b.settle(const Duration(minutes: 21));
      expect(b.w.host.cancelled, ['open']);

      b.w.host.front = false;
      b.open(_meet);
      final c = FakeWorld(at: t0.subtract(const Duration(days: 1)), real: {'acts'});
      c.store.files.addAll(b.w.store.files);
      ActRig(t, world: c);
      expect(c.host.cancelled, ['open']);
    });
  });

  group('通知', () {
    actTest('同编号、同内容一小时内只弹一次，重启后又算出来也不弹；变了就更新', (t) {
      final a = ActRig(t);
      a
        ..notify('cr-1', '司机到了', '公司南门', kind: NoteKind.arrive, route: '/today')
        ..notify('cr-1', '司机到了', '公司南门', kind: NoteKind.arrive, route: '/today')
        ..notify('cr-2', '司机到了', '公司南门', kind: NoteKind.arrive, route: '/today');
      expect(a.notes.map((n) => n.id), ['cr-1', 'cr-2']);
      expect((a.notes.first.kind, a.notes.first.route), (NoteKind.arrive, '/today'));
      final b = ActRig(t, old: a)..notify('cr-1', '司机到了', '公司南门', kind: NoteKind.arrive, route: '/today');
      expect(b.notes, isEmpty);
      b
        ..notify('cr-1', '行程中', '18:45 到', kind: NoteKind.arrive, route: '/today')
        // 换回原来那句也是变了。
        ..notify('cr-1', '司机到了', '公司南门', kind: NoteKind.arrive, route: '/today');
      expect(b.notes.map((n) => n.title), ['行程中', '司机到了']);
      b
        ..settle(const Duration(minutes: 61))
        ..notify('cr-1', '司机到了', '公司南门', kind: NoteKind.arrive, route: '/today');
      expect(b.notes, hasLength(3));
    });

    actTest('撤掉以后，同样的内容又能弹；撤没有的也不出错', (t) {
      final r = ActRig(t)..notify('cc-1', '未接来电', '回个电话');
      r.m.unnotify('cc-1');
      r.m.unnotify('没有这一条');
      r.settle();
      expect(r.w.host.cancelled, ['cc-1', '没有这一条']);
      r.notify('cc-1', '未接来电', '回个电话');
      expect(r.notes, hasLength(2));
    });

    test('锁屏上看得见，所以网址去掉、长号码只留后四位；时间、价格、日期不动', () {
      for (final (raw, want) in [
        ('13800138000 打来的', '尾号 8000 打来的'),
        ('+8613800138000 打来的', '尾号 8000 打来的'),
        ('138 0013 8000 打来的', '尾号 8000 打来的'),
        ('138-0013-8000 打来的', '尾号 8000 打来的'),
        ('010-62345678', '010-尾号 5678'),
        ('会议号 123 456 789，进会', '会议号 尾号 6789，进会'),
        ('会议号 123-456-7890', '会议号 尾号 7890'),
        ('点 https://meeting.example.com/j/1?t=a&b=2，进会', '点 ，进会'),
        ('打开 dingtalk://x/y 再说', '打开  再说'),
        ('看 www.example.com/a', '看'),
        ('18:20 出发，约 ¥38，路上 25 分钟', '18:20 出发，约 ¥38，路上 25 分钟'),
        ('2026-12-16 14:30 的会', '2026-12-16 14:30 的会'),
        ('粤B12345 白色', '粤B12345 白色'),
        ('第一行\n第二行', '第一行 第二行'),
      ]) {
        expect(maskNote(raw, 240), want);
      }
      expect(maskNote('字' * 100, 96), '字' * 32);
    });

    actTest('存盘里没有通知的原文；空的不弹；存的条数有上限', (t) {
      final r = ActRig(t)
        ..notify('cc-1', '李娜打来的', '13800138000')
        ..notify('x', ' ', '');
      expect(r.notes.single.body, '尾号 8000');
      final text = utf8.decode(r.w.store.files['acts.json']!);
      expect(text, contains('cc-1'));
      expect(text, isNot(contains('李娜')));
      expect(text, isNot(contains('8000')));
      for (var i = 0; i < 80; i++) {
        r.notify('n-$i', '第 $i 条', '内容');
      }
      expect((r.saved['notes'] as Map<String, dynamic>).keys, [for (var i = 30; i < 80; i++) 'n-$i']);
    });

    actTest('别的模块一开始就弹通知，不会把还没读进来的存盘冲掉', (t) {
      final a = ActRig(t, before: (r) => r.m.on(ERun.dingJoin, (a) async {}))..up();
      a.press(ERun.dingJoin, ref: 'ev-1');
      final b = ActRig(t, old: a, before: (r) => r.m.notify('x', NoteKind.system, '在', '跑'));
      expect(b.savedActs, [('ac-1', 'success')]);
      expect(b.notes.single.id, 'x');
    });

    actTest('清空手机数据：弹过的全撤；解绑只撤还等着点的', (t) {
      final r = ActRig(t);
      r.w.host.front = false;
      r
        ..notify('cr-1', '司机到了', '公司南门')
        ..open(_meet);
      r.m.unbound();
      r.settle();
      expect(r.w.host.cancelled, ['open']);
      r.open(_meet);
      r.m.wipe();
      r.settle();
      expect(r.w.host.cancelled.skip(1), unorderedEquals(['cr-1', 'open']));
    });
  });

  group('去手机上接着看（open_phone）', () {
    test('每一种写法对到 App 的哪一页；认不出的回「今天」', () {
      for (final (arg, route) in [
        ('rec:r261126-1400-0001', '/records/minutes?id=r261126-1400-0001'),
        ('rec:m261126-1400-0001', '/records/memo?id=m261126-1400-0001'),
        ('rec:c261126-1400-0001', '/records/talk?id=c261126-1400-0001'),
        ('rec:p261126-1400-0001', '/records/call?id=p261126-1400-0001'),
        ('todo:td-1', '/records/todo?id=td-1'),
        ('event:ev-1', '/today/event?id=ev-1'),
        ('badge', '/card'),
        ('setup:dingtalk', '/services/edit?id=dingtalk'),
        ('setup:', '/services'),
        ('setup:不认识', '/services'),
        ('wifi:', '/device/wifi'),
        ('', '/today'),
        ('rec:', '/today'),
        ('rec:x1', '/today'),
        ('rec:r1&x=../..', '/today'),
        ('todo:a b', '/today'),
        ('http://x', '/today'),
        ('乱写的', '/today'),
      ]) {
        final p = phonePage(arg);
        expect(p.route, route, reason: arg);
        expect(p.title, isNotEmpty);
      }
      // 网络名什么字符都可能有，App 那边要能原样拿回来。
      for (final ssid in ['PISEN Office', '咖啡 & 茶?x=1#2', 'a+b%20', '家:5G']) {
        final u = Uri.parse(phonePage('wifi:$ssid').route);
        expect((u.path, u.queryParameters['ssid']), ('/device/wifi', ssid));
      }
    });

    actTest('在后台：弹通知，背夹上写「去手机上点一下」', (t) {
      final r = ActRig(t)..up();
      r.w.host.front = false;
      r.press(ERun.openPhone, arg: 'todo:td-1', confirmed: false);
      final n = r.notes.single;
      expect(
        (n.id, n.kind, n.title, n.body, n.route),
        ('page', NoteKind.confirm, '打开这条待办', '点一下，在手机上接着看。', '/records/todo?id=td-1'),
      );
      final p = r.clip.last('ac-1')!;
      expect((p.st, p.title, p.text), (EActSt.needPhone, '去手机上点一下', '点手机上的通知，就能接着看。'));
      expect(r.w.k.banner.value, isNull);
      // 再按一次再弹。
      r.press(ERun.openPhone, id: 'ac-2', arg: 'todo:td-1');
      expect(r.notes, hasLength(2));
    });

    actTest('App 正开着：掉一条横幅，十秒后收；别人换上的横幅不动', (t) {
      final r = ActRig(t)..up();
      r.press(ERun.openPhone, arg: 'setup:didi');
      final b = r.w.k.banner.value!;
      expect((b.title, b.text, b.route), ('把「滴滴」填好', '点这里接着看', '/services/edit?id=didi'));
      expect((r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.text), (EActSt.needPhone, '点手机屏幕最上面那一条，就能接着看。'));
      expect(r.notes, isEmpty);
      r.settle(const Duration(seconds: 10));
      expect(r.w.k.banner.value, isNull);

      r.press(ERun.openPhone, id: 'ac-2', arg: 'badge');
      const other = AppBanner('升级好了', '');
      r.w.k.banner.value = other;
      r.settle(const Duration(seconds: 20));
      expect(r.w.k.banner.value, same(other));
    });
  });

  group('导航、回拨', () {
    actTest('没人接导航时按地名在地图里搜；地名原样交过去', (t) {
      final r = ActRig(t)..up();
      r.w.agenda.events.value = [event('ev-1', place: '鹿港小镇 & 2 楼?a=1#x'), event('ev-2')];
      r.press(ERun.nav, ref: 'ev-1');
      final u = r.w.host.opened.single;
      expect((u.scheme, u.host, u.path), ('https', 'uri.amap.com', '/search'));
      expect(u.queryParameters, {'keyword': '鹿港小镇 & 2 楼?a=1#x', 'callnative': '1'});
      expect((r.clip.last('ac-1')!.st, r.clip.last('ac-1')!.title), (EActSt.handedOff, '已在手机上打开地图'));

      r.press(ERun.nav, id: 'ac-2', ref: 'ev-1', arg: '虹桥站');
      expect(r.w.host.opened.last.queryParameters['keyword'], '虹桥站');
      // arg 写的是日程编号，不能拿编号去搜地图。
      r.press(ERun.nav, id: 'ac-ev', ref: 'ev-2', arg: 'ev-1');
      expect(r.w.host.opened.last.queryParameters['keyword'], '鹿港小镇 & 2 楼?a=1#x');

      r.w.host.front = false;
      r.press(ERun.nav, id: 'ac-3', arg: '虹桥站');
      expect((r.clip.last('ac-3')!.st, r.clip.last('ac-3')!.title), (EActSt.needPhone, '去手机上点一下'));
      expect(r.notes.single.route, startsWith('open:https://uri.amap.com/search?'));

      for (final (i, ref) in ['ev-2', 'ev-9', null].indexed) {
        r.press(ERun.nav, id: 'ac-n$i', ref: ref);
        expect(
          (r.clip.last('ac-n$i')!.st, r.clip.last('ac-n$i')!.text, r.clip.last('ac-n$i')!.err),
          (EActSt.failed, '还不知道要去哪。给这场日程填上地点，再按一次。', 'no_dest'),
        );
      }
    });

    actTest('回拨交给电话那边，照它说的报；没写打给谁就说清楚', (t) {
      final calls = _Calls();
      final w = FakeWorld(at: t0, real: {'acts', 'calls'});
      w.k.calls = calls;
      final r = ActRig(t, world: w)..up();
      for (final (i, (st, title, text)) in [
        (EActSt.handedOff, '已在手机上打开拨号盘', '在手机上按一下拨号键，才会打出去。'),
        (EActSt.needPhone, '去手机上点一下', '点手机上的通知，打开拨号盘。'),
        (EActSt.failed, '没打开拨号盘', '到手机自带的通话记录里直接拨。'),
      ].indexed) {
        calls.st = st;
        r.press(ERun.callback, id: 'ac-$i', ref: 'p261126-1400-000$i');
        final p = r.clip.last('ac-$i')!;
        expect((p.st, p.title, p.text), (st, title, text));
      }
      // 按钮在待办上：ref 是待办，arg 写着是哪一通电话。arg 不是编号的不管。
      r.press(ERun.callback, id: 'ac-arg', ref: 'td-1', arg: 'p261126-1500-0001');
      r.press(ERun.callback, id: 'ac-todo', ref: 'td-2', arg: '回个电话');
      expect(calls.back, [
        'p261126-1400-0000',
        'p261126-1400-0001',
        'p261126-1400-0002',
        'p261126-1500-0001',
        'td-2',
      ]);
      r.press(ERun.callback, id: 'ac-none');
      expect(
        (r.clip.last('ac-none')!.st, r.clip.last('ac-none')!.text),
        (EActSt.failed, '不知道要回拨给谁。到手机的「通话」里点回拨。'),
      );
      calls.fail = const BrainError('这条记录没有号码。到手机的通话记录里拨。', code: 'no_number');
      r.press(ERun.callback, id: 'ac-x', ref: 'p1');
      expect(r.clip.last('ac-x')!.text, '这条记录没有号码。到手机的通话记录里拨。');
    });
  });

  actTest('埋点里不留地名、网址、号码、标题', (t) {
    final r = ActRig(t)..up();
    r.w.agenda.events.value = [event('ev-1', place: '鹿港小镇')];
    r
      ..press(ERun.nav, card: 'cj-1', ref: 'ev-1')
      ..press(ERun.openPhone, id: 'ac-2', card: 'cj-2', arg: 'wifi:PISEN Office')
      ..press(ERun.nav, id: 'ac-3', card: 'cj-3')
      ..open(_meet);
    expect(r.w.trace.steps, isNotEmpty);
    for (final s in r.w.trace.steps) {
      expect(s.s, matches(RegExp(r'^[a-zA-Z0-9_-]+$')));
    }
  });
}

class _Calls extends FakeCalls {
  EActSt st = EActSt.handedOff;
  BrainError? fail;
  @override
  Future<EActSt> callback(String ref) async {
    if (fail case final e?) throw e;
    back.add(ref);
    return st;
  }
}
