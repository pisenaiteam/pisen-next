/// 从事实推出界面要看的样子：走到哪一步、被什么拦着、下一步能做什么。这里什么都不改。
library;

import 'dart:math';

import 'package:pn_protocol/pn_protocol.dart';
import 'package:pn_services/pn_services.dart' show ServiceErr, ServiceId;

import '../api.dart';
import '../fmt.dart';
import '../kernel.dart';
import '../live.dart';
import 'model.dart';
import 'text.dart';

/// 此刻手上正在干的。重启就没了，所以不放进 [Rec]。
class Now {
  /// 正在取哪一条，取到百分之几。
  String? fetching;
  int pct = 0;

  /// 哪一条都取不了：盘借给了电脑、盘坏了、手机存不下。空 = 没拦着。
  String hold = '';

  /// 哪几条取不动，为什么。
  final stuck = <String, Trouble>{};

  /// 手机连着 Wi-Fi。
  bool wifi = false;

  /// 手机没网。
  bool offline = false;
}

/// 一条记录走到哪一步。
class Look {
  const Look(
    this.stage,
    this.status, {
    this.pct,
    this.level = Level.busy,
    this.fix = Fix.none,
    this.arg,
    this.code = '',
  });
  final RecStage stage;
  final String status;
  final int? pct;
  final Level level;
  final Fix fix;
  final String? arg;

  /// 没整理成的原因名，给背夹。
  final String code;
}

const String kNoVoice = '没听到人说话';

class View {
  View(this.k, this.now);
  final Kernel k;
  final Now now;

  bool get consent => k.clip.settings.value.cloudOk == true;

  /// 背夹和手机两边都允许，才自动取。
  bool get auto =>
      k.clip.settings.value.recSync != false &&
      switch (k.prefs.value.fetch) {
        FetchWhen.always => true,
        FetchWhen.wifi => now.wifi,
        FetchWhen.manual => false,
      };

  /// 没配按段识别、只配了整场转写的，就用整场转写。每一段都转好了的，接起来就行，不用再花一遍。
  Engine engineOf(Rec r) =>
      r.engine == Engine.seg && k.hub.stt == null && k.hub.longStt != null && !r.segs.every(r.segDone)
      ? Engine.long
      : r.engine;

  Look look(Rec r) {
    if (!r.hasTalk) return const Look(RecStage.ready, '', level: Level.plain);
    final linked = k.clip.ready.value;
    if (r.live) {
      return linked
          ? const Look(RecStage.recording, '正在录')
          : const Look(RecStage.recording, '断开前还在录，连上后接着收', level: Level.plain, fix: Fix.connect);
    }
    if (r.ready) return const Look(RecStage.ready, '', level: Level.plain);
    if (r.foreign) {
      return const Look(RecStage.onClip, '以前整理过，内容在背夹上', level: Level.plain, fix: Fix.retry);
    }
    if (!r.whole) {
      if (now.fetching == r.id) return Look(RecStage.fetching, '正在传到手机', pct: now.pct);
      return _waitSound(r, linked);
    }
    if (!r.hasSound && r.builtRun != r.run) {
      final why = r.segs.isEmpty ? '这场没录到声音' : '声音没传过来，背夹上也没有了';
      return _stopped(r, why, level: Level.bad, code: 'no_audio');
    }
    return _waitText(r);
  }

  /// 停下来了，等用户来办。以前整理好过的，那一份还在、照样能看，只说这一遍没成。
  Look _stopped(
    Rec r,
    String why, {
    Level level = Level.warn,
    Fix fix = Fix.none,
    String? arg,
    required String code,
  }) => r.readyAt == null
      ? Look(RecStage.failed, why, level: level, fix: fix, arg: arg, code: code)
      : Look(RecStage.ready, '重新整理没成：$why', level: Level.warn, fix: fix, arg: arg);

  Look _waitSound(Rec r, bool linked) {
    Look held(String s, [Fix fix = Fix.none, Level level = Level.plain]) =>
        Look(RecStage.onClip, s, level: level, fix: fix);
    if (!linked) return held('还在背夹上，连上后自动传', Fix.connect);
    if (now.hold.isNotEmpty) return held(now.hold, Fix.retry, Level.warn);
    if (!r.want && !auto) {
      return switch (k.prefs.value.fetch) {
        FetchWhen.wifi when k.clip.settings.value.recSync != false => held('等手机连上 Wi-Fi 再传', Fix.retry),
        _ => held('还在背夹上，点一下再传', Fix.retry),
      };
    }
    if (now.stuck[r.id] case final t?) return held(t.text, t.fix, Level.warn);
    return held('排着队，等会儿传');
  }

  Look _waitText(Rec r) {
    final sum = r.builtRun == r.run;
    final stage = sum ? RecStage.summarizing : RecStage.transcribing;
    final doing = sum ? '整理' : '转写';
    if (!consent) return Look(stage, '等你同意把录音发去转写', level: Level.warn, arg: 'cloud_ok');
    if (r.trouble case final t? when r.stuck || t.fix == Fix.configure) {
      return _stopped(r, t.text, fix: t.fix, arg: t.arg, code: t.code ?? '');
    }
    if (!sum && k.hub.stt == null && k.hub.longStt == null) {
      return _stopped(
        r,
        '还没接上语音服务，原声在',
        fix: Fix.configure,
        arg: ServiceId.bailian.name,
        code: ServiceErr.notConfigured.name,
      );
    }
    if (now.offline) return Look(stage, '手机没网，连上后接着$doing', level: Level.warn);
    if (r.nextAt case final at? when r.trouble != null && at.isAfter(k.now())) {
      return Look(stage, '没$doing成，${fmtClock(at)} 再试', level: Level.warn, fix: Fix.retry);
    }
    if (sum) return const Look(RecStage.summarizing, '正在整理三句话和待办');
    if (engineOf(r) != Engine.seg) return const Look(RecStage.transcribing, '正在整场转写，要几分钟');
    final all = r.segs.length, done = r.segs.where(r.segDone).length;
    return Look(RecStage.transcribing, '正在转写 ${min(done + 1, all)}/$all', pct: done * 100 ~/ all);
  }

  EAudioWhere audio(Rec r) {
    final phone = r.here.isNotEmpty && (r.missing.isEmpty || !r.clipAudio);
    return phone
        ? (r.clipAudio ? EAudioWhere.both : EAudioWhere.phone)
        : (r.clipAudio ? EAudioWhere.clip : EAudioWhere.none);
  }

  RecordRow row(Rec r) {
    final l = look(r);
    return RecordRow(
      id: r.id,
      kind: r.kind,
      title: r.showTitle,
      start: r.start,
      dur: Duration(milliseconds: r.durMs),
      stage: l.stage,
      pct: l.pct,
      level: l.level,
      status: l.status,
      line: r.line,
      audio: audio(r),
      marks: r.stars.length,
      todosLeft: r.openTasks.length,
    );
  }

  RecordDetail detail(Rec r, List<Line> text) {
    final l = look(r);
    final star = starred(text, r.stars);
    // 整理好了但三句话是摘的原话：告诉页面怎么能换成大模型写的。
    final (fix, arg) = r.ready && r.plain ? (r.trouble?.fix ?? Fix.retry, r.trouble?.arg) : (l.fix, l.arg);
    return RecordDetail(
      row: row(r),
      lines: r.lines,
      todos: [
        for (final t in r.todos)
          MinuteItem(
            t.idx,
            t.title,
            due: t.due,
            allDay: t.allDay,
            who: t.who,
            added: t.added,
            dropped: t.dropped,
          ),
      ],
      text: [
        for (final (i, x) in text.indexed)
          SaidLine(
            i,
            Duration(milliseconds: x.at),
            x.text,
            spk: x.spk,
            mark: star.contains(i),
          ),
      ],
      speakers: r.speakers,
      marks: r.marks,
      body: r.body,
      facts: r.facts,
      fix: fix,
      fixArg: arg,
      canRedo: canRedo(r),
      engine: engine(r),
    );
  }

  bool canRedo(Rec r) =>
      r.hasTalk &&
      !r.live &&
      (r.ready || r.stuck) &&
      (r.here.isNotEmpty || r.clipAudio) &&
      (k.hub.stt != null || k.hub.longStt != null || k.hub.minutes != null);

  /// 页脚那一行：用什么转的，哪里不完整。
  String engine(Rec r) {
    if (r.textRun == 0) return '';
    return [
      r.textBy.label,
      if (r.holes > 0) '有 ${r.holes} 段没转成文字',
      if (r.plain && r.sumRun > 0) '三句话是摘的原话',
      if (r.clipGone) '背夹上已删',
    ].join(' · ');
  }
}
