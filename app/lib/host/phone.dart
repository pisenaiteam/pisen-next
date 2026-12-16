import 'dart:async';

import 'package:pn_brain/pn_brain.dart' show HostPhone, PhoneCaps, PhoneEvent, PhonePhase;

import 'native.dart';

/// 手机的电话能力。
///
/// 安卓走系统给「伴侣设备 App」留的路：和背夹建立系统关联 + `MANAGE_ONGOING_CALLS` 授权后，
/// 系统会把通话交给我们的 InCallService（安卓侧 PnPhone.kt 里的 ClipCallService）。没授权、系统版本不够、
/// 厂商没放行时，能力位如实报 false，只剩打开拨号盘。
/// iPhone 的来电由背夹自己经系统通知处理，App 这边只有拨号盘。
class NativePhone implements HostPhone {
  NativePhone(this._native);
  final Native _native;
  PhoneCaps _caps = const PhoneCaps();

  @override
  PhoneCaps get caps => _caps;

  /// 授权变了、回到前台时重新问一次。
  Future<void> refresh() async {
    try {
      final m = await _native.map('phone.caps');
      bool on(String k) => m[k] == true;
      _caps = PhoneCaps(
        see: on('see'),
        answer: on('answer'),
        reject: on('reject'),
        sms: on('sms'),
        hangup: on('hangup'),
        dial: on('dial'),
      );
    } on HostError {
      _caps = const PhoneCaps();
    }
  }

  /// 开始听的时候，正在进行的通话会先补报一次：安卓常常是来电把 App 叫起来的，
  /// 等 Dart 跑起来，电话早就在响了。
  @override
  Stream<PhoneEvent> get events => Stream.multi((out) {
    Map<String, Object?>? last;
    void add(Map<String, Object?> e) {
      final same = last != null && const ['phase', 'number', 'name', 'at'].every((k) => last![k] == e[k]);
      last = e;
      if (same) return;
      out.add(
        PhoneEvent(
          PhonePhase.values.byName(e['phase']! as String),
          number: e['number'] as String?,
          name: e['name'] as String?,
          at: switch (e['at']) {
            final int ms => DateTime.fromMillisecondsSinceEpoch(ms),
            _ => null,
          },
        ),
      );
    }

    out.onCancel = _native.on('phone').listen(add, onError: out.addError).cancel;
    _native
        .call<List<Object?>>('phone.now')
        .then((now) => now?.forEach((e) => add((e! as Map).cast<String, Object?>())))
        // 苹果没有这一条。
        .catchError((Object _) {}, test: (e) => e is HostError);
  }, isBroadcast: true);

  Future<bool> _do(String method, [Map<String, Object?> args = const {}]) async {
    try {
      return await _native.call<bool>(method, args) ?? false;
    } on HostError {
      return false;
    }
  }

  @override
  Future<bool> answer() => _do('phone.answer');

  @override
  Future<bool> reject({String? sms}) => _do('phone.reject', {'sms': sms});

  @override
  Future<bool> hangup() => _do('phone.hangup');

  @override
  Future<bool> dialPad(String number) =>
      _do('phone.dial', {'number': number.replaceAll(RegExp(r'[^\d+*#,;]'), '')});
}
