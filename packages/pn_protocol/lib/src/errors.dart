/// 和背夹打交道时的失败，以及给用户看的一句话。
library;

import 'gen/messages.g.dart' show ClipErr;

enum ClipErrKind {
  /// 线路断了。等着的请求会立刻收到它。
  closed,

  /// 重发过还是没有应答。背夹可能办了也可能没办，花钱的事不许自动再来一次。
  timeout,

  /// 背夹明确说不行，[ClipError.code] 是它给的错误名。
  refused,

  /// 回来的东西看不懂。
  badReply,

  /// 会话校验没过：不是绑定时的那台背夹，或者密钥对不上。
  auth,

  /// 传文件没传成。
  transfer,
}

class ClipError implements Exception {
  const ClipError(this.kind, this.code, {this.op = '', this.field, this.detail});

  const ClipError.closed([String? detail]) : this(ClipErrKind.closed, linkLost, detail: detail);

  /// 背夹回的 error，例 `not_found`、`bad_field:limit`。
  factory ClipError.refused(String op, String error) {
    final i = error.indexOf(':');
    return i < 0
        ? ClipError(ClipErrKind.refused, error, op: op)
        : ClipError(ClipErrKind.refused, error.substring(0, i), op: op, field: error.substring(i + 1));
  }

  static const String linkLost = 'link_lost';
  static const String badReply = 'bad_reply';
  static const String badClip = 'bad_clip';

  final ClipErrKind kind;

  /// [ClipErr] 里的名字，或上面三个。
  final String code;
  final String op;

  /// 只有 bad_field 有：哪个字段不对。
  final String? field;

  /// 只进日志。
  final String? detail;

  /// 给用户看的。
  String get userText => _text[code] ?? '背夹没办成，请重试';

  @override
  String toString() =>
      'ClipError(${kind.name} $code${field == null ? '' : ':$field'}${op.isEmpty ? '' : ' @$op'}${detail == null ? '' : ' $detail'})';
}

const _update = '背夹没听懂这条命令，请把 App 和背夹都更新到最新';
const _text = <String, String>{
  ClipError.linkLost: '和背夹断开了，靠近一点再试',
  ClipError.badReply: _update,
  ClipError.badClip: '这台背夹和绑定时的不是同一台，请重新绑定',
  ClipErr.badJson: _update,
  ClipErr.badOp: _update,
  ClipErr.badField: _update,
  ClipErr.tooBig: '内容太长，背夹放不下',
  ClipErr.noSession: '正在和背夹重新核对，请稍等再试',
  ClipErr.notBound: '这台背夹还没绑定',
  ClipErr.denied: '背夹现在不允许这样做',
  ClipErr.busy: '背夹正在忙别的，等一下再试',
  ClipErr.notFound: '背夹上已经没有这条了',
  ClipErr.noSpace: '背夹存满了，先清理一下',
  ClipErr.noMedia: '背夹的录音盘用不了',
  ClipErr.lowBatt: '背夹电量太低，先充一会儿',
  ClipErr.recording: '背夹正在录音，录完再试',
  ClipErr.inCall: '正在通话，打完再试',
  ClipErr.expired: '过期了，请重新来一次',
  ClipErr.badSig: '背夹没认出这台手机，请重新绑定',
  ClipErr.badHash: '传输出错，内容对不上，请重试',
  ClipErr.notSupported: '这台背夹没有这个功能',
  ClipErr.needScreen: '请在背夹屏幕上确认',
  ClipErr.cancelled: '已取消',
  ClipErr.io: '背夹读写出错，请重试',
  ClipErr.timeout: '背夹没回应，靠近一点再试',
  ClipErr.internal: '背夹出了点问题，请重试；一直不行就重启背夹',
};
