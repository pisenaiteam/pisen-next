/// 导出：Markdown、纯文本、字幕、原声。
///
/// 会上的私人备注只给自己看，不进导出的文件（docs/03 G05）。
/// 大模型写的内容后面标一行，文件里再藏一个标记：国家规定（docs/08 第 13 节、docs/12 的 L11）。
library;

import 'dart:convert';
import 'dart:math';
import 'dart:typed_data';

import 'package:pn_protocol/pn_protocol.dart';

import '../api.dart';
import '../fmt.dart';
import '../kernel.dart';
import '../live.dart';
import 'model.dart';
import 'pipe.dart';
import 'text.dart';
import 'view.dart';

class Exporter {
  Exporter(this.k, this.view, this.pipe);
  final Kernel k;
  final View view;
  final Pipe pipe;

  Future<String> export(Rec r, ExportKind kind) async {
    final lines = (await pipe.readText(r, r.textRun))?.lines ?? const <Line>[];
    final (ext, data) = switch (kind) {
      ExportKind.markdown => ('md', _words(r, lines, md: true)),
      ExportKind.text => ('txt', _words(r, lines, md: false)),
      ExportKind.srt => ('srt', _srt(r, lines)),
      ExportKind.audio => ('ogg', await _sound(r)),
    };
    try {
      return await k.store.export('${_fileName(r)}.$ext', data);
    } on Object {
      throw const BrainError('手机存不下这个文件，清出一些空间再导出。', fix: Fix.retry, code: 'phone_store');
    }
  }

  /// 标题要能当文件名：有的系统不许有冒号、斜杠这些。
  static String _fileName(Rec r) {
    final t = r.showTitle.replaceAll(RegExp(r'[/\\:*?"<>|\x00-\x1f]+'), '-').trim();
    final name = t.runes.take(40).map(String.fromCharCode).join();
    final d = r.start;
    if (d == null || isDefaultTitle(r.showTitle)) return name;
    String two(int v) => v.toString().padLeft(2, '0');
    return '$name ${d.year}-${two(d.month)}-${two(d.day)}';
  }

  Uint8List _words(Rec r, List<Line> text, {required bool md}) {
    if (r.hasTalk && r.readyAt == null && text.isEmpty && r.lines.isEmpty && r.body.isEmpty) {
      throw const BrainError('还没转成文字，整理好了再导出。', code: 'no_text');
    }
    final star = starred(text, r.stars);
    final d = r.start;
    final tasks = r.todos.where((t) => !t.dropped);
    // 摘的原话、转写的文字、闪记都是人说的，不算。对话的回答、通话的摘要是大模型写的。
    final byAi = r.kind == ERecKind.chat || r.kind == ERecKind.call
        ? r.body.isNotEmpty || r.lines.isNotEmpty
        : r.lines.isNotEmpty && !r.plain || tasks.isNotEmpty;
    String head(String s) => md ? '## $s' : s;
    final out = [
      md ? '# ${r.showTitle}' : r.showTitle,
      '',
      [
        if (d != null) '${d.year}年${d.month}月${d.day}日 ${fmtWeekday(d)} ${fmtClock(d)}',
        if (r.durMs > 0) '时长 ${fmtSpan(Duration(milliseconds: r.durMs))}',
        if (view.engine(r) case final e when e.isNotEmpty) e,
      ].join(md ? '  \n' : '\n'),
      if (r.facts.isNotEmpty) ...['', ...r.facts],
      if (r.lines.isNotEmpty) ...[
        '',
        head('三句话'),
        '',
        for (final (i, l) in r.lines.indexed) '${i + 1}. $l',
      ] else if (text.isEmpty && r.line.isNotEmpty && r.body.isEmpty) ...[
        '',
        r.line,
      ],
      if (tasks.isNotEmpty) ...[
        '',
        head('待办'),
        '',
        for (final t in tasks) '${md ? '- [ ] ' : '· '}${t.title}${_note(t)}',
      ],
      if (r.body.isNotEmpty) ...['', r.body],
      if (byAi) ...['', view.audio(r) == EAudioWhere.none ? kAiMark : kAiMarkRec],
      if (text.isNotEmpty) ...[
        '',
        head('全文'),
        '',
        for (final (i, l) in text.indexed) ...[
          [
            if (star.contains(i)) '★',
            md ? '**${_clock(l.at)}**' : _clock(l.at),
            if (l.spk > 0) '${r.speaker(l.spk)}：',
            l.text,
          ].join(' '),
          if (md) '',
        ],
        if (star.isNotEmpty) '★ 是会上标记过的。',
      ],
    ];
    final tail = md ? '<!-- ${_hidden(r)} -->' : '（${_hidden(r)}）';
    return utf8.encode('${out.join('\n').trimRight()}\n\n$tail\n');
  }

  /// 藏在文件里的标记：哪个 App 做的、哪一条。
  static String _hidden(Rec r) => 'AI 生成 · PISEN Next · ${r.id}';

  static String _note(Task t) {
    final s = [
      if (t.who.isNotEmpty) t.who,
      // 文件会留很久，写日子，不写「明天」。
      if (t.due case final d?) '${d.month}月${d.day}日${t.allDay ? '' : ' ${fmtClock(d)}'}',
    ].join('，');
    return s.isEmpty ? '' : '（$s）';
  }

  static String _clock(int ms) => fmtTimer(Duration(milliseconds: ms));

  Uint8List _srt(Rec r, List<Line> text) {
    if (text.isEmpty) {
      throw BrainError(r.readyAt == null ? '还没转成文字，整理好了再导出。' : '这条没有听到人说话，没有字幕。', code: 'no_text');
    }
    final out = StringBuffer();
    void say(int n, int from, int to, String s) =>
        out.write('$n\r\n${_stamp(from)} --> ${_stamp(to)}\r\n$s\r\n\r\n');
    var over = r.durMs;
    for (final (i, l) in text.indexed) {
      final next = i + 1 < text.length ? text[i + 1].at : null;
      // 不压到下一句，也不许一闪而过或者倒着走。
      var end = l.end > l.at ? l.end : l.at + 1000;
      if (next != null && next > l.at && end > next) end = next;
      say(i + 1, l.at, end, '${l.spk > 0 ? '${r.speaker(l.spk)}：' : ''}${l.text}');
      over = max(over, end);
    }
    // 字幕没有写注释的地方，标记放在录音放完以后的一句里，不盖住原话。
    say(text.length + 1, over, over + 1000, '（${_hidden(r)}）');
    return utf8.encode(out.toString());
  }

  static String _stamp(int ms) {
    String p(int v, int n) => v.toString().padLeft(n, '0');
    return '${p(ms ~/ 3600000, 2)}:${p(ms ~/ 60000 % 60, 2)}:${p(ms ~/ 1000 % 60, 2)},${p(ms % 1000, 3)}';
  }

  Future<Uint8List> _sound(Rec r) {
    if (r.here.isNotEmpty && r.missing.isEmpty) return pipe.join(r);
    throw r.clipAudio
        ? const BrainError('声音还没全部传到手机，传完再导出。', fix: Fix.retry, code: ClipErr.notFound)
        : BrainError(r.cleaned ? '原声到期清掉了，导不出来。' : '这条没有留下声音。', code: 'no_audio');
  }
}
