/// 和云端对账：心跳、名下的背夹、没报上去的。背夹说什么由测试定（ClipSim）。
library;

import 'dart:convert';

import 'package:pn_brain/src/account/consts.dart';
import 'package:pn_brain/src/account/wire.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'rig.dart';

const String kDev = '/v1/devices/$kId', kBeat = 'POST $kDev/heartbeat', kList = 'GET /v1/me/devices';
final String kBid = 'c1' * 16;

/// 登录着、绑着 [kId] 的一部手机，刚打开 App，背夹还没连上。云端和手机记的是一样的。
Future<void> settled(World w, {ClipPhase phase = ClipPhase.away}) async {
  await w.app.alone();
  await w.app.signIn();
  final me = w.cloud.accounts[kPhone]!, id = w.app.me!['phone'] as String;
  w.cloud.make(kId);
  w.cloud.issued[kBid] = (dev: kId, account: me, from: null, phoneId: id);
  w.cloud.bindings[kId] = Bound(kBid, me, id)..seen = true;
  w.app.keys['pn.account.me'] = jsonEncode({
    ...w.app.me!,
    'held': {'dev': kId, 'bid': kBid, 'by': 'cloud', 'signer': me, 'who': kMask},
  });
  await w.reopen().alone(phase);
  await pass(sec * 5);
  w.cloud.log.clear();
  w.app.banners.clear();
}

extension on World {
  Iterable<Hit> get beats => cloud.hits(kBeat);

  /// 断一次线再连上。
  Future<void> again() async {
    await app.sim.be(ClipPhase.away);
    await app.sim.be(ClipPhase.ready);
    await pass(sec);
  }

  /// 离上次问云端够久以后，回到前台。
  Future<void> front() async {
    await pass(kAskEvery + sec);
    app.host.frontTo(true);
    await pass(sec);
  }
}

List<UnbindProgress> ends(UnbindStage s, [String text = '']) => [
  const UnbindProgress(UnbindStage.check),
  UnbindProgress(s, text: text),
];

void main() {
  group('心跳', () {
    play('每次连上报一次，内容照接口说明；平时不多问', (w) async {
      await settled(w);
      w.app.sim.state = fakeState();
      await w.again();
      final b = w.beats.single.body;
      expect(b, {'st': 'bound', 'bind_id': kBid, 'fw': fakeState().fw.p4, 'batt': fakeState().batt});
      expect(w.app.banners, isEmpty);
      await w.again();
      expect(w.beats, hasLength(2));
      expect(w.cloud.hits(kList), isEmpty, reason: '刚问过名下的背夹，不用每次连上都问');
    });

    play('没登录、绑在本机、绑在别的号名下：都不报', (w) async {
      await settled(w);
      await w.app.acc.signOut();
      await w.again();
      expect(w.beats, isEmpty);
      await w.app.signIn(kOther);
      await w.again();
      expect(w.beats, isEmpty);
      w.app.keys['pn.account.me'] = w.app.keys['pn.account.me']!.replaceFirst('"by":"cloud"', '"by":"local"');
      await w.reopen().alone(ClipPhase.away);
      await w.again();
      expect(w.app.view.mode, AccountMode.local);
      expect(w.beats, isEmpty);
    });

    play('连上的时候没网：记着，网回来自己补报', (w) async {
      await settled(w);
      w.net = false;
      await w.again();
      expect(w.beats, isEmpty);
      expect(w.app.view.text, '手机没网，登录状态先用本机记的。');
      w.net = true;
      await pass(min);
      expect(w.beats, hasLength(1));
      expect(w.app.view.text, '已登录');
    });

    play('系统说有网、就是找不到云端（没接外网的 Wi-Fi）：越问越稀，不耗电', (w) async {
      await settled(w);
      for (final p in [kBeat, kList]) {
        w.cloud.fail(p, const WireFail(WireErr.offline), times: 500);
      }
      await w.again();
      await pass(const Duration(hours: 12));
      expect(w.cloud.log.length, inInclusiveRange(10, 60));
      w.cloud.bad.clear();
      await pass(const Duration(minutes: 31));
      expect(w.app.view.text, '已登录');
    });

    play('云端忙：留着以后再报；明说不认的不再缠着问', (w) async {
      await settled(w);
      w.cloud.fail(kBeat, CloudSim.reply(429, {'code': 'RATE_LIMIT', 'retry_after': 60}));
      await w.again();
      expect(w.beats, hasLength(1));
      await w.front();
      expect(w.beats, hasLength(2));
      await w.front();
      expect(w.beats, hasLength(2), reason: '报成了就不用再报');
    });

    play('云端没有这台：背夹照样用，账号页写清楚要恢复出厂；以后认了就改回来', (w) async {
      await settled(w);
      final b = w.cloud.bindings.remove(kId)!;
      w.cloud.issued.clear();
      await w.again();
      expect(w.app.view.text, '云端没有这台背夹的绑定记录。还连得上就照样能用；要解绑、换手机，先在背夹上恢复出厂，再重新添加。');
      expect(w.app.view.level, Level.warn);
      expect(w.app.sim.unbinds, 0, reason: '云端没给命令，不许自己去解绑');
      w.cloud.bindings[kId] = b;
      await w.again();
      expect(w.app.view.text, '已登录');
    });

    play('云端说对不上（swap）：横幅说一次，重开也不重复；对上以后再出事会重新说', (w) async {
      await settled(w);
      final b = w.cloud.bindings[kId]!..bid = 'ee' * 16;
      await w.again();
      await w.again();
      expect((w.app.banners.single.title, w.app.banners.single.route), ('背夹和云端对不上', '/device/swap'));
      await w.reopen().alone(ClipPhase.away);
      await w.again();
      expect(w.app.banners, isEmpty);
      b.bid = kBid;
      await w.again();
      b.bid = 'ee' * 16;
      await w.again();
      expect(w.app.banners, hasLength(1));
      expect(w.app.sim.unbinds, 0);
    });

    play('云端说要重新添加（readd）', (w) async {
      await settled(w);
      w.cloud.fail(kBeat, CloudSim.reply(200, {'state': 'BOUND', 'next': 'readd'}));
      await w.again();
      expect((w.app.banners.single.title, w.app.banners.single.route), ('背夹要重新添加', '/device/add'));
    });

    play('看不懂的回话：不动背夹，也不崩', (w) async {
      await settled(w);
      final other = w.cloud.unbindCmd('PSN-0000-0001', kBid), good = w.cloud.unbindCmd(kId, kBid);
      for (final j in <Json>[
        {},
        {'state': 1, 'next': 2, 'cmd': 3, 'ota': 4},
        {'state': 'x' * 500, 'next': '删除'},
        {'cmd': <String, dynamic>{}},
        {
          'cmd': {'t': 'zz', 's': 'zz'},
        },
        {
          'cmd': {'t': good['t'], 's': '00'},
        },
        {'cmd': other},
      ]) {
        w.cloud.fail(kBeat, CloudSim.reply(200, j));
        await w.again();
      }
      expect(w.app.sim.unbinds, 0);
      expect(w.app.banners, isEmpty);
      for (final s in w.app.trace.steps) {
        expect((s.s ?? '').length, lessThanOrEqualTo(24));
      }
    });

    play('等回话的时候退出登录了：这份回话不算数', (w) async {
      await settled(w);
      w.cloud.bindings[kId]!.state = 'UNBIND_PENDING';
      w.app.sim.onUnbind = () async => ends(UnbindStage.done);
      await w.app.sim.be(ClipPhase.ready);
      await w.app.acc.signOut();
      await pass(sec);
      expect(w.app.sim.unbinds, 0);
    });
  });

  group('转交解绑命令', () {
    play('给 link 的就是云端那一条，用完就收走', (w) async {
      await settled(w);
      w.cloud.bindings[kId]!.state = 'UNBIND_PENDING';
      SignedCmd? got;
      Object? again;
      w.app.sim.onUnbind = () async {
        final iss = await w.app.acc.issuer();
        got = await iss.unbind(kId, hexDecode(kBid));
        await w.app.sim.be(ClipPhase.none);
        return ends(UnbindStage.done);
      };
      await w.again();
      expect({'t': hexEncode(got!.bytes), 's': hexEncode(got!.sig)}, w.cloud.unbinds.values.single.wire);
      expect(w.cloud.hits('POST $kDev/unbind'), isEmpty);
      expect(w.app.banners.single.title, '背夹已经解绑');
      expect(w.app.me!['held'], isNull);
      // 以后用户自己点的解绑，要重新去云端签
      try {
        await (await w.app.acc.issuer()).unbind(kId, hexDecode(kBid));
      } on BindError catch (e) {
        again = e.code;
      }
      expect(again, isNull);
      expect(w.cloud.hits('POST $kDev/unbind'), hasLength(1));
    });

    play('背夹不认这条命令：说一次、怎么办，不会没完没了地再试', (w) async {
      await settled(w);
      w.cloud.bindings[kId]!.state = 'UNBIND_PENDING';
      w.app.sim.onUnbind = () async => ends(UnbindStage.failed, '背夹没认出这次解绑。在背夹的「设置」里恢复出厂，一样能清干净。');
      for (var i = 0; i < 5; i++) {
        await w.again();
      }
      expect(w.app.sim.unbinds, 1);
      expect(w.app.banners.single.title, '背夹没解绑成');
      expect(w.app.banners.single.text, '云端那边已经解绑。背夹没认出这次解绑。在背夹的「设置」里恢复出厂，一样能清干净。');
    });

    play('link 出错：当没解绑成，说怎么办', (w) async {
      await settled(w);
      w.cloud.bindings[kId]!.state = 'UNBIND_PENDING';
      w.app.sim.onUnbind = () async => throw StateError('坏了');
      await w.again();
      expect(w.app.banners.single.text, '云端那边已经解绑。让它靠近手机，到「背夹」页再点一次「解绑」。');
    });

    play('手机记的编号旧了：照背夹身上的改过来，按对的编号再要一条', (w) async {
      await settled(w);
      final now = 'd2' * 16, me = w.cloud.accounts[kPhone]!;
      w.cloud.issued[now] = (dev: kId, account: me, from: kBid, phoneId: w.app.me!['phone'] as String);
      w.cloud.bindings[kId]!.state = 'UNBIND_PENDING';
      final tried = <String>[];
      w.app.sim.onUnbind = () async {
        // link 报的是背夹身上的编号
        try {
          final c = await (await w.app.acc.issuer()).unbind(kId, hexDecode(now));
          tried.add(hexEncode(c.content.bindId!));
        } on BindError catch (e) {
          tried.add(e.code);
          return ends(UnbindStage.failed, e.userText);
        }
        return ends(UnbindStage.done);
      };
      await w.again();
      expect(tried, ['NOT_BOUND', now]);
      expect(w.app.banners.single.title, '背夹已经解绑');
      expect((w.app.me!['held'] as Json)['bid'], now);
    });
  });

  group('名下的背夹', () {
    play('回到前台十分钟内只问一次；手机时间往回跳也不会卡住', (w) async {
      await settled(w);
      for (var i = 0; i < 6; i++) {
        w.app.host.frontTo(true);
        await pass(min);
      }
      expect(w.cloud.hits(kList), hasLength(0));
      await pass(min * 5);
      w.app.host.frontTo(true);
      await pass(sec);
      expect(w.cloud.hits(kList), hasLength(1));
      w.skew = const Duration(days: -300);
      w.app.host.frontTo(true);
      await pass(sec);
      expect(w.cloud.hits(kList), hasLength(2));
      w.app.host.frontTo(true);
      await pass(sec);
      expect(w.cloud.hits(kList), hasLength(2));
    });

    play('云端回的怪东西：挑出来不要，长的截短，多的不要，时间离谱的当没有', (w) async {
      await settled(w);
      Json d(int i) => {
        'device_id': 'PSN-0000-${'$i'.padLeft(4, '0')}',
        'state': 'BOUND',
        'phone_id': 'ph-x',
        'phone_name': '长' * 200,
        'last_seen': 1 << 60,
      };
      w.cloud.fail(
        kList,
        CloudSim.reply(200, {
          'devices': [
            1,
            null,
            {'device_id': '../me', 'state': 'BOUND', 'phone_id': ''},
            {'device_id': 'PSN-0000-0001'},
            for (var i = 0; i < 50; i++) d(i),
          ],
        }),
      );
      await w.front();
      final all = w.app.view.devices;
      expect(all.length, inInclusiveRange(10, 20));
      expect(all.first.id, 'PSN-0000-0000');
      expect(all.first.seenAt, isNull);
      expect(utf8.encode(all.first.phone).length, lessThanOrEqualTo(64));
      for (final bad in <Object?>[null, 1, '{}', <String, dynamic>{}]) {
        w.cloud.fail(kList, CloudSim.reply(200, {'devices': bad}), times: 9);
        await w.front();
        expect(w.app.view.devices.length, all.length, reason: '看不懂就用上次的');
        w.cloud.bad.clear();
      }
    });

    play('在别处恢复过出厂（背夹不在身边）：说一次', (w) async {
      await settled(w);
      w.cloud.bindings[kId]!.state = 'RECLAIM';
      await w.front();
      await w.front();
      final b = w.app.banners.single;
      expect((b.title, b.text), ('背夹 07C2 恢复过出厂', '让它靠近手机，会问你是不是本人操作的。'));
      expect(w.app.view.devices.single.level, Level.warn);
    });

    play('换到别的手机上了：说一次；又换到第三部，再说一次', (w) async {
      await settled(w);
      w.cloud.bindings[kId]!.phoneId = 'ph-b';
      await w.front();
      await w.front();
      expect(w.app.banners.single.title, '背夹换到另一部手机上用了');
      w.cloud.bindings[kId]!.phoneId = 'ph-c';
      await w.front();
      expect(w.app.banners, hasLength(2));
      expect(w.app.sim.unbinds, 0, reason: '背夹正在那部手机上用着，不许转交解绑');
    });

    play('换号的时候问到一半：上一个号的名下背夹不会写进来', (w) async {
      await settled(w);
      await pass(kAskEvery);
      w.app.host.frontTo(true);
      await pass(ms * 10);
      await w.app.acc.signOut();
      await pass(sec);
      expect(w.app.view.devices, isEmpty);
      expect(w.app.file?['devices'], isNull);
    });
  });

  group('没报上去的', () {
    Future<Issuer> issuer(World w) => w.app.acc.issuer();
    EndedProof proof(World w, int ctr) => EndedProof(
      why: EEndedWhy.unbind,
      bindId: kBid,
      ctr: ctr,
      mac: hexEncode(
        Proof.ended(w.cloud.devices[kId]!.deviceKey, kId, hexDecode(kBid), EEndedWhy.unbind, ctr),
      ),
    );

    play('没网时先存着，同一份只存一次；重开、网回来，一份一份报上去', (w) async {
      await settled(w);
      w.net = false;
      final iss = await issuer(w);
      await iss.endReport(kId, proof(w, 1));
      await iss.endReport(kId, proof(w, 1));
      await iss.endReport(kId, proof(w, 2));
      await pass(sec);
      expect(w.app.file!['owed'], hasLength(2));
      final keys = {for (final o in w.app.file!['owed'] as List) (o as Json)['key']};
      w.cloud.log.clear();
      await w.reopen().alone(ClipPhase.away);
      await pass(min);
      expect(w.cloud.log, isEmpty);
      w.net = true;
      await pass(min * 31);
      final sent = w.cloud.hits('POST $kDev/end-report');
      expect({for (final h in sent) h.key}, keys);
      expect([for (final h in sent) h.body['ctr']], [1, 2]);
      expect(sent.first.body.keys, unorderedEquals(['why', 'bind_id', 'ctr', 'mac']));
      expect(w.cloud.proofs, 2);
      expect(w.app.file!['owed'], isNull);
    });

    play('服务器明说不收的丢掉；这会儿办不了的留着，不挡后面的', (w) async {
      await settled(w);
      final iss = await issuer(w);
      w.net = false;
      await iss.endReport(kId, proof(w, 1));
      await iss.unbindAck(kId, cmdId: hexDecode('ab' * 16), proof: hexDecode('cd' * 32));
      await iss.endReport(kId, proof(w, 3));
      await pass(sec);
      w.cloud.log.clear();
      w.cloud.fail('POST $kDev/end-report', 'internal');
      w.net = true;
      await pass(min * 2);
      // 第一份服务器出错留着，第二份说没有这条命令（丢掉），第三份成了
      expect(
        [
          for (final h in w.cloud.log)
            if (h.method == 'POST') h.path.split('/').last,
        ].take(3),
        ['end-report', 'unbind-ack', 'end-report'],
      );
      await pass(min * 31);
      expect(w.app.file!['owed'], isNull);
      expect(w.cloud.hits('POST $kDev/unbind-ack'), hasLength(1));
    });

    play('只能由原来那个号说的，换了号先留着', (w) async {
      await settled(w);
      w.app.disk.files['account.json'] = utf8.encode(
        jsonEncode({
          'owed': [
            {
              'path': '$kDev/bind-confirm',
              'body': {'bind_id': kBid, 'mac': 'aa' * 32, 'fw': '1'},
              'key': 'ik-1',
              'account': w.cloud.accounts[kPhone],
            },
          ],
        }),
      );
      await w.reopen().alone();
      await w.app.signIn(kOther);
      await pass(min * 31);
      expect(w.cloud.hits('POST $kDev/bind-confirm'), isEmpty);
      expect(w.app.file!['owed'], hasLength(1));
      await w.app.signIn();
      expect(w.cloud.hits('POST $kDev/bind-confirm').single.key, 'ik-1');
      expect(w.app.file!['owed'], isNull);
    });

    play('最多留 16 份，丢最早的；手机存满了也照样先报', (w) async {
      await settled(w);
      w.net = false;
      final iss = await issuer(w);
      for (var i = 1; i <= 20; i++) {
        await iss.endReport(kId, proof(w, i));
      }
      final all = w.app.file!['owed'] as List;
      expect(all, hasLength(kOwedKeep));
      expect(((all.first as Json)['body'] as Json)['ctr'], 5);
      await pass(sec);
      w.net = true;
      w.app.disk.broken = true;
      await expectLater(iss.endReport(kId, proof(w, 21)), throwsStateError, reason: '没存下要让 link 知道，它那份才不删');
      await pass(sec * 3);
      expect(w.cloud.hits('POST $kDev/end-report').map((h) => h.body['ctr']), contains(21));
    });
  });
}
