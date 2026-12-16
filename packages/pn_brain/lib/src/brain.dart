import 'package:pn_services/pn_services.dart';
import 'account/account.dart';
import 'act/act.dart';
import 'api.dart';
import 'badge/badge.dart';
import 'call/call.dart';
import 'cards/cards.dart';
import 'connect/connect.dart';
import 'diag/diag.dart';
import 'files/files.dart';
import 'host.dart';
import 'join/join.dart';
import 'kernel.dart';
import 'link/link.dart';
import 'live.dart';
import 'ota/ota.dart';
import 'plan/plan.dart';
import 'prefs/prefs.dart';
import 'rec/rec.dart';
import 'store.dart';
import 'todo/todo.dart';
import 'trip/price.dart';
import 'trip/ride.dart';
import 'voice/voice_module.dart';

/// Phone, desktop and integration tests use the same composition root.
Future<Brain> startBrain(Host host) async {
  final hub = await DefaultServiceHub.open(host.vault, openAuth: host.opener.authorize, now: host.now);
  final k = Kernel(host: host, hub: hub, store: FileStore('${host.dataDir}/brain'));
  final b = _Brain(k, hub);
  try {
    await b.start();
    return b;
  } catch (_) {
    await b.close();
    rethrow;
  }
}

final class _Brain implements Brain {
  _Brain(this.k, this.hub);
  final Kernel k;
  final DefaultServiceHub hub;
  bool closed = false;
  final started = <BrainModule>[];
  @override
  late final LinkModule clip;
  @override
  late final TodayApi today;
  @override
  late final PlanModule agenda;
  @override
  late final TodoApi todos;
  @override
  late final RecordApi records;
  @override
  late final VoiceModule talk;
  @override
  late final CallModule calls;
  @override
  late final BadgeModule badge;
  @override
  late final FilesModule files;
  @override
  late final ConnectModule connect;
  @override
  late final AccountModule account;
  @override
  late final OtaApi ota;
  @override
  late final DiagApi diag;
  @override
  late final PrefsModule prefs;
  @override
  Live<AppBanner?> get banner => k.banner;

  Future<void> start() async {
    clip = LinkModule(k);
    k.clip = clip;
    final diagnostics = DiagModule(k);
    k.trace = diagnostics;
    diag = diagnostics.api;
    account = AccountModule(k);
    k.cloud = account;
    prefs = PrefsModule(k);
    connect = ConnectModule(k);
    final cards = CardsModule(k);
    k.cards = cards;
    k.today = cards.today;
    today = cards.today;
    final actions = ActModule(k);
    k.acts = actions;
    agenda = PlanModule(k);
    k.agenda = agenda;
    final ride = RideModule(k), price = PriceModule(k);
    k.ride = ride;
    k.price = price;
    final tasks = TodoModule(k);
    k.todos = tasks;
    todos = tasks.api;
    final rec = RecModule(k);
    k.records = rec.port;
    records = rec.api;
    calls = CallModule(k);
    k.calls = calls;
    talk = VoiceModule(k);
    k.talk = talk;
    final update = OtaModule(k);
    ota = update.api;
    files = FilesModule(k);
    badge = BadgeModule(k);
    // Register handlers before allowing automatic reconnection.
    k.modules.addAll([
      account,
      prefs,
      diagnostics,
      connect,
      actions,
      cards,
      agenda,
      tasks,
      JoinModule(k),
      ride,
      price,
      rec,
      calls,
      talk,
      badge,
      files,
      update,
      clip,
    ]);
    for (final m in k.modules) {
      started.add(m);
      await m.start();
    }
  }

  @override
  Future<void> close() async {
    if (closed) return;
    closed = true;
    Object? first;
    for (final m in started.reversed) {
      try {
        await m.stop();
      } catch (e) {
        first ??= e;
      }
    }
    hub.close();
    await Future.wait([k.prefs.close(), k.tracks.close(), k.banner.close()]);
    if (first != null) throw first;
  }
}
