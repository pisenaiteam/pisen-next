/// 分帧：8 字节头的编码、切片、拼包。格式见 docs/02-协议.md 第 2 节。
library;

import 'dart:typed_data';

import 'gen/messages.g.dart' show Lim;

const int kFrameHead = 8;
const int kFrameVersion = 1;

abstract final class Magic {
  static const int ctl = 0x43, voice = 0x56, file = 0x46;
}

abstract final class FrameFlag {
  static const int first = 1, last = 2, isAck = 4, needAck = 8;
}

/// 拼好或拆出来的一条东西。
sealed class FrameItem {
  const FrameItem();
}

class CtlMessage extends FrameItem {
  const CtlMessage(this.id, this.body, {this.isAck = false, this.needAck = false});

  /// 消息号。0 = 不要应答。
  final int id;
  final Uint8List body;
  final bool isAck;
  final bool needAck;
}

/// 一个完整的 Opus 包。
class VoicePacket extends FrameItem {
  const VoicePacket(this.stream, this.seq, this.data, {this.lost = 0});

  /// 会话号：背夹来的 = ai_begin.stream，发给背夹的 = play_id。
  final int stream;
  final int seq;
  final Uint8List data;

  /// 这一包前面丢了几包。
  final int lost;
}

class FileChunk extends FrameItem {
  const FileChunk(this.xfer, this.off, this.data, {this.last = false});
  final int xfer;
  final int off;
  final Uint8List data;
  final bool last;
}

Uint8List _frame(int magic, int flags, int sub, int a, int b, Uint8List body, int from, int to) {
  final f = Uint8List(kFrameHead + to - from);
  f[0] = magic;
  f[1] = kFrameVersion;
  f[2] = flags;
  f[3] = sub;
  f[4] = a & 0xFF;
  f[5] = a >> 8 & 0xFF;
  f[6] = b & 0xFF;
  f[7] = b >> 8 & 0xFF;
  f.setRange(kFrameHead, f.length, body, from);
  return f;
}

List<Uint8List> _slice(int magic, int flags, int sub, int id, Uint8List body, int maxFrame) {
  final room = maxFrame - kFrameHead;
  if (room <= 0) throw ArgumentError.value(maxFrame, 'maxFrame', '放不下帧头');
  if (body.isEmpty || body.length > 0xFFFF) throw ArgumentError.value(body.length, 'body', '长度不对');
  return [
    for (var o = 0; o < body.length; o += room)
      _frame(
        magic,
        flags | (o == 0 ? FrameFlag.first : 0) | (o + room >= body.length ? FrameFlag.last : 0),
        sub,
        id,
        body.length,
        body,
        o,
        o + room < body.length ? o + room : body.length,
      ),
  ];
}

/// 把一条控制消息切成帧。整条超过 [Lim.ctlMax] 抛 [ArgumentError]。
List<Uint8List> sliceCtl(
  Uint8List body, {
  required int id,
  required int maxFrame,
  bool isAck = false,
  bool needAck = false,
}) {
  if (body.length > Lim.ctlMax) throw ArgumentError.value(body.length, 'body', '控制消息超过 ${Lim.ctlMax} 字节');
  final flags = (isAck ? FrameFlag.isAck : 0) | (needAck ? FrameFlag.needAck : 0);
  return _slice(Magic.ctl, flags, 0, id, body, maxFrame);
}

/// 把一个 Opus 包切成帧。通常一帧就够。
List<Uint8List> sliceVoice(Uint8List packet, {required int stream, required int seq, required int maxFrame}) =>
    _slice(Magic.voice, 0, stream, seq & 0xFFFF, packet, maxFrame);

/// 文件的一块。[data] 不能超过 maxFrame − 8。
Uint8List fileFrame(int xfer, int off, Uint8List data, {bool last = false}) =>
    _frame(Magic.file, last ? FrameFlag.last : 0, xfer, off & 0xFFFF, off >> 16 & 0xFFFF, data, 0, data.length);

class _Partial {
  _Partial(this.id, this.total, this.flags);
  final int id, total, flags;
  final BytesBuilder buf = BytesBuilder(copy: false);
}

/// 一个方向、一条线路上的拆帧器。控制通道和大数据通道可以共用一个，互不影响。
///
/// [badFrames] 的数法（固件照此实现，样本见 protocol/fixtures/frames.json）：
/// 每收到一帧，只要这一帧让拆帧器丢了东西——它自己，或者上一条没收完的——就加 1。
class FrameParser {
  /// 语音包的上限。一个 60 ms 的 Opus 包最多 3 个 1275 字节的帧，再加几个字节的头。
  static const int voiceMax = 4096;

  int badFrames = 0;

  /// 按序号跳变数出来的语音丢包。
  int lostVoice = 0;

  _Partial? _ctl;
  final Map<int, _Partial> _voice = {};
  final Map<int, int> _lastSeq = {};

  /// 重新连接后调用，清掉没拼完的和各条语音流的序号。
  void reset() {
    _ctl = null;
    _voice.clear();
    _lastSeq.clear();
  }

  /// 忘掉一条语音流的序号。流编号会循环使用，新的一句开始前要调。
  void resetVoice(int stream) {
    _voice.remove(stream);
    _lastSeq.remove(stream);
  }

  /// 喂一帧。凑齐一条就返回，否则返回 null。
  FrameItem? add(Uint8List f) {
    if (f.length < kFrameHead || f[1] != kFrameVersion) return _bad();
    final a = f[4] | f[5] << 8, b = f[6] | f[7] << 8;
    switch (f[0]) {
      case Magic.file:
        return FileChunk(f[3], a | b << 16, f.sublist(kFrameHead), last: f[2] & FrameFlag.last != 0);
      case Magic.ctl:
        final (p, done) = _join(_ctl, f, a, b, Lim.ctlMax);
        _ctl = done ? null : p;
        if (!done || p == null) return null;
        return CtlMessage(
          p.id,
          p.buf.takeBytes(),
          isAck: p.flags & FrameFlag.isAck != 0,
          needAck: p.flags & FrameFlag.needAck != 0,
        );
      case Magic.voice:
        final s = f[3];
        final (p, done) = _join(_voice.remove(s), f, a, b, voiceMax);
        if (!done && p != null) _voice[s] = p;
        if (!done || p == null) return null;
        return _voiceDone(s, p);
      default:
        return _bad();
    }
  }

  Null _bad() {
    badFrames++;
    return null;
  }

  /// 把一帧接到 [cur] 上。返回（还留着的那条，是不是收齐了）；第一项为 null 表示丢了。
  (_Partial?, bool) _join(_Partial? cur, Uint8List f, int id, int total, int max) {
    final flags = f[2], n = f.length - kFrameHead;
    final first = flags & FrameFlag.first != 0;
    // 来了新的首片，上一条没收完就不要了
    var dropped = first && cur != null;
    var p = cur;
    if (first) p = total == 0 || total > max ? null : _Partial(id, total, flags);
    if (p != null && (p.id != id || p.total != total || p.buf.length + n > total)) p = null;
    if (p == null) dropped = true;
    if (p != null) {
      p.buf.add(Uint8List.sublistView(f, kFrameHead));
      if (flags & FrameFlag.last != 0) {
        if (p.buf.length == total) {
          if (dropped) badFrames++;
          return (p, true);
        }
        p = null;
        dropped = true;
      }
    }
    if (dropped) badFrames++;
    return (p, false);
  }

  VoicePacket? _voiceDone(int stream, _Partial p) {
    final prev = _lastSeq[stream];
    var lost = 0;
    if (prev != null) {
      final d = (p.id - prev) & 0xFFFF;
      // 重复的、比上一包还旧的，放出去只会让声音倒退
      if (d == 0 || d >= 0x8000) return _bad();
      lost = d - 1;
      lostVoice += lost;
    }
    _lastSeq[stream] = p.id;
    return VoicePacket(stream, p.id, p.buf.takeBytes(), lost: lost);
  }
}

/// 一次拆很多帧，测试和生成样本用。
List<FrameItem> parseFrames(Iterable<Uint8List> frames, [FrameParser? parser]) {
  final p = parser ?? FrameParser();
  return [
    for (final f in frames)
      if (p.add(f) case final FrameItem it) it,
  ];
}
