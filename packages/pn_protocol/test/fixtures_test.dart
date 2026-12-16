/// 用 protocol/fixtures/ 里的样本核对底层代码。样本已由 verify.py（Python）和固件的解码函数（C）独立算过。
library;

import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:cryptography/cryptography.dart' show SecretKeyData;
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_protocol/src/crypto.dart' show gcmOpen;
import 'package:test/test.dart';

import 'ops.dart';

typedef J = Map<String, dynamic>;

J load(String name) => jsonDecode(File('../../protocol/fixtures/$name.json').readAsStringSync()) as J;
List<J> list(dynamic v) => (v as List<dynamic>).cast<J>();
List<Uint8List> hexes(dynamic v) => [for (final h in v as List<dynamic>) hexDecode(h as String)];
Uint8List x(dynamic h) => hexDecode(h as String);
Uint8List flip(Uint8List b, int at) => Uint8List.fromList(b)..[at] ^= 1;

J itemJson(FrameItem i) => switch (i) {
  final CtlMessage m => {'kind': 'ctl', 'id': m.id, 'ack': m.isAck, 'need_ack': m.needAck, 'body': hexEncode(m.body)},
  final VoicePacket v => {
    'kind': 'voice',
    'stream': v.stream,
    'seq': v.seq,
    'lost': v.lost,
    'body': hexEncode(v.data),
  },
  final FileChunk c => {'kind': 'file', 'xfer': c.xfer, 'off': c.off, 'last': c.last, 'body': hexEncode(c.data)},
};
List<J> framesJson(Iterable<LinkFrame> l) => [
  for (final f in l) {'chan': f.chan, 'hex': hexEncode(f.bytes)},
];

void main() {
  test('样本是最新的', () {
    final r = Process.runSync(Platform.resolvedExecutable, ['run', 'tool/gen_fixtures.dart', '--check']);
    expect(r.exitCode, 0, reason: '${r.stdout}${r.stderr}');
  });

  test('crc', () {
    final j = load('crc');
    for (final c in list(j['crc32'])) {
      expect(crc32(x(c['hex'])), c['crc'], reason: '${c['name']}');
    }
    var run = 0;
    final all = BytesBuilder();
    for (final c in list(j['crc32_chain'])) {
      final b = x(c['hex']);
      expect(crc32Combine(run, crc32(b), b.length), c['crc'], reason: '两段各算各的再合起来');
      expect(run = crc32(b, run), c['crc']);
      all.add(b);
    }
    expect(crc32(all.toBytes()), run);
    for (final c in list(j['crc16'])) {
      expect(crc16Usb(x(c['hex'])), c['crc'], reason: '${c['name']}');
    }
  });

  group('frames', () {
    final j = load('frames');
    for (final c in list(j['slice'])) {
      test('切：${c['name']}', () {
        final body = x(c['body']);
        final frames = switch (c['kind']) {
          'ctl' => sliceCtl(
            body,
            id: c['id'] as int,
            maxFrame: c['max_frame'] as int,
            isAck: c['ack'] as bool,
            needAck: c['need_ack'] as bool,
          ),
          'voice' => sliceVoice(
            body,
            stream: c['stream'] as int,
            seq: c['seq'] as int,
            maxFrame: c['max_frame'] as int,
          ),
          _ => [fileFrame(c['xfer'] as int, c['off'] as int, body, last: c['last'] as bool)],
        };
        expect(frames.map(hexEncode), c['frames']);
        // 拼回来还是原样
        final back = parseFrames(frames).single;
        expect(itemJson(back)['body'], c['body']);
      });
    }
    for (final c in list(j['parse'])) {
      test('拼：${c['name']}', () {
        final p = FrameParser();
        expect(parseFrames(hexes(c['frames']), p).map(itemJson), c['items']);
        expect((p.badFrames, p.lostVoice), (c['bad'], c['lost_voice']));
      });
    }
    for (final c in list(j['tcp'])) {
      test('TCP：${c['name']}', () {
        final out = <LinkFrame>[];
        final d = TcpDecoder();
        hexes(c['chunks']).forEach((b) => d.add(b, out.add));
        expect(framesJson(out), c['frames']);
      });
    }
  });

  group('usb', () {
    final j = load('usb');
    test('编码', () {
      for (final c in list(j['encode'])) {
        expect(hexEncode(UsbCodec.encode(c['chan'] as int, x(c['frame']))), c['hex']);
      }
    });
    for (final c in list(j['decode'])) {
      test('解：${c['name']}', () {
        final u = UsbCodec();
        final out = [for (final s in list(c['steps'])) ...s.containsKey('rx') ? u.add(x(s['rx'])) : u.idle()];
        expect(framesJson(out), c['frames']);
        expect(u.badFrames, c['bad']);
      });
    }
  });

  test('session', () {
    for (final c in list(load('session')['cases'])) {
      final [key, bid, na, nc] = [
        for (final k in ['bind_key', 'bind_id', 'n_app', 'n_clip']) x(c[k]),
      ];
      expect(hexEncode(SessionMac.app(key, na, nc, bid)), c['app_mac']);
      expect(hexEncode(SessionMac.clip(key, na, nc, bid)), c['clip_mac']);
      for (final w in list(c['wrong_app_mac'])) {
        expect(w['mac'], isNot(c['app_mac']), reason: '${w['why']}');
      }
    }
  });

  test('proof', () {
    final j = load('proof');
    final id = j['device_id'] as String;
    final [key, chal, bid, cmd, nonce] = [
      for (final k in ['device_key', 'chal', 'bind_id', 'cmd_id', 'nonce']) x(j[k]),
    ];
    for (final c in list(j['cases'])) {
      final mac = switch (c['kind']) {
        'info' => Proof.info(key, id, chal),
        'bind' => Proof.bind(key, id, bid),
        'unbind' => Proof.unbind(key, id, bid, cmd),
        'cloud' => Proof.cloud(key, id, nonce),
        _ => Proof.ended(key, id, bid, EEndedWhy.values[c['why'] as int], c['ctr'] as int),
      };
      expect(hexEncode(mac), c['mac']);
      expect(hexEncode(hmacSha256(key, x(c['msg']))), c['mac']);
    }
  });

  group('sign', () {
    final j = load('sign');
    final keys = {for (final k in list(j['keys'])) k['kid'] as int: k};
    test('公钥由私钥算得出来', () {
      for (final k in keys.values) {
        expect(hexEncode(P256KeyPair.fromPrivate(x(k['priv'])).publicKey), k['pub']);
      }
    });
    for (final c in list(j['cases'])) {
      test('${c['name']}', () {
        final f = c['fields'] as J, kid = c['kid'] as int, typ = c['typ'] as int;
        final bytes = switch (typ) {
          SignTyp.token => SignBytes.token(
            kid: kid,
            deviceId: f['device_id'] as String,
            bindId: x(f['bind_id']),
            accountTag: x(f['account_tag']),
            chal: x(f['chal']),
            iat: f['iat'] as int,
            exp: f['exp'] as int,
            acctMask: f['acct_mask'] as String,
          ),
          SignTyp.unbind => SignBytes.unbind(
            kid: kid,
            deviceId: f['device_id'] as String,
            bindId: x(f['bind_id']),
            cmdId: x(f['cmd_id']),
            iat: f['iat'] as int,
          ),
          SignTyp.ota => SignBytes.ota(
            kid: kid,
            target: EOtaTarget.values[(f['target'] as int) - 1],
            version: f['ver'] as String,
            size: f['size'] as int,
            sha256: x(f['sha256']),
          ),
          _ => SignBytes.renew(
            typ: typ,
            kid: kid,
            deviceId: f['device_id'] as String,
            bindId: x(f['bind_id']),
            chal: x(f['chal']),
            newBindId: x(f['new_bind_id']),
            iat: f['iat'] as int,
          ),
        };
        expect(hexEncode(bytes), c['bytes']);
        expect(hexEncode(sha256(bytes)), c['sha256']);

        final pub = x(keys[kid]!['pub']), sig = x(c['sig']);
        expect(hexEncode(P256KeyPair.fromPrivate(x(keys[kid]!['priv'])).sign(bytes)), c['sig']);
        expect(p256Verify(pub, bytes, sig), isTrue);
        for (final i in c['flip_bytes'] as List<dynamic>) {
          expect(p256Verify(pub, flip(bytes, i as int), sig), isFalse, reason: '内容第 $i 字节');
        }
        for (final i in c['flip_sig'] as List<dynamic>) {
          expect(p256Verify(pub, bytes, flip(sig, i as int)), isFalse, reason: '签名第 $i 字节');
        }
        for (final k in keys.values.where((k) => k['kid'] != kid)) {
          expect(p256Verify(x(k['pub']), bytes, sig), isFalse, reason: '别的公钥');
        }

        final back = SignedContent.parse(bytes)!;
        expect((back.typ, back.kid), (typ, kid));
        if (typ != SignTyp.ota) {
          expect((back.deviceId, hexEncode(back.bindId!), back.iat), (f['device_id'], f['bind_id'], f['iat']));
        }
      });
    }
    test('布局不对的拆不开', () {
      for (final c in list(j['malformed'])) {
        expect(SignedContent.parse(x(c['bytes'])), isNull, reason: '${c['why']}');
      }
    });
  });

  group('lan', () {
    final j = load('lan');
    final [key, sid, na, nc] = [
      for (final k in ['bind_key', 'sid', 'n_app', 'n_clip']) x(j[k]),
    ];
    final keys = {'a2c': SessionMac.lanA2c(key, sid, na, nc), 'c2a': SessionMac.lanC2a(key, sid, na, nc)};
    test('两把钥匙', () {
      expect(hexEncode(keys['a2c']!), j['k_a2c']);
      expect(hexEncode(keys['c2a']!), j['k_c2a']);
    });
    test('记录能封能拆，怎么切块都一样', () {
      for (final dir in keys.keys) {
        final recs = list(j['records']).where((r) => r['dir'] == dir).toList();
        final s = LanSealer(keys[dir]!);
        for (final r in recs) {
          expect(hexEncode(s.seal(r['chan'] as int, x(r['frame']))), r['record']);
        }
        final stream = Uint8List.fromList([for (final r in recs) ...x(r['record'])]);
        for (final step in [1, 7, 100, stream.length]) {
          final o = LanOpener(keys[dir]!);
          final out = <LinkFrame>[];
          for (var i = 0; i < stream.length; i += step) {
            o.add(stream.sublist(i, min(i + step, stream.length)), out.add);
          }
          expect(framesJson(out), [
            for (final r in recs) {'chan': r['chan'], 'hex': r['frame']},
          ]);
        }
      }
    });
    test('对不上的一律断开', () {
      for (final c in list(j['bad_first'])) {
        expect(
          () => LanOpener(keys['a2c']!).add(x(c['record']), (_) {}),
          throwsFormatException,
          reason: '${c['why']}',
        );
      }
    });
    test('标签不对返回空，不抛错', () {
      final r = x(list(j['records']).first['record']);
      expect(gcmOpen(SecretKeyData(keys['a2c']!), Uint8List(12), r.sublist(0, 2), flip(r, 5).sublist(2)), isNull);
    });
  });

  group('ogg', () {
    final j = load('ogg');
    test('crc', () {
      for (final c in list(j['crc'])) {
        expect(oggCrc32(x(c['hex'])), c['crc']);
      }
    });
    for (final c in list(j['cases'])) {
      test('${c['name']}', () {
        final packets = hexes(c['packets']);
        final o = muxOggOpus(
          packets,
          frameMs: c['frame_ms'] as int,
          packetsPerPage: c['packets_per_page'] as int,
          vendor: c['vendor'] as String,
        );
        expect(hexEncode(o), c['ogg']);
        final d = demuxOggOpus(o);
        expect(d.packets.map(hexEncode), packets.where((p) => p.isNotEmpty).map(hexEncode));
        expect((d.granule, d.vendor, d.complete, d.preSkip), (c['granule'], c['vendor'], true, j['pre_skip']));
      });
    }
    test('断尾、坏页：前面的好页照样算数', () {
      for (final c in list(j['broken'])) {
        final d = demuxOggOpus(x(c['ogg']));
        expect((d.packets.length, d.granule, d.complete), (c['n_packets'], c['granule'], c['complete']));
      }
    });
  });

  group('messages', () {
    final j = load('messages');
    test('每个操作都有解码函数', () {
      expect(kOps.keys.toSet(), {for (final o in list(j['ops'])) o['op']});
    });
    for (final o in list(j['ops'])) {
      test('${o['op']}', () {
        for (final k in ['min', 'full']) {
          final req = kOps[o['op']]!(o['req_$k'] as J);
          expect(req.op, o['op']);
          expect(req.toJson(), o['req_$k'], reason: 'req_$k 一来一回不变样');
          final rsp = ((o['rsp_$k'] as J)['data'] ?? <String, dynamic>{}) as J;
          final back = req.parseRsp(rsp);
          if (back is! Ack) {
            final Object? got = (back as dynamic).toJson();
            expect((got as J)..remove('type'), rsp, reason: 'rsp_$k');
          }
        }
      });
    }
    for (final p in list(j['pushes'])) {
      test('推送 ${p['type']}', () {
        for (final k in ['min', 'full']) {
          final m = ClipPush.parse(p[k] as J)!;
          expect(m.toJson(), p[k]);
          expect((m.type, m.needAck), (p['type'], p['need_ack']));
        }
      });
    }
    test('字段错误的样例由固件拒绝，这边解出来也不能崩', () {
      for (final b in list(j['bad'])) {
        kOps[b['op']]!(b['req'] as J).toJson();
      }
    });
    test('看着不对但要收下的', () {
      for (final c in list(j['lenient'])) {
        final req = c['req'] as J;
        kOps[req['op']]!(req);
      }
      expect(RecListReq.fromJson({'kind': 'hologram', 'limit': 5}).kind, ERecKind.meeting);
    });
  });
}
