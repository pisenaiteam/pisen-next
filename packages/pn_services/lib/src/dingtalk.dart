/// 钉钉：日历、会议名单、待办、听记、本人信息。五个 MCP 服务，各有各的地址，授权可以共用。
///
/// 工具和字段出处：钉钉 MCP 市场的公开定义（https://aihub.dingtalk.com ，
/// 编号 1050 日历、2034 待办、2701 会议、9383 听记、2400 通讯录）。
/// 听记的返回市场里没写字段，用的是钉钉官方命令行 dws（Apache-2.0）里的。
library;

import 'dart:convert';

import 'api.dart';
import 'errors.dart';
import 'mcp.dart';
import 'net.dart';
import 'oauth.dart';

enum DingPart {
  calendar('日历'),
  todo('待办'),
  conference('会议'),
  minutes('听记'),
  contact('通讯录');

  const DingPart(this.label);
  final String label;

  /// 授权方式用的官方地址。
  Uri get oauthUrl => Uri.parse('https://mcp-gw.dingtalk.com/oauth/server/$name');

  Map<String, String> get tools => switch (this) {
    calendar => const {'list_calendar_events': '查日程', 'respond': '回复日程'},
    todo => const {'get_user_todos': '查待办', 'create_personal_todo': '建待办', 'update_todo_done_status': '勾待办'},
    conference => const {'list_meeting_members': '查会议里有谁'},
    minutes => const {
      'create_upload_session': '上传录音',
      'complete_upload_session': '生成听记',
      'get_minutes_transcription': '取听记原文',
      'get_minutes_ai_summary': '取听记纪要',
      'list_minutes_todos': '取听记待办',
    },
    contact => const {'get_current_user_profile': '查本人信息'},
  };
}

/// 检查粘贴进来的地址，样子是 `https://mcp-gw.dingtalk.com/server/xxx?key=yyy`。不对就抛出带说法的异常。
Uri checkDingUrl(String pasted) {
  ServiceException bad(String text) =>
      ServiceException(ServiceId.dingtalk, ServiceErr.badRequest, text, code: 'url');
  final u = Uri.tryParse(pasted.trim());
  // 只认钉钉自己的域名：录音、日程都要往这个地址发，粘错了不能发给别人。
  if (u == null || u.scheme != 'https' || !(u.host == 'dingtalk.com' || u.host.endsWith('.dingtalk.com'))) {
    throw bad('这不是钉钉给的地址，去钉钉重新复制一次');
  }
  if ((u.queryParameters['key'] ?? '').isEmpty) throw bad(dingtalkHalfUrl);
  return u;
}

/// 连一个钉钉服务。有 [session] 走授权，没有就是粘贴来的地址。
McpClient dingClient(
  Net net,
  DingPart part,
  Uri url, {
  OAuthSession? session,
  McpTools? cached,
  void Function(McpTools)? onTools,
  DateTime Function()? now,
}) => McpClient(
  ServiceId.dingtalk,
  net,
  url,
  allow: part.tools,
  auth: session?.headers,
  emptyText: dingtalkEmpty,
  explain: (p) {
    if (session != null) return p.status == 401 ? reauth(ServiceId.dingtalk, code: 'http:401') : null;
    // 粘贴的地址失效时回哪个状态码，官方没写。
    if (const {401, 403, 404}.contains(p.status)) {
      return ServiceException(
        ServiceId.dingtalk,
        ServiceErr.auth,
        dingtalkReset,
        code: 'http:${p.status}',
        next: 'open_console',
      );
    }
    return null;
  },
  cached: cached,
  onTools: onTools,
  now: now,
);

typedef DingMe = ({String userId, String openId, String name, String org});

/// 一部分的连接和调用外壳。外壳各用各的：听记的地址失效了，不该把日历也标成有问题。
typedef DingLine = ({McpClient client, ServiceGate gate});

class DingTalk implements CalendarService, MeetingService {
  DingTalk(this.lines, {DingMe? me, this.onMe}) : _me = me;

  /// 连上了哪几部分。没连的那项能力用不了，别的照常。
  final Map<DingPart, DingLine> lines;

  /// 查到了本人信息，外面存起来。
  final void Function(DingMe me)? onMe;
  DingMe? _me;

  /// 查询 10 秒，写入 15 秒。
  static const _read = Duration(seconds: 10), _write = Duration(seconds: 15);

  ServiceGate gate(DingPart part) => _line(part).gate;

  DingLine _line(DingPart part) =>
      lines[part] ??
      (throw ServiceException(
        ServiceId.dingtalk,
        ServiceErr.notConfigured,
        '钉钉的「${part.label}」还没连上，去「连接与授权」里连一下',
        code: part.name,
        next: 'configure',
      ));

  Future<Map<String, dynamic>> _call(
    DingPart part,
    String tool,
    Map<String, dynamic> args, {
    Duration timeout = _read,
  }) async {
    final m = (await _line(part).client.call(tool, args, timeout: timeout)).map;
    // 成不成功有三种写法，有的还把真假写成文字，全都看。
    final codes = [
      for (final k in const ['errorCode', 'dingOpenErrcode'])
        if (m[k] != null && !const {'', '0'}.contains('${m[k]}')) '${m[k]}',
    ];
    if ('${m['success']}' == 'false' || codes.isNotEmpty) {
      throw DingFailure(codes.firstOrNull ?? 'failed', m['result']);
    }
    return m;
  }

  /// 我是谁。建待办要用户编号，对名单要 openDingTalkId。
  Future<DingMe> whoAmI() async {
    final known = _me;
    if (known != null) return known;
    final m = await gate(
      DingPart.contact,
    ).query(() => _call(DingPart.contact, 'get_current_user_profile', const {}));
    // 官方定义里 result 是数组：一个人可能在几个组织里，取第一个。
    final r = m['result'];
    final first = r is List ? r.firstOrNull : r;
    final e = first is Map ? first['orgEmployeeModel'] : null;
    if (e is! Map || e['userId'] is! String) throw const DingFailure('no_profile');
    String s(String k) => e[k] is String ? e[k] as String : '';
    final me = (userId: s('userId'), openId: s('openDingTalkId'), name: s('orgUserName'), org: s('orgName'));
    onMe?.call(me);
    return _me = me;
  }

  /* ---------------- 日历 ---------------- */

  @override
  String get source => 'dingtalk';

  @override
  Future<List<CalEvent>> list(DateTime from, DateTime to) async => gate(DingPart.calendar).query(() async {
    // 接口按「几点开始」筛。多日日程、跨夜的会开始得早，往前多要一天才不漏。
    final start = DateTime(from.year, from.month, from.day - 1);
    final out = <CalEvent>[];
    String? cursor;
    for (var page = 0; page < 5; page++) {
      final m = await _call(DingPart.calendar, 'list_calendar_events', {
        'startTime': start.millisecondsSinceEpoch,
        'endTime': to.millisecondsSinceEpoch,
        'limit': 100,
        'cursor': ?cursor,
      });
      final r = m['result'] as Map<String, dynamic>? ?? const {};
      for (final e in (r['events'] as List? ?? const []).cast<Map<String, dynamic>>()) {
        final ev = _event(e);
        if (ev != null && ev.end.isAfter(from) && ev.start.isBefore(to)) out.add(ev);
      }
      final next = r['nextCursor'];
      if (r['hasMore'] != true || next is! String || next.isEmpty || next == cursor) break;
      cursor = next;
    }
    return out..sort((a, b) => a.start.compareTo(b.start));
  });

  static CalEvent? _event(Map<String, dynamic> e) {
    final allDay = e['isAllDay'] == true;
    final start = _time(e['start'], allDay), end0 = _time(e['end'], allDay);
    if (start == null || e['id'] is! String) return null;
    // 全天日程的结束日期含不含当天，官方没写。结束不晚于开始时按一整天算。
    final end = end0 != null && end0.isAfter(start)
        ? end0
        : (allDay ? DateTime(start.year, start.month, start.day + 1) : start);
    String s(Object? v) => v is String ? v.trim() : '';
    Map<String, dynamic> obj(Object? v) => v is Map<String, dynamic> ? v : const {};
    List<Map<String, dynamic>> all(Object? v) =>
        v is List ? v.whereType<Map<String, dynamic>>().toList() : const [];
    final people = all(e['attendees']);
    final me = people.where((p) => p['self'] == true).firstOrNull;
    final owner = obj(e['organizer']);
    final online = obj(e['onlineMeetingInfo']);
    final conference = s(online['conferenceId']), code = s(obj(online['extraInfo'])['roomCode']);
    return CalEvent(
      id: e['id'] as String,
      source: 'dingtalk',
      title: s(e['summary']),
      start: start,
      end: end,
      allDay: allDay,
      place: {
        s(e['location']),
        for (final r in all(e['meetingRooms'])) s(r['roomName']),
      }.where((x) => x.isNotEmpty).join('、'),
      organizer: s(owner['displayName']),
      people: people.length,
      joinUrl: s(online['url']).isEmpty ? null : Uri.tryParse(s(online['url'])),
      myReply: switch (s(me?['responseStatus'])) {
        'accepted' => Reply.accepted,
        'declined' => Reply.declined,
        'tentative' => Reply.tentative,
        // 自己发起的会不在参会人里，当然是参加。
        _ => me == null && owner['self'] == true ? Reply.accepted : Reply.none,
      },
      cancelled: e['status'] == 'cancelled',
      conferenceId: conference.isEmpty ? null : conference,
      roomCode: code.isEmpty ? null : code,
    );
  }

  static DateTime? _time(Object? t, bool allDay) {
    if (t is! Map) return null;
    final v = allDay ? t['date'] ?? t['dateTime'] : t['dateTime'];
    return v is String ? DateTime.tryParse(v)?.toLocal() : null;
  }

  /// 「测试」按钮：查今天的一条日程。今天没有日程也算通。
  Future<void> ping(DateTime today) async {
    final start = DateTime(today.year, today.month, today.day);
    await gate(DingPart.calendar).query(
      () => _call(DingPart.calendar, 'list_calendar_events', {
        'startTime': start.millisecondsSinceEpoch,
        'endTime': DateTime(start.year, start.month, start.day + 1).millisecondsSinceEpoch,
        'limit': 1,
      }),
    );
  }

  @override
  Future<void> reply(String eventId, Reply r) async => gate(DingPart.calendar).write(
    () => _call(DingPart.calendar, 'respond', {
      'eventId': eventId,
      'responseStatus': r == Reply.none ? 'needsAction' : r.name,
    }, timeout: _write),
  );

  /* ---------------- 会议 ---------------- */

  @override
  Future<bool?> amIn(CalEvent e) async {
    final id = e.conferenceId, code = e.roomCode;
    if (id == null && code == null) return null;
    try {
      final me = await whoAmI();
      if (me.openId.isEmpty) return null;
      String? token;
      for (var page = 0; page < 5; page++) {
        final m = await gate(DingPart.conference).query(
          () => _call(DingPart.conference, 'list_meeting_members', {
            if (id != null) 'conferenceId': id else 'roomCode': code,
            'maxResults': 100,
            'nextToken': ?token,
          }),
        );
        final r = m['result'] as Map<String, dynamic>;
        if (r['meetingStatus'] == 'ENDED') return false;
        final members = (r['members'] as List).cast<Map<String, dynamic>>();
        if (members.any((x) => x['openDingTalkId'] == me.openId)) return true;
        final next = r['nextToken'];
        if (r['hasMore'] != true) return false;
        if (next is! String || next.isEmpty || next == token) return null;
        token = next;
      }
      return null;
    } on Object {
      // 会还没开始、不是参会人、没连会议服务，都会报错；业务只需要知道「查不到」。
      return null;
    }
  }
}

/// 钉钉办了但没办成。错误码没有公开的对照表，只能笼统说。
class DingFailure extends ServiceException {
  const DingFailure(String code, [this.result])
    : super(ServiceId.dingtalk, ServiceErr.upstream, '钉钉没办成，过一会儿再试', code: code);

  /// 失败时附带的内容，听记上传要看里面的 recoverable。
  final Object? result;
}

class DingTodos implements RemoteTodoService {
  DingTodos(this._d);
  final DingTalk _d;

  @override
  Future<String> create(String title, {DateTime? due, int priority = 20}) async {
    final me = await _d.whoAmI();
    final m = await _d
        .gate(DingPart.todo)
        .write(
          () => _d._call(DingPart.todo, 'create_personal_todo', {
            'PersonalTodoCreateVO': {
              'subject': title,
              'executorIds': [me.userId],
              'priority': priority,
              if (due != null) 'dueTime': due.millisecondsSinceEpoch,
            },
          }, timeout: DingTalk._write),
        );
    final id = (m['result'] as Map<String, dynamic>?)?['taskId'];
    // 建成了但没拿到编号：不能当成没建，再建一次就重复了。
    if (id == null) {
      throw const ServiceException(
        ServiceId.dingtalk,
        ServiceErr.upstream,
        '钉钉没给待办编号，去钉钉看看建成没有',
        code: 'no_task_id',
        maybeDone: true,
        next: 'open_app',
      );
    }
    return '$id';
  }

  @override
  Future<void> setDone(String id, bool done) async => _d.gate(DingPart.todo).write(() async {
    // 这两个参数官方定义都是文字，不是真假值。
    final m = await _d._call(DingPart.todo, 'update_todo_done_status', {
      'taskId': id,
      'isDone': '$done',
    }, timeout: DingTalk._write);
    final r = m['result'];
    if (r is Map && '${r['success']}' == 'false') throw const DingFailure('not_updated');
  });

  @override
  Future<List<RemoteTodo>> list({bool includeDone = false}) async => _d.gate(DingPart.todo).query(() async {
    final out = <RemoteTodo>[];
    for (var page = 1; page <= 10; page++) {
      final m = await _d._call(DingPart.todo, 'get_user_todos', {
        'pageNum': '$page',
        'pageSize': '50',
        'roleTypes': ['executor'],
        if (!includeDone) 'todoStatus': 'false',
      });
      final r = m['result'] as Map<String, dynamic>? ?? const {};
      for (final t in (r['todoCards'] as List? ?? const []).cast<Map<String, dynamic>>()) {
        final due = t['dueTime'];
        out.add(
          RemoteTodo(
            '${t['taskId']}',
            t['subject'] as String? ?? '',
            due: due is num && due > 0 ? DateTime.fromMillisecondsSinceEpoch(due.toInt()) : null,
            done: '${t['finalStatusStage']}' == '2',
          ),
        );
      }
      if (r['hasMore'] != true) break;
    }
    return out;
  });
}

class DingMinutes implements MinutesService {
  DingMinutes(this._d);
  final DingTalk _d;

  @override
  Future<({String session, Uri putUrl, DateTime expire, int minBytesPerSec})> createUpload(
    String fileName,
    int size, {
    String? title,
  }) async => _d.gate(DingPart.minutes).query(() async {
    final m = await _d._call(DingPart.minutes, 'create_upload_session', {
      'fileName': fileName,
      'fileSize': size,
      'title': ?title,
      // 不写的话会不会在钉钉里推一张卡，官方没说，所以明确不要。
      'minutesOption': {'enableMessageCard': false},
    }, timeout: DingTalk._write);
    final r = m['result'] as Map<String, dynamic>;
    return (
      session: r['sessionId'] as String,
      putUrl: Uri.parse(r['presignedUrl'] as String),
      expire: _d.gate(DingPart.minutes).now().add(Duration(seconds: (r['expireSeconds'] as num).toInt())),
      minBytesPerSec: (r['minUploadBytesPerSecond'] as num? ?? 0).toInt(),
    );
  });

  /// 官方写明同一个会话重复调用只会建一份，所以照查询办，失败自动再试一次。
  @override
  Future<String> complete(String session) async => _d.gate(DingPart.minutes).query(() async {
    final Map<String, dynamic> m;
    try {
      m = await _d._call(DingPart.minutes, 'complete_upload_session', {
        'sessionId': session,
      }, timeout: DingTalk._write);
    } on DingFailure catch (e) {
      final r = e.result;
      final again = r is Map && '${r['recoverable']}' == 'true';
      throw ServiceException(
        ServiceId.dingtalk,
        again ? ServiceErr.upstream : ServiceErr.expired,
        again ? '钉钉还没收到录音，过一会儿再试' : '这次上传作废了，要重新上传',
        code: e.code,
        retriable: again,
        next: 'retry',
      );
    }
    return (m['result'] as Map<String, dynamic>)['taskUuid'] as String;
  });

  @override
  Future<CloudMinutes?> poll(String taskId) async => _d.gate(DingPart.minutes).query(() async {
    final s = await _d._call(DingPart.minutes, 'get_minutes_ai_summary', {'taskUuid': taskId});
    final sr = s['result'];
    final summary = sr is Map && sr['fullSummary'] is String ? (sr['fullSummary'] as String).trim() : '';
    // 「还没好」是什么样官方没写。纪要最后才出来，纪要空着就当还没好。
    if (summary.isEmpty) return null;
    final sentences = await _transcript(taskId);
    if (sentences.isEmpty) return null;
    final t = await _d._call(DingPart.minutes, 'list_minutes_todos', {'taskUuid': taskId});
    final tr = t['result'];
    final items = tr is Map ? tr['dingtalkTodoList'] ?? tr['actions'] : null;
    return CloudMinutes(summary, sentences, [
      for (final i in items is List ? items : const <Object?>[]) ?_todoText(i),
    ]);
  }, count: false);

  Future<List<SttSentence>> _transcript(String taskId) async {
    final out = <SttSentence>[], seen = <String>{}, who = <String>[];
    String? token;
    for (var page = 0; page < 200; page++) {
      final m = await _d._call(DingPart.minutes, 'get_minutes_transcription', {
        'taskUuid': taskId,
        'direction': '0',
        'nextToken': ?token,
      });
      final r = m['result'] as Map<String, dynamic>? ?? const {};
      for (final p in (r['paragraphList'] as List? ?? const []).cast<Map<String, dynamic>>()) {
        // 翻页时同一段可能出现两次。
        if (!seen.add('${p['paragraphId'] ?? jsonEncode(p)}')) continue;
        final text = _first(p, const ['paragraph']);
        if (text == null) continue;
        final nick = _first(p, const ['speakerNick', 'nickName', 'nickname', 'subSpeakerNickname']);
        if (nick != null && !who.contains(nick)) who.add(nick);
        final begin = _ms(p, const ['startTime', 'beginTime']);
        final end = _ms(p, const ['endTime']);
        out.add(
          SttSentence(
            begin,
            end < begin ? begin : end,
            text,
            speaker: nick == null ? null : who.indexOf(nick),
          ),
        );
      }
      final next = r['nextToken'];
      if (r['hasNext'] != true || next is! String || next.isEmpty || next == token) break;
      token = next;
    }
    return out;
  }

  static String? _first(Map<String, dynamic> m, List<String> keys) {
    for (final k in keys) {
      final v = m[k];
      if (v is String && v.trim().isNotEmpty) return v.trim();
    }
    return null;
  }

  /// 官方说每段带时间，没写字段叫什么。取不到就是 0，业务按没有时间处理。
  static int _ms(Map<String, dynamic> m, List<String> keys) {
    for (final k in keys) {
      final v = num.tryParse('${m[k]}');
      if (v != null) return v.round();
    }
    return 0;
  }

  static String? _todoText(Object? i) {
    if (i is String) return i.trim().isEmpty ? null : i.trim();
    return i is Map<String, dynamic> ? _first(i, const ['content', 'title', 'subject', 'text']) : null;
  }
}
