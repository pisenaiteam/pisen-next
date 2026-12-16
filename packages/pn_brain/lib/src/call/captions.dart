import 'dart:async';
import 'dart:typed_data';
import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart';
import '../kernel.dart';

/// A physical tap on the clip starts a stream only after the phone has
/// explicitly enabled captions for this call. No recording is saved here.
class CallCaptions {
  CallCaptions(this.k, this.allowed, this.show);
  final Kernel k;
  final bool Function(String id) allowed;
  final void Function(String id, String text, bool partial) show;
  StreamSubscription<Uint8List>? _mic;
  StreamSubscription<SttPartial>? _words;
  SttStream? _stt;
  String _req = '', _call = '';
  final _seen = <String>[];
  Timer? _pace;
  String? _latest;

  void register() {
    k.clip.on<PushAiBegin>((p) async {
      if (p.kind != EVoiceKind.listen || _seen.contains(p.reqId)) return;
      final id = p.callId;
      if (id == null || !allowed(id)) return;
      _seen.add(p.reqId);
      if (_seen.length > 12) _seen.removeAt(0);
      cancel();
      _req = p.reqId;
      _call = id;
      final stt = _stt = k.hub.stt?.openStream(hotwords: k.prefs.value.hotwords);
      if (stt == null) return;
      _words = stt.results.listen(
        (r) {
          if (_stt != stt || !allowed(id)) return;
          if (r.isFinal) {
            _pace?.cancel();
            _pace = null;
            _latest = null;
            show(id, r.text, false);
          } else {
            _latest = r.text;
            _pace ??= Timer(const Duration(milliseconds: 350), () {
              _pace = null;
              if (allowed(id) && _latest != null) show(id, _latest!, true);
            });
          }
        },
        onError: (Object e) {
          if (_stt == stt) cancel();
        },
      );
      _mic = k.clip
          .hear(p.stream)
          .packets
          .listen(
            (packet) {
              if (_stt != stt || !allowed(id)) return;
              if (packet.isNotEmpty) stt.add(packet);
            },
            onError: (Object e) {
              if (_stt == stt) cancel();
            },
          );
    });
    k.clip.on<PushAiEnd>((p) async {
      if (p.reqId != _req) return;
      final active = _stt;
      if (active != null && !p.cancelled && allowed(_call)) {
        try {
          await active.finish().timeout(const Duration(seconds: 3));
        } catch (_) {
          /* A broken stream must not be uploaded again. */
        }
      }
      if (_stt == active) cancel();
    });
  }

  void cancel() {
    _pace?.cancel();
    _pace = null;
    _latest = null;
    unawaited(_mic?.cancel());
    unawaited(_words?.cancel());
    unawaited(_stt?.cancel().catchError((Object _) {}));
    _mic = null;
    _words = null;
    _stt = null;
    _req = '';
    _call = '';
  }
}
