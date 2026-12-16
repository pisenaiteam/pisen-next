/// 升级包和清单：内容不可信，一处不对就整份不要，说清楚哪里不对、下一步做什么。
library;

import 'dart:convert';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/ota/pack.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:test/test.dart';

import 'clip_sim.dart';

String bad(void Function() f) {
  try {
    f();
  } on BrainError catch (e) {
    return e.text;
  }
  fail('该拒绝却收下了');
}

void main() {
  final kit = Kit();
  Map<String, dynamic> h() => jsonDecode(jsonEncode(head('0.2.0', kit.parts()))) as Map<String, dynamic>;

  test('好的包：头和每一块都读得对，存盘再读一模一样', () async {
    final p = readOtaPack(kit.file);
    expect((p.head.ver, p.head.proto, p.head.notes), ('0.2.0', (1, 1), '录音更稳。\n修了几处小毛病。'));
    expect(p.head.set, {EOtaTarget.p4: '0.2.0', EOtaTarget.c6: '0.2.0', EOtaTarget.res: '2'});
    for (final e in kit.body.entries) {
      expect(p.body[e.key], e.value);
      expect(await otaCheckPart(p.head.part(e.key)!, p.body[e.key]!), isNull);
    }
    expect(jsonEncode(OtaRelease.parse(p.head.toJson()).toJson()), jsonEncode(p.head.toJson()));
  });

  test('截断、多出来、不是升级包：都不收', () {
    final f = kit.file;
    expect(bad(() => readOtaPack(Uint8List(0))), '这不是升级包。升级包的文件名以 .pnpk 结尾。');
    expect(bad(() => readOtaPack(Uint8List.fromList(utf8.encode('%PDF-1.7 随便什么')))), startsWith('这不是升级包'));
    for (final n in [8, 60, f.length - 1]) {
      expect(bad(() => readOtaPack(Uint8List.sublistView(f, 0, n))), contains('不完整'), reason: '$n');
    }
    expect(bad(() => readOtaPack(Uint8List(f.length + 1)..setAll(0, f))), contains('不完整'));
    expect(
      bad(
        () => readOtaPack(Uint8List.fromList(f)..buffer.asByteData().setUint32(4, 0xFFFFFFFF, Endian.little)),
      ),
      contains('不完整'),
    );
  });

  test('头里哪一项不对都不收，不会抛出别的错', () {
    final cases = <String, void Function(Map<String, dynamic>)>{
      '没有版本': (j) => j.remove('ver'),
      '版本里有怪字': (j) => j['ver'] = '0.2.0; rm -rf',
      '版本太长': (j) => j['ver'] = '1' * 25,
      '协议范围': (j) => j['proto'] = [1],
      '协议是字': (j) => j['proto'] = ['1', '2'],
      'set 少一块': (j) => (j['set'] as Map).remove('c6'),
      '没有内容': (j) => j['parts'] = <Object>[],
      '内容不是表': (j) => j['parts'] = ['p4'],
      '没见过的芯片': (j) => ((j['parts'] as List)[0] as Map)['target'] = 'c5',
      '同一块两份': (j) => ((j['parts'] as List)[0] as Map)['target'] = 'p4',
      '大小是负的': (j) => ((j['parts'] as List)[0] as Map)['size'] = -1,
      '大小是小数': (j) => ((j['parts'] as List)[0] as Map)['size'] = 1.5,
      '比分区还大': (j) => ((j['parts'] as List)[0] as Map)['size'] = 0x1E0001,
      '哈希太短': (j) => ((j['parts'] as List)[0] as Map)['sha256'] = 'ab',
      '签名不是十六进制': (j) => ((j['parts'] as List)[0] as Map)['sig'] = 'z' * 128,
      '版本和 set 对不上': (j) => ((j['parts'] as List)[0] as Map)['ver'] = '0.1.9',
      '钥匙编号': (j) => ((j['parts'] as List)[0] as Map)['kid'] = 300,
    };
    for (final e in cases.entries) {
      final j = h();
      e.value(j);
      expect(bad(() => OtaRelease.parse(j)), contains('看不懂'), reason: e.key);
    }
    expect(bad(() => OtaRelease.parse(h()..['v'] = 2)), contains('先更新手机 App'));
    expect(bad(() => OtaRelease.parse(h()..['product'] = 'other')), contains('不是给 PISEN Next 用的'));
  });

  test('云端清单：每块都要有 https 的地址', () {
    Map<String, dynamic> m(Object? url) {
      final j = jsonDecode(jsonEncode(head('0.2.0', kit.parts(url: true)))) as Map<String, dynamic>;
      ((j['parts'] as List)[0] as Map)['url'] = url;
      return j;
    }

    expect(
      OtaRelease.parse(m('https://dl.example.com/c6.bin'), needUrl: true).parts.first.url!.host,
      'dl.example.com',
    );
    for (final u in [
      'http://dl.example.com/c6.bin',
      'file:///etc/passwd',
      'javascript:1',
      '',
      null,
      3,
      'https://',
    ]) {
      expect(bad(() => OtaRelease.parse(m(u), needUrl: true)), contains('清单看不懂'), reason: '$u');
    }
  });

  test('随便改一个字节：要么照样读得出来，要么说得清，绝不抛别的错', () async {
    final r = Random(7), f = kit.file;
    for (var i = 0; i < 400; i++) {
      final b = Uint8List.fromList(f);
      b[r.nextInt(i < 200 ? 900 : b.length)] ^= 1 << r.nextInt(8);
      try {
        final p = readOtaPack(b);
        for (final x in p.head.parts) {
          await otaCheckPart(x, p.body[x.target]!);
        }
      } on BrainError catch (e) {
        expect(e.text, isNotEmpty);
      }
    }
  });

  test('两颗芯片的固件装反了、内容坏了：手机上就拦下', () async {
    Future<String?> check(EOtaTarget t, Uint8List b) => otaCheckPart(
      OtaRelease.parse(head('1', [part(t, '1', b)], set: {'p4': '1', 'c6': '1', 'res': '1'})).parts.single,
      b,
    );
    expect(await check(EOtaTarget.p4, image(EOtaTarget.c6, 400)), '「主控」里装的不是这颗芯片的程序。');
    expect(await check(EOtaTarget.c6, image(EOtaTarget.p4, 400)), '「无线芯片」里装的不是这颗芯片的程序。');
    expect(await check(EOtaTarget.p4, Uint8List(10)), '「主控」里装的不是这颗芯片的程序。');
    expect(await check(EOtaTarget.res, Uint8List(10)), isNull);
    final p = readOtaPack(kit.file).head.part(EOtaTarget.p4)!;
    expect(
      await otaCheckPart(p, Uint8List.fromList(kit.body[EOtaTarget.p4]!)..[3000] ^= 1),
      contains('校验值对不上'),
    );
    expect(await otaCheckPart(p, Uint8List(3)), contains('没下载完整'));
  });

  test('要装哪几块：两颗芯片一轮，字库单独一轮；只认版本号', () {
    final r = readOtaPack(kit.file).head;
    FwVersions fw(String p4, String c6, String res) => FwVersions(p4: p4, c6: c6, res: res, core: p4);
    expect(r.round(fw('0.1.0', '0.1.0', '1')), [EOtaTarget.c6, EOtaTarget.p4]);
    expect(r.round(fw('0.2.0', '0.1.0', '1')), [EOtaTarget.c6]);
    expect(r.round(fw('0.2.0', '0.2.0', '1')), [EOtaTarget.res]);
    expect(r.round(fw('0.2.0', '0.2.0', '2')), isEmpty);
    expect((r.bytes(null), r.bytes(fw('0.2.0', '0.2.0', '1'))), (9500, 3000));
  });

  test('版本大小', () {
    expect(compareVer('0.2.0', '0.10.0'), isNegative);
    expect(compareVer('1.0', '1.0.0'), 0);
    expect(compareVer('1.0.1', '1.0.0'), isPositive);
    expect(compareVer('1.0.0-rc2', '1.0.0-rc1'), isPositive);
  });

  test('更新说明：太长的截断，控制符去掉，换行留着', () {
    final r = OtaRelease.parse(h()..['notes'] = '第一行\n第二行\x07\x1b[31m${'长' * 5000}');
    expect(r.notes, startsWith('第一行\n第二行'));
    expect(r.notes.length, lessThanOrEqualTo(kOtaNotesMax));
    expect(r.notes, isNot(contains('\x1b')));
    expect(OtaRelease.parse(h()..['notes'] = 3).notes, '');
  });
}
