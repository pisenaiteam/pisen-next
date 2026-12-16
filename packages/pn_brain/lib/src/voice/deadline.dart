/// 从松手算起还剩多少时间。只认计时器，不认手机时间：手机时间会被人拨、被网络校准，差一小时就全乱了。
library;

import 'dart:async';

import 'package:pn_services/pn_services.dart';

import 'limits.dart';

class Deadline {
  Deadline() {
    _soon = Timer(kGiveUp - kRetryLeast, () => short = true);
    _end = Timer(kGiveUp, _over.complete);
  }

  late final Timer _soon, _end;
  final _over = Completer<void>();

  /// 剩下的时间不够再问一次了。
  bool short = false;

  /// 等 [f]，最多等到时间用完：到点就放掉它，按 [who] 超时算。
  /// [cancel] 一取消也马上不等了，不管服务自己理不理：这句话删掉了、数据清空了，后到的结果不能再写回去。
  Future<T> wait<T>(Future<T> f, ServiceId who, CancelToken cancel) {
    final stop = Completer<T>();
    void end(ServiceErr kind, String text) {
      if (!stop.isCompleted) stop.completeError(ServiceException(who, kind, text));
    }

    unawaited(
      _over.future.then((_) {
        end(ServiceErr.timeout, '这次没成，再说一遍。可能是网慢，也可以在手机上点「再办一次」。');
        cancel.cancel();
      }),
    );
    cancel.onCancel(() => end(ServiceErr.cancelled, '这句不要了。'));
    return Future.any([f, stop.future]);
  }

  void stop() {
    _soon.cancel();
    _end.cancel();
  }
}
