/// 生成 protocol/fixtures/*.json，C 和 Dart 的测试共用。每个文件的格式见 docs/交接/pn_protocol.md。
/// 顺带生成 test/ops.dart（操作名到解码函数的表）。改了 protocol.json 就跑一次。
///
///   dart run tool/gen_fixtures.dart           重写
///   dart run tool/gen_fixtures.dart --check   只核对是不是最新
///
/// 这里的结果不能只靠 Dart 自己证明：protocol/fixtures/verify.py 用 Python 的 zlib、hmac 和 OpenSSL 独立复算一遍。
library;

import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import 'gen_messages.dart';

const _warn = '仅测试：里面的密钥都是由固定文字推出来的，谁都能算，不许用在真机上。';

/// 由名字推出来的测试字节，每次生成都一样。
Uint8List t(String label, int n) {
  final out = BytesBuilder();
  for (var i = 0; out.length < n; i++) {
    out.add(sha256(utf8.encode('pn fixture $label $i')));
  }
  return out.takeBytes().sublist(0, n);
}

String hx(List<int> b) => hexEncode(b);
Uint8List js(Object o) => utf8.encode(jsonEncode(o));
Uint8List flip(Uint8List b, int at) => Uint8List.fromList(b)..[at] ^= 1;

void main(List<String> args) {
  final root = File.fromUri(Platform.script).parent.parent.parent.parent.path;
  final proto = jsonDecode(File('$root/protocol/protocol.json').readAsStringSync()) as Map<String, dynamic>;
  final samples = <String, Object>{
    'crc.json': _crc(),
    'frames.json': _frames(),
    'usb.json': _usb(),
    'session.json': _session(),
    'proof.json': _proof(),
    'sign.json': _sign(),
    'lan.json': _lan(),
    'ogg.json': _ogg(),
    'messages.json': genMessages(proto),
  };
  final files = {
    for (final e in samples.entries)
      'protocol/fixtures/${e.key}': '${const JsonEncoder.withIndent(' ').convert(e.value)}\n',
    'packages/pn_protocol/test/ops.dart': _opsTable(proto),
  };
  var stale = 0;
  for (final MapEntry(key: name, value: text) in files.entries) {
    final f = File('$root/$name');
    if (f.existsSync() && f.readAsStringSync() == text) continue;
    stale++;
    if (args.contains('--check')) {
      stdout.writeln('不是最新：$name');
    } else {
      f.writeAsStringSync(text);
      stdout.writeln('写入 $name ${text.length ~/ 1024} KB');
    }
  }
  if (args.contains('--check') && stale > 0) {
    stdout.writeln('请在 packages/pn_protocol 里跑 dart run tool/gen_fixtures.dart');
    exitCode = 1;
  } else if (stale == 0) {
    stdout.writeln('样本都是最新的');
  }
}

String _opsTable(Map<String, dynamic> proto) {
  String cls(String op) => '${op.split('_').map((w) => w[0].toUpperCase() + w.substring(1)).join()}Req';
  final ops = [for (final o in proto['ops'] as List<dynamic>) (o as Map<String, dynamic>)['op'] as String];
  return '''
// 由 tool/gen_fixtures.dart 生成，不要手改。
import 'package:pn_protocol/pn_protocol.dart';

/// 操作名到请求的解码函数。
final Map<String, ClipRequest<Object?> Function(Map<String, dynamic>)> kOps = {
${[for (final op in ops) "  '$op': ${cls(op)}.fromJson,"].join('\n')}
};
''';
}

/* ---------------- crc ---------------- */

Object _crc() {
  final datas = {
    'empty': Uint8List(0),
    'check': ascii.encode('123456789'),
    'all_bytes': Uint8List.fromList(List.generate(256, (i) => i)),
    'zeros_64': Uint8List(64),
    'random_1000': t('crc', 1000),
  };
  final parts = [t('p0', 100), t('p1', 1), t('p2', 333)];
  var run = 0;
  return {
    'about': 'crc32 = IEEE（zlib 的 crc32）；crc16 = CCITT-FALSE（USB 外层）。chain 是接着上一段继续算。',
    'crc32': [
      for (final e in datas.entries) {'name': e.key, 'hex': hx(e.value), 'crc': crc32(e.value)},
    ],
    'crc32_chain': [
      for (final p in parts) {'hex': hx(p), 'crc': run = crc32(p, run)},
    ],
    'crc16': [
      for (final e in datas.entries) {'name': e.key, 'hex': hx(e.value), 'crc': crc16Usb(e.value)},
    ],
  };
}

/* ---------------- 分帧 ---------------- */

Object _item(FrameItem i) => switch (i) {
  final CtlMessage m => {'kind': 'ctl', 'id': m.id, 'ack': m.isAck, 'need_ack': m.needAck, 'body': hx(m.body)},
  final VoicePacket v => {'kind': 'voice', 'stream': v.stream, 'seq': v.seq, 'lost': v.lost, 'body': hx(v.data)},
  final FileChunk c => {'kind': 'file', 'xfer': c.xfer, 'off': c.off, 'last': c.last, 'body': hx(c.data)},
};

Object _frames() {
  final small = js({'op': 'state_get'});
  final body = js({
    'op': 'card_del',
    'id': 'c-20261216-1430',
    'why': '会议改到下午四点了',
  });
  List<Uint8List> ctl(Uint8List b, int id, int max, {bool ack = false, bool need = true}) =>
      sliceCtl(b, id: id, maxFrame: max, isAck: ack, needAck: need);

  Object slice(String name, Map<String, Object> args, Uint8List body, List<Uint8List> frames) =>
      {'name': name, ...args, 'body': hx(body), 'frames': frames.map(hx).toList()};
  Object sliceOf(String name, Uint8List b, int id, int max, {bool ack = false, bool need = true}) => slice(
    name,
    {'kind': 'ctl', 'max_frame': max, 'id': id, 'ack': ack, 'need_ack': need},
    b,
    ctl(b, id, max, ack: ack, need: need),
  );
  Object sliceV(String name, Uint8List b, int stream, int seq, int max) => slice(
    name,
    {'kind': 'voice', 'max_frame': max, 'stream': stream, 'seq': seq},
    b,
    sliceVoice(b, stream: stream, seq: seq, maxFrame: max),
  );
  Object sliceF(String name, Uint8List b, int xfer, int off, bool last) =>
      slice(name, {'kind': 'file', 'xfer': xfer, 'off': off, 'last': last}, b, [fileFrame(xfer, off, b, last: last)]);

  Object parse(String name, List<Uint8List> frames) {
    final p = FrameParser();
    final items = parseFrames(frames, p);
    return {
      'name': name,
      'frames': frames.map(hx).toList(),
      'items': items.map(_item).toList(),
      'bad': p.badFrames,
      'lost_voice': p.lostVoice,
    };
  }

  final big = t('ctl 8192', 8192);
  final m = ctl(body, 7, 40); // 三片以上
  final next = ctl(small, 8, 40);
  final over = flip(m[0], 6); // 声明的总长改小 1
  final v = [for (var i = 0; i < 6; i++) t('opus $i', 60)];
  Uint8List one(int s, int seq, int i) => sliceVoice(v[i], stream: s, seq: seq, maxFrame: 244).single;
  final longV = sliceVoice(t('opus long', 300), stream: 3, seq: 11, maxFrame: 120);
  final noLast = Uint8List.fromList(ctl(small, 9, 244).single)..[2] = FrameFlag.first | FrameFlag.needAck;
  final emptyLast = Uint8List.fromList(noLast.sublist(0, 8))..[2] = FrameFlag.last | FrameFlag.needAck;
  final chunks = [t('file 0', 50), t('file 1', 50)];

  Object tcp(String name, List<LinkFrame> frames, List<int> cuts) {
    final all = concatAll([for (final f in frames) TcpCodec.encode(f.chan, f.bytes)]);
    final pts = [0, ...cuts, all.length];
    return {
      'name': name,
      'chunks': [for (var i = 0; i + 1 < pts.length; i++) hx(all.sublist(pts[i], pts[i + 1]))],
      'frames': [for (final f in frames) {'chan': f.chan, 'hex': hx(f.bytes)}],
    };
  }

  return {
    'about':
        'slice：把 body 切成 frames。parse：按顺序喂 frames，应得到 items；bad = 有几帧让拆帧器丢了东西'
        '（它自己，或者上一条没收完的），lost_voice = 按序号跳变数出来的语音丢包。tcp：外层怎么切块都得到同样的 frames。',
    'slice': [
      sliceOf('一帧装得下', small, 1, 244),
      sliceOf('按 MTU 23 切成很多片', body, 2, 20),
      sliceOf('刚好装满两片', t('exact', 2 * 36), 3, 44),
      sliceOf('多一个字节就多一片', t('exact+1', 2 * 36 + 1), 4, 44),
      sliceOf('应答', js({'ok': true}), 0x1234, 244, ack: true, need: false),
      sliceOf('不要应答的推送，消息号 0', js({'type': 'time_req', 'why': 'rtc'}), 0, 244, need: false),
      sliceOf('最大的一条 8192 字节', big, 65535, 4096),
      sliceV('一个 Opus 包', v[0], 7, 65535, 244),
      sliceV('一个包切四片', t('opus 300', 300), 8, 0, 100),
      sliceF('偏移跨过低 16 位', chunks[0], 5, 0x00012345, false),
      sliceF('最后一块', chunks[1], 255, 0xFFFF0000, true),
      sliceF('空文件', Uint8List(0), 1, 0, true),
    ],
    'parse': [
      parse('正常', [...m, ...next]),
      parse('缺首片，后面的每片都丢', [...m.skip(1), ...next]),
      parse('中间丢一片，收尾时长度不够', [m.first, m.last, ...next]),
      parse('上一条没收完就来了新首片', [m[0], m[1], ...next]),
      parse('加起来超过声明的长度', [over, ...m.skip(1), ...next]),
      parse('中途换了消息号', [m[0], flip(m[1], 4), ...next]),
      parse('中途换了总长', [m[0], flip(m[1], 6), ...next]),
      parse('声明 8193 字节', [
        Uint8List.fromList([0x43, 1, 9, 0, 1, 0, 0x01, 0x20, 0x7B]),
        ...next,
      ]),
      parse('声明 0 字节', [
        Uint8List.fromList([0x43, 1, 11, 0, 1, 0, 0, 0]),
        ...next,
      ]),
      parse('不满 8 字节', [Uint8List(0), next.single.sublist(0, 7), ...next]),
      parse('版本不对', [flip(next.single, 1), ...next]),
      parse('魔数不认识', [flip(next.single, 0), ...next]),
      parse('末片可以是空的', [noLast, emptyLast]),
      parse('标志里不认识的位要忽略', [Uint8List.fromList(next.single)..[2] |= 0xF0]),
      parse('语音：两条流交叉', [
        one(1, 1, 0),
        longV[0],
        one(1, 2, 1),
        longV[1],
        longV[2],
        one(1, 3, 2),
      ]),
      parse('语音：序号回绕不算丢', [one(1, 65534, 0), one(1, 65535, 1), one(1, 0, 2), one(1, 1, 3)]),
      parse('语音：丢了两包', [one(1, 5, 0), one(1, 8, 1)]),
      parse('语音：重复和迟到的都丢掉', [one(1, 5, 0), one(1, 5, 0), one(1, 6, 1), one(1, 5, 0), one(1, 7, 2)]),
      parse('语音：一包没收完就来了下一包', [one(3, 10, 0), longV[0], one(3, 12, 1)]),
      parse('文件：和控制消息混着来', [
        fileFrame(9, 0, chunks[0]),
        ...m,
        fileFrame(9, 50, chunks[1], last: true),
      ]),
    ],
    'tcp': [
      tcp('一次到齐', [LinkFrame(Chan.ctlRx, m[0]), LinkFrame(Chan.ctlRx, m[1])], []),
      tcp('在通道、长度、内容中间切开', [LinkFrame(Chan.ctlRx, m[0]), LinkFrame(Chan.bulkRx, one(1, 1, 0))], [1, 2, 9, 44]),
      tcp('读 dev_info：长度为 0 的帧', [LinkFrame(Chan.devInfo, Uint8List(0)), LinkFrame(Chan.link, js({'lc': 'pair'}))], []),
    ],
  };
}

Uint8List concatAll(List<Uint8List> l) {
  final b = BytesBuilder();
  l.forEach(b.add);
  return b.takeBytes();
}

/* ---------------- USB 外层 ---------------- */

Object _usb() {
  final a = LinkFrame(Chan.ctlRx, sliceCtl(js({'op': 'fac_info'}), id: 1, maxFrame: 244, needAck: true).single);
  final b = LinkFrame(Chan.link, js({'lc': 'usb'}));
  // 内容里有 0x7E，外层不转义
  final c = LinkFrame(Chan.bulkRx, fileFrame(1, 0x7E7E, Uint8List.fromList([0x7E, 0x10, 0x7E, 0x7E, 0x01, 0x00, 0x7E])));
  final r = LinkFrame(Chan.devInfo, Uint8List(0));
  Uint8List e(LinkFrame f) => UsbCodec.encode(f.chan, f.bytes);

  Object dec(String name, List<Object> steps) {
    final u = UsbCodec();
    final out = <LinkFrame>[];
    for (final s in steps) {
      out.addAll(s is Uint8List ? u.add(s) : u.idle());
    }
    return {
      'name': name,
      'steps': [for (final s in steps) s is Uint8List ? {'rx': hx(s)} : {'idle': true}],
      'frames': [for (final f in out) {'chan': f.chan, 'hex': hx(f.bytes)}],
      'bad': u.badFrames,
    };
  }

  const idle = 0;
  final fakeHead = Uint8List.fromList([0x7E, 0x10, 0xFF, 0x0F]); // 假的帧头，说后面有 4095 字节
  return {
    'about':
        '0x7E ‖ 通道 ‖ u16 长度 ‖ 帧 ‖ u16 CRC16-CCITT-FALSE（算 通道‖长度‖帧，小端存放）。'
        'decode：依次执行 steps，rx = 收到这些字节，idle = 100 ms 没有新字节；应解出 frames。bad = 丢掉了几个 0x7E。',
    'encode': [
      for (final f in [a, b, c, r]) {'chan': f.chan, 'frame': hx(f.bytes), 'hex': hx(e(f))},
    ],
    'decode': [
      dec('一次到齐', [concatAll([e(a), e(b), e(c), e(r)])]),
      dec('一个字节一个字节来', [for (final x in e(c)) Uint8List.fromList([x])]),
      dec('从一帧的中间开始', [concatAll([e(a).sublist(9), e(b), e(c)])]),
      dec('前面有日志杂字', [concatAll([ascii.encode('I (312) boot: ok\r\n'), e(a)])]),
      dec('坏了一个字节，后面的不受影响', [concatAll([flip(e(a), 12), e(b)])]),
      dec('通道不认识', [concatAll([Uint8List.fromList([0x7E, 0x77]), e(a)])]),
      dec('长度超过 4096', [concatAll([Uint8List.fromList([0x7E, 0x10, 0x01, 0x10]), e(a)])]),
      dec('假帧头压住了真命令，空闲后放出来', [concatAll([fakeHead, e(a)]), idle]),
      dec('只来了半帧，空闲后丢掉，下一帧正常', [e(a).sublist(0, 20), idle, e(b)]),
    ],
  };
}

/* ---------------- 会话 ---------------- */

Object _session() {
  Object one(String name, String seed) {
    final key = t('$seed bind_key', 32), bid = t('$seed bind_id', 16);
    final na = t('$seed n_app', 16), nc = t('$seed n_clip', 16);
    final app = SessionMac.app(key, na, nc, bid), clip = SessionMac.clip(key, na, nc, bid);
    return {
      'name': name,
      'bind_key': hx(key),
      'bind_id': hx(bid),
      'n_app': hx(na),
      'n_clip': hx(nc),
      'app_mac': hx(app),
      'clip_mac': hx(clip),
      'hello': {'op': 'hello', 'n_app': hx(na), 'proto': kProtoVersion, 'app_ver': '1.0.0', 'platform': 'ios'},
      'hello_rsp': {
        'ok': true,
        'data': {'n_clip': hx(nc), 'device_id': 'PSN-4E1A-07C2', 'proto': kProtoVersion, 'fw': '0.1.0', 'st': 'bound'},
      },
      'auth': {'op': 'auth', 'mac': hx(app)},
      'wrong_app_mac': [
        {'why': '两个随机数的顺序写反', 'mac': hx(SessionMac.app(key, nc, na, bid))},
        {'why': '把背夹的那份弹回来', 'mac': hx(clip)},
        {'why': '换了绑定编号', 'mac': hx(SessionMac.app(key, na, nc, flip(bid, 0)))},
        {'why': '换了密钥', 'mac': hx(SessionMac.app(flip(key, 31), na, nc, bid))},
      ],
    };
  }

  return {
    'about':
        'app_mac = H(bind_key, "app" ‖ n_clip ‖ n_app ‖ bind_id)；clip_mac = H(bind_key, "clip" ‖ n_app ‖ n_clip ‖ bind_id)。'
        'wrong_app_mac 里的每一个都要回 bad_sig，连续 3 次断开。',
    'warn': _warn,
    'cases': [one('一', 's1'), one('二', 's2')],
  };
}

/* ---------------- 背夹的证明 ---------------- */

Object _proof() {
  const id = 'PSN-4E1A-07C2';
  final key = t('device_key', 32);
  final chal = t('chal', 16), bid = t('bind_id', 16), cmd = t('cmd_id', 16), nonce = t('nonce', 16);
  return {
    'about':
        'mac = H(device_key, 用途 ‖ device_id ‖ …)，拼法见 docs/02-协议.md 5.3。msg 是参与计算的完整字节，对不上时先比它。',
    'warn': _warn,
    'device_key': hx(key),
    'device_id': id,
    'chal': hx(chal),
    'bind_id': hx(bid),
    'cmd_id': hx(cmd),
    'nonce': hx(nonce),
    'cases': [
      for (final (kind, extra, tail, mac) in <(String, Map<String, Object>, List<int>, Uint8List)>[
        ('info', {}, chal, Proof.info(key, id, chal)),
        ('bind', {}, bid, Proof.bind(key, id, bid)),
        ('unbind', {}, [...bid, ...cmd], Proof.unbind(key, id, bid, cmd)),
        (
          'ended',
          {'why': 1, 'ctr': 3},
          [...bid, 1, 3, 0, 0, 0],
          Proof.ended(key, id, bid, EEndedWhy.unbind, 3),
        ),
        (
          'ended',
          {'why': 2, 'ctr': 0x01020304},
          [...bid, 2, 4, 3, 2, 1],
          Proof.ended(key, id, bid, EEndedWhy.reset, 0x01020304),
        ),
        ('cloud', {}, nonce, Proof.cloud(key, id, nonce)),
      ])
        {
          'kind': kind,
          ...extra,
          'msg': hx([...ascii.encode(kind), ...ascii.encode(id), ...tail]),
          'mac': hx(mac),
        },
    ],
  };
}

/* ---------------- 签名 ---------------- */

Object _sign() {
  const id = 'PSN-4E1A-07C2';
  final keys = {
    Kid.cloud1: P256KeyPair.fromPrivate(t('kid 1', 32)),
    Kid.cloud2: P256KeyPair.fromPrivate(t('kid 2', 32)),
    Kid.ota: P256KeyPair.fromPrivate(t('kid 3', 32)),
    Kid.local: P256KeyPair.fromPrivate(t('kid 255', 32)),
  };
  final bid = t('bind_id', 16), nb = t('new_bind_id', 16), chal = t('chal', 16), cmd = t('cmd_id', 16);
  final tag = t('account_tag', 8), sha = t('fw sha256', 32);
  const iat = 1797379200; // 2026-12-16 00:00:00 UTC

  Object one(String name, int kid, Uint8List bytes, Map<String, Object> f) {
    final k = keys[kid]!;
    final sig = k.sign(bytes);
    return {
      'name': name,
      'typ': bytes[3],
      'kid': kid,
      'fields': f,
      'bytes': hx(bytes),
      'sha256': hx(sha256(bytes)),
      'sig': hx(sig),
      // 把 bytes 或 sig 里这些位置的字节异或 1，验签都必须失败
      'flip_bytes': [0, 3, 4, 8, bytes.length ~/ 2, bytes.length - 1],
      'flip_sig': [0, 31, 32, 63],
    };
  }

  Object token(String name, int kid, String mask) => one(
    name,
    kid,
    SignBytes.token(kid: kid, deviceId: id, bindId: bid, accountTag: tag, chal: chal, iat: iat, acctMask: mask),
    {
      'device_id': id,
      'bind_id': hx(bid),
      'account_tag': hx(tag),
      'chal': hx(chal),
      'iat': iat,
      'exp': iat + Lim.bindTokenTtlS,
      'acct_mask': mask,
    },
  );
  Object renew(String name, int typ, int kid) => one(
    name,
    kid,
    SignBytes.renew(typ: typ, kid: kid, deviceId: id, bindId: bid, chal: chal, newBindId: nb, iat: iat),
    {'device_id': id, 'bind_id': hx(bid), 'chal': hx(chal), 'new_bind_id': hx(nb), 'iat': iat},
  );
  Object ota(EOtaTarget target, String ver, int size) => one(
    '升级包 ${target.wire}',
    Kid.ota,
    SignBytes.ota(target: target, version: ver, size: size, sha256: sha),
    {'target': target.index + 1, 'ver': ver, 'size': size, 'sha256': hx(sha)},
  );

  final good = SignBytes.token(
    kid: 1,
    deviceId: id,
    bindId: bid,
    accountTag: tag,
    chal: chal,
    iat: iat,
    acctMask: '138****6688',
  );
  return {
    'about':
        'bytes 是要签的内容；sig = ECDSA-P256(SHA-256(bytes))，r‖s 64 字节大端；pub = X‖Y 64 字节大端。'
        '签名的随机数按 RFC 6979 推出，所以同样的输入永远得到同样的 sig；固件只需要验签。',
    'warn': _warn,
    'keys': [
      for (final e in keys.entries) {'kid': e.key, 'priv': hx(e.value.privateKey), 'pub': hx(e.value.publicKey)},
    ],
    'cases': [
      token('绑定令牌，云端第一把', Kid.cloud1, '138****6688'),
      token('绑定令牌，本机签发，中文账号名', Kid.local, '这台手机'),
      token('绑定令牌，账号名为空', Kid.cloud2, ''),
      one(
        '解绑',
        Kid.cloud1,
        SignBytes.unbind(kid: Kid.cloud1, deviceId: id, bindId: bid, cmdId: cmd, iat: iat),
        {'device_id': id, 'bind_id': hx(bid), 'cmd_id': hx(cmd), 'iat': iat},
      ),
      renew('换手机', SignTyp.swap, Kid.cloud1),
      renew('换会话密钥', SignTyp.rekey, Kid.local),
      ota(EOtaTarget.p4, '0.1.0', 3456789),
      ota(EOtaTarget.c6, '0.1.0-rc.2', 1550000),
      ota(EOtaTarget.res, '2026.12.16', 0xFFFFFFFF),
    ],
    // 布局本身就不对的，验签之前就该拒绝
    'malformed': [
      {'why': '少最后一个字节', 'bytes': hx(good.sublist(0, good.length - 1))},
      {'why': '多一个字节', 'bytes': hx([...good, 0])},
      {'why': '开头不是 PN1', 'bytes': hx(flip(good, 2))},
      {'why': 'typ 不认识', 'bytes': hx(Uint8List.fromList(good)..[3] = 9)},
      {'why': '设备 ID 的长度写大了', 'bytes': hx(Uint8List.fromList(good)..[5] = 200)},
      {'why': '空的', 'bytes': ''},
    ],
  };
}

/* ---------------- 局域网 ---------------- */

Object _lan() {
  final key = t('s1 bind_key', 32), sid = t('lan sid', 16), na = t('s1 n_app', 16), nc = t('s1 n_clip', 16);
  final a2c = SessionMac.lanA2c(key, sid, na, nc), c2a = SessionMac.lanC2a(key, sid, na, nc);
  List<Object> dir(String name, Uint8List k, List<LinkFrame> frames) {
    final s = LanSealer(k);
    return [
      for (final (i, f) in frames.indexed)
        {'dir': name, 'n': i, 'chan': f.chan, 'frame': hx(f.bytes), 'record': hx(s.seal(f.chan, f.bytes))},
    ];
  }

  final first = js({'lc': 'lan'});
  final rec0 = (LanSealer(a2c)..seal(Chan.link, first)).seal(Chan.link, first);
  return {
    'about':
        'k_a2c、k_c2a 的推法见 docs/02-协议.md 第 8 节。record = u16 长度 ‖ 密文 ‖ 16 字节标签，长度 = 密文 + 标签；'
        '随机数 = 4 字节 0 ‖ u64 小端 n；附加数据 = 那 2 字节长度；明文 = 通道 ‖ frame。',
    'warn': _warn,
    'bind_key': hx(key),
    'sid': hx(sid),
    'n_app': hx(na),
    'n_clip': hx(nc),
    'k_a2c': hx(a2c),
    'k_c2a': hx(c2a),
    'records': [
      ...dir('a2c', a2c, [
        LinkFrame(Chan.link, first),
        LinkFrame(
          Chan.ctlRx,
          sliceCtl(js({'op': 'xfer_ack', 'xfer': 1, 'off': 32768, 'crc32': 1}), id: 3, maxFrame: 4096, needAck: true).single,
        ),
        LinkFrame(Chan.bulkRx, fileFrame(1, 0, t('lan a2c data', 16))),
      ]),
      ...dir('c2a', c2a, [
        LinkFrame(Chan.ctlTx, sliceCtl(js({'ok': true}), id: 3, maxFrame: 4096, isAck: true).single),
        LinkFrame(Chan.bulkTx, fileFrame(1, 0, t('lan c2a data', 1000))),
        LinkFrame(Chan.bulkTx, fileFrame(1, 1000, t('lan c2a data 2', 7), last: true)),
      ]),
    ],
    // 当作 a2c 的第 0 条来解，都必须解不开
    'bad_first': [
      {'why': '用第 1 条冒充第 0 条', 'record': hx(rec0)},
      {'why': '密文改了一位', 'record': hx(flip(LanSealer(a2c).seal(Chan.link, first), 5))},
      {'why': '标签改了一位', 'record': hx(() {
        final r = LanSealer(a2c).seal(Chan.link, first);
        return flip(r, r.length - 1);
      }())},
      {'why': '用了反方向的钥匙', 'record': hx(LanSealer(c2a).seal(Chan.link, first))},
    ],
  };
}

/* ---------------- Ogg ---------------- */

Object _ogg() {
  // 首字节 0x58 = 16 kHz SILK 60 ms 一帧
  Uint8List pk(int n, int salt) => n == 0 ? Uint8List(0) : (t('ogg $n $salt', n)..[0] = 0x58);
  Object one(String name, List<Uint8List> packets, {int frameMs = 60, int perPage = 16, String vendor = kOggVendor}) {
    final o = muxOggOpus(packets, frameMs: frameMs, packetsPerPage: perPage, vendor: vendor);
    final d = demuxOggOpus(o);
    return {
      'name': name,
      'frame_ms': frameMs,
      'packets_per_page': perPage,
      'vendor': vendor,
      'packets': packets.map(hx).toList(),
      'ogg': hx(o),
      'granule': d.granule,
    };
  }

  final whole = muxOggOpus([for (var i = 0; i < 40; i++) pk(30, i)]);
  Object broken(String why, Uint8List b) {
    final d = demuxOggOpus(b);
    return {'why': why, 'ogg': hx(b), 'n_packets': d.packets.length, 'granule': d.granule, 'complete': d.complete};
  }

  return {
    'about':
        'cases：packets 封成 ogg（空包跳过），拆回来应得到同样的包。broken：读到坏页就停，前面的好页照样算数。'
        'CRC 是 Ogg 自己的那种（0x04C11DB7，不反射，初值 0），和 zlib 的不一样。',
    'serial': kOggSerial,
    'pre_skip': kOggPreSkip,
    'input_rate': 16000,
    'channels': 1,
    'crc': [
      for (final b in [Uint8List(0), ascii.encode('hello backclip'), Uint8List.fromList(List.generate(256, (i) => i))])
        {'hex': hx(b), 'crc': oggCrc32(b)},
    ],
    'cases': [
      one('一个很小的包', [pk(3, 1)]),
      one('20 包，跨过每页 16 包', [for (var i = 0; i < 20; i++) pk(30 + i * 7, i)]),
      one('长度是 255 的倍数要补一个 0 段', [for (final n in [255, 254, 256, 510, 1275, 1]) pk(n, n)]),
      one('空包跳过', [pk(0, 0), pk(5, 2), pk(0, 0), pk(9, 3)]),
      one('20 毫秒一包', [for (var i = 0; i < 3; i++) pk(20 + i, i)], frameMs: 20),
      one('固件的录音：约 1 秒一页', [for (var i = 0; i < 34; i++) pk(40, i)], perPage: 17, vendor: 'PISEN Next'),
    ],
    'broken': [
      broken('最后一页只写了一半', whole.sublist(0, whole.length - 100)),
      broken('没有结尾标记', whole.sublist(0, whole.length - (27 + 8 + 8 * 30))),
      broken('第三页坏了一个字节', flip(whole, 27 + 1 + 19 + 27 + 1 + 16 + kOggVendor.length + 60)),
    ],
  };
}
