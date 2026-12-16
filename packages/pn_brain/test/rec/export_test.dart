/// 导出：Markdown、纯文本、字幕、原声；大模型写的要标出来；私人备注不带。
library;

import 'dart:convert';

import 'package:fake_async/fake_async.dart';
import 'package:pn_brain/pn_brain.dart';
import 'package:pn_brain/src/ids.dart';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import 'package:test/test.dart';

import 'rig.dart';

void main() {
  const said = [
    SttSentence(0, 4000, '预算先按三十万走。', speaker: 0),
    SttSentence(5000, 5000, '王敏周五下午三点前把合同发给客户。', speaker: 1),
    SttSentence(5500, 9000, '好，散会。', speaker: 0),
  ];

  /// 整理好的一场，两段，第二段没人说话。
  Rig done(FakeAsync t, {void Function(Rig r)? before}) {
    final r = Rig(t);
    r.ear.says = {1: const SttResult('', sentences: said), 2: ''};
    r.chat.answer = (_) => reply({
      'title': '预算/合同：定了?',
      'lines': [
        point('预算先按三十万走', [1]),
        point('王敏把合同发给客户', [2]),
      ],
      'todos': [
        todo('把合同发给客户', [2], who: '王敏', when: '周五下午三点前'),
        todo('王敏发合同', [2]),
      ],
    });
    r.clip.add(kId).marks.addAll(const [
      RecMark(ms: 5200, kind: EMarkKind.mark),
      RecMark(ms: 6500, kind: EMarkKind.note, text: '这人说话不靠谱'),
    ]);
    before?.call(r);
    return r
      ..up()
      ..wait();
  }

  /// 导出一份，返回文件名和内容。
  (String, String) out(Rig r, ExportKind kind, [String id = kId]) {
    final name = r.run(() => r.api.export(id, kind)).split('/').last;
    return (name, utf8.decode(r.w.store.exported.entries.last.value));
  }

  go('Markdown：标题、时间、三句话、待办、全文、AI 标识都在，备注不在；文件名能存', (t) {
    final r = done(t);
    r.run(() => r.api.renameSpeaker(kId, 2, '王敏'));
    final (name, s) = out(r, ExportKind.markdown);
    expect(name, '预算-合同：定了- 2026-11-26.md');
    expect(s.split('\n'), [
      '# 预算/合同：定了?',
      '',
      '2026年11月26日 周四 13:30  ',
      '时长 2 分钟  ',
      '百炼 · 按段识别',
      '',
      '## 三句话',
      '',
      '1. 预算先按三十万走',
      '2. 王敏把合同发给客户',
      '',
      '## 待办',
      '',
      '- [ ] 把合同发给客户（王敏，11月27日 15:00）',
      '- [ ] 王敏发合同',
      '',
      kAiMarkRec,
      '',
      '## 全文',
      '',
      '**00:00** 说话人 1： 预算先按三十万走。',
      '',
      '★ **00:05** 王敏： 王敏周五下午三点前把合同发给客户。',
      '',
      '**00:05** 说话人 1： 好，散会。',
      '',
      '★ 是会上标记过的。',
      '',
      '<!-- AI 生成 · PISEN Next · $kId -->',
      '',
    ]);
    expect(s, isNot(contains('不靠谱')));
  });

  go('纯文本：没有 Markdown 记号；去掉的待办不带，已经转走的照写', (t) {
    final r = done(t);
    r
      ..run(() => r.api.dropTodo(kId, 1))
      ..run(() => r.api.acceptTodos(kId, [0]));
    final (name, s) = out(r, ExportKind.text);
    expect(name, endsWith('.txt'));
    expect(s, isNot(matches(RegExp(r'[#*<]'))));
    expect(s, contains('\n三句话\n\n1. 预算先按三十万走\n'));
    expect(s, contains('· 把合同发给客户（王敏，11月27日 15:00）'));
    expect(s, isNot(contains('王敏发合同')));
    expect(s, contains('\n$kAiMarkRec\n'));
    expect(s, endsWith('\n（AI 生成 · PISEN Next · $kId）\n'));
  });

  go('三句话是摘的原话：不标「以上由 AI 生成」，那是人说的', (t) {
    final r = done(t, before: (r) => r.w.hub.chat = null);
    final (_, s) = out(r, ExportKind.text);
    expect(s, isNot(contains(kAiMarkRec)));
    expect(s, contains('三句话是摘的原话'));
  });

  go('字幕：时间格式对、一句不压下一句、没有长度的给一秒；标识放在录音放完以后', (t) {
    final (name, s) = out(done(t), ExportKind.srt);
    expect(name, endsWith('.srt'));
    expect(
      s,
      [
        '1\r\n00:00:00,000 --> 00:00:04,000\r\n说话人 1：预算先按三十万走。\r\n',
        '2\r\n00:00:05,000 --> 00:00:05,500\r\n说话人 2：王敏周五下午三点前把合同发给客户。\r\n',
        '3\r\n00:00:05,500 --> 00:00:09,000\r\n说话人 1：好，散会。\r\n',
        '4\r\n00:02:00,000 --> 00:02:01,000\r\n（AI 生成 · PISEN Next · $kId）\r\n',
        '',
      ].join('\r\n'),
    );
  });

  go('原声：各段拼成一个，时长对，缺的那段是安静的，后面的声音还在原来的时刻', (t) {
    final r = Rig(t);
    r.clip
      ..add(kId, segs: 4)
      ..files.remove('rec/$kId/seg_0002');
    r
      ..up()
      ..wait();
    final name = r.run(() => r.api.export(kId, ExportKind.audio));
    expect(name, endsWith('.ogg'));
    final o = demuxOggOpus(r.w.store.exported.values.last);
    expect(o.complete, isTrue);
    expect(o.duration, const Duration(minutes: 4));
    expect(o.packets.first, pkt(1, 0));
    expect(o.packets[1000], [0x58], reason: '丢了的一分钟');
    expect(opusPacketMs(o.packets[1000]), 60, reason: '静音包也要算 60 毫秒，不然手机播放器会把它丢掉，后面全提前');
    expect(o.packets[2000], pkt(3, 0));
    expect(o.packets.last, pkt(4, 999));
  });

  go('还没好、没有声音、存不下：说清楚', (t) {
    final r = Rig(t);
    r.w.k.prefs.value = const Prefs(fetch: FetchWhen.manual);
    r.clip.add(kId);
    r
      ..up()
      ..wait();
    for (final kind in [ExportKind.markdown, ExportKind.text, ExportKind.srt]) {
      expect(r.bad(() => r.api.export(kId, kind)).code, 'no_text');
    }
    expect(r.bad(() => r.api.export(kId, ExportKind.audio)).text, contains('还没全部传到手机'));
    expect(r.bad(() => r.api.export('r000000-0000-0000', ExportKind.text)).code, 'gone');
    final d = done(t);
    d.w.store.broken = true;
    expect(d.bad(() => d.api.export(kId, ExportKind.text)).code, 'phone_store');
  });

  go('整场没人说话：文字能导（写明没听到），字幕没有', (t) {
    final r = done(t, before: (r) => r.ear.says = {1: '', 2: ''});
    final (_, s) = out(r, ExportKind.text);
    expect(s, contains('没听到人说话'));
    expect(s, isNot(contains(kAiMarkRec)));
    expect(r.bad(() => r.api.export(kId, ExportKind.srt)).text, contains('没有听到人说话'));
  });

  go('对话、通话是大模型写的，要标；闪记是自己说的，不标', (t) {
    final r = Rig(t);
    RecItem it(String id, ERecKind kind, String title) => RecItem(
      id: id,
      kind: kind,
      title: title,
      start: toSec(DateTime(2026, 11, 26, 10)),
      clock: true,
      durMs: 65000,
      state: ERecState.ready,
    );
    r
      ..run(
        () =>
            r.m.port.save(it('c261126-1000-0001', ERecKind.call, '陌生来电'), body: '对方要送快递。', facts: ['对方：快递员']),
      )
      ..run(() => r.m.port.save(it('p261126-1000-0001', ERecKind.chat, '问天气'), body: '今天晴。'))
      ..run(() => r.m.port.save(it('m261126-1000-0001', ERecKind.memo, ''), body: '买两盒螺丝。'));
    final (name, call) = out(r, ExportKind.text, 'c261126-1000-0001');
    expect(name, '陌生来电 2026-11-26.txt');
    expect(call, stringContainsInOrder(['陌生来电', '时长 1 分钟', '对方：快递员', '对方要送快递。', kAiMark]));
    expect(out(r, ExportKind.markdown, 'p261126-1000-0001').$2, contains(kAiMark));
    expect(out(r, ExportKind.markdown, 'm261126-1000-0001').$2, isNot(contains(kAiMark)));
  });
}
