/// 全文：把识别结果收拾成一句一句，把被分段切断的话接上，切成背夹能收的页。
library;

import 'dart:convert';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';

import '../ids.dart';
import '../kernel.dart';
import 'consts.dart';
import 'model.dart';

/// 全文里的一句。时间从录音开头算，毫秒。
class Line {
  const Line(this.at, this.end, this.text, {this.spk = 0});
  final int at;
  final int end;
  final String text;

  /// 0 = 没分说话人。
  final int spk;

  List<Object> toJson() => [at, end, spk, text];

  static Line? of(Object? j) {
    if (j is! List || j.length != 4 || j[3] is! String || j.take(3).any((e) => e is! int)) return null;
    return Line(j[0] as int, j[1] as int, j[3] as String, spk: j[2] as int);
  }

  static List<Line> listOf(Object? j) => [for (final e in j is List ? j : const <Object?>[]) ?Line.of(e)];
}

/// 一段声音转出来的几句。
class SegText {
  const SegText(this.seg, this.lines, {required this.timed});
  final Seg seg;
  final List<Line> lines;

  /// 句子的时间是识别给的；false = 没给，按字数估的。
  final bool timed;
}

const _stops = '。！？!?…；;';
bool _endsWithStop(String s) => s.isNotEmpty && (_stops.contains(s[s.length - 1]) || s.endsWith('.'));

/// 一句话说完没有，字幕也用它分句。
bool isSentenceEnd(String s) => _endsWithStop(s.trimRight());

/// 按句号、问号、叹号切开，标点留在前一句。
List<String> sentencesOf(String text) {
  final out = <String>[];
  var from = 0;
  for (var i = 0; i < text.length; i++) {
    final next = i + 1 < text.length ? text[i + 1] : ' ';
    // 英文句点后面跟空格才算，「3.5」「v2.1」不算；「？！」连着的算一个。
    final stop = _stops.contains(text[i]) ? !_stops.contains(next) : text[i] == '.' && next == ' ';
    if (!stop) continue;
    out.add(text.substring(from, i + 1).trim());
    from = i + 1;
  }
  out.add(text.substring(from).trim());
  return out.where((s) => s.isNotEmpty).toList();
}

/// 识别的结果 → 几句话。[base] 是这段声音在整场里的起点，[dur] 是它的长度。
/// 对方给的时间和文字都先过一遍：时间夹在段内、按先后排，文字去掉控制符、限长。
SegText linesOf(Seg seg, SttResult r, {required int base, required int dur, required int maxChars}) {
  var left = maxChars;
  String clean(String s) {
    final t = cut(s, left * 4);
    final u = t.length > left ? cut(t.substring(0, left), left * 4) : t;
    left -= u.length;
    return u;
  }

  int at(int ms) => base + ms.clamp(0, dur);
  final timed = [
    for (final s in [...r.sentences]..sort((a, b) => a.beginMs.compareTo(b.beginMs)))
      if (clean(s.text) case final t when t.isNotEmpty)
        Line(at(s.beginMs), at(s.endMs < s.beginMs ? s.beginMs : s.endMs), t, spk: _spk(s.speaker)),
  ];
  if (timed.isNotEmpty) return SegText(seg, timed, timed: true);

  // 没给每一句的时间：按标点切开，时间按字数摊。
  final parts = sentencesOf(clean(r.text));
  final total = parts.fold(0, (a, s) => a + s.length);
  var done = 0;
  return SegText(seg, [
    for (final s in parts) Line(at(dur * done ~/ total), at(dur * (done += s.length) ~/ total), s),
  ], timed: false);
}

/// 识别给的说话人从 0 数；我们从 1 数，0 留给「没分」。名字最多 8 个，再多的归到「没分」。
int _spk(int? s) => s == null || s < 0 || s >= kSpeakersMax ? 0 : s + 1;

/// 把各段接起来。一分钟一段，切口常常落在一句话中间，不接的话全文里会有半句。
List<Line> stitch(List<SegText> segs) {
  final out = <Line>[];
  SegText? prev;
  for (final s in segs) {
    var lines = s.lines;
    if (prev != null && prev.seg.n + 1 == s.seg.n && prev.lines.isNotEmpty && lines.isNotEmpty) {
      final one = _join(out.last, lines.first, prev, s);
      if (one != null) {
        out.last = one;
        lines = lines.sublist(1);
      }
    }
    out.addAll(lines);
    prev = s;
  }
  return out;
}

Line? _join(Line a, Line b, SegText pa, SegText pb) {
  if (a.spk != b.spk) return null;
  var head = a.text;
  if (_endsWithStop(head)) {
    // 识别会在每段末尾补一个句号。只有声音一直顶到段尾、下一段一开头又在说，才是被切断的；
    // 真说完一句通常会停一下。问号叹号是语气，不是补的，不动。
    final cutOff =
        pa.timed &&
        pb.timed &&
        pa.seg.end - a.end <= kCutMs &&
        b.at - pb.seg.t0 <= kCutMs &&
        RegExp(r'[。.]$').hasMatch(head);
    if (!cutOff) return null;
    head = head.substring(0, head.length - 1);
  } else if (b.at - a.end > kPauseMs) {
    return null;
  }
  // 两边都是英文、数字，中间要空一格。
  final glue = RegExp(r'[A-Za-z0-9]$').hasMatch(head) && RegExp('^[A-Za-z0-9]').hasMatch(b.text) ? ' ' : '';
  final text = '$head$glue${b.text}';
  return utf8.encode(text).length > kUttBytes ? null : Line(a.at, b.end, text, spk: a.spk);
}

/// 一句太长背夹收不下，在逗号处切开，没有逗号就硬切；时间按字数分。
List<Line> fitLines(List<Line> lines) {
  final out = <Line>[];
  for (final l in lines) {
    if (utf8.encode(l.text).length <= kUttBytes) {
      out.add(l);
      continue;
    }
    var rest = l.text, at = l.at;
    while (rest.isNotEmpty) {
      var part = cut(rest, kUttBytes);
      if (part.length < rest.length) {
        final i = part.lastIndexOf(RegExp('[，、,：: ]'));
        if (i > part.length ~/ 2) part = part.substring(0, i + 1);
      }
      final end = part.length == rest.length ? l.end : at + (l.end - at) * part.length ~/ rest.length;
      out.add(Line(at, end, part.trim(), spk: l.spk));
      rest = rest.substring(part.length).trimLeft();
      at = end;
    }
  }
  return out.length > kLinesMax ? out.sublist(0, kLinesMax) : out;
}

/// 标记落在哪几句上。一句管到下一句开口之前：人多半是听完了才按。
Set<int> starred(List<Line> lines, Iterable<RecMark> marks) {
  final out = <int>{};
  for (final m in marks) {
    if (lines.isEmpty) break;
    var i = lines.lastIndexWhere((l) => l.at <= m.ms);
    if (i < 0) i = 0;
    out.add(i);
  }
  return out;
}

/// 切成背夹的页：每页最多 12 句，也不许超过一条控制消息的大小。
List<List<Utterance>> pagesOf(List<Line> lines, Set<int> marked) {
  final pages = <List<Utterance>>[];
  var size = 0;
  for (final (i, l) in lines.indexed) {
    final u = Utterance(i: i, t0Ms: l.at, spk: l.spk, text: l.text, mark: marked.contains(i) ? true : null);
    final n = utf8.encode(jsonEncode(u.toJson())).length + 1;
    if (pages.isEmpty || pages.last.length == kPageLines || size + n > kPageBytes) {
      pages.add([]);
      size = 0;
    }
    pages.last.add(u);
    size += n;
  }
  return pages;
}

/* ---------------- 热词 ---------------- */

/// 到处都有的词，当热词没用，反而可能把别的话带偏。「产品评审」这样全由它们拼成的也不要。
final _common = RegExp(
  '会议|评审|周会|例会|晨会|早会|沟通|同步|讨论|对齐|汇报|复盘|项目|产品|方案|进度|需求|工作|部门|团队'
  '|the|and|for|with|meeting|weekly|sync|review',
  caseSensitive: false,
);

/// 用户自己填的热词，加上这场会标题里的专名和组织者的名字：人名、产品名最容易听错。
List<String> hotwordsOf(Kernel k, Rec r) {
  final e = eventOf(k, r);
  final title = e?.title ?? (r.by == TitleBy.none ? '' : r.title);
  final words = [
    for (final w in title.split(RegExp(r'''[\s,，.。:：;；/、|｜\-—_+&()（）\[\]【】《》<>"“”'‘’#@!！?？]+''')))
      if (w.length >= 2 &&
          w.length <= 15 &&
          w.replaceAll(_common, '').isNotEmpty &&
          !RegExp(r'^\d+$').hasMatch(w))
        w,
  ];
  return {
    ...k.prefs.value.hotwords,
    ...words.take(kEventWords),
    if (e != null && e.organizer.length >= 2 && e.organizer.length <= 15) e.organizer,
  }.toList();
}

/// 这场录音是在哪个日程上录的。背夹没带编号时，找前后 10 分钟内的那一场。
CalEvent? eventOf(Kernel k, Rec r) {
  final id = r.eventId, t = r.start;
  return ((id == null ? null : k.agenda.byId(id)) ?? (t == null ? null : k.agenda.around(t)))?.raw;
}
