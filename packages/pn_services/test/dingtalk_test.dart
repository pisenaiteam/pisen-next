import 'package:pn_services/pn_services.dart';
import 'package:pn_services/src/dingtalk.dart';
import 'package:pn_services/src/net.dart';
import 'package:test/test.dart';

import 'support/fake.dart';

/// 官方定义里一条日程的样子。
Map<String, dynamic> event(String id, String start, String end, [Map<String, dynamic> more = const {}]) => {
  'id': id,
  'summary': '周会 $id',
  'status': 'confirmed',
  'isAllDay': false,
  'start': {'dateTime': start, 'timeZone': 'Asia/Shanghai'},
  'end': {'dateTime': end, 'timeZone': 'Asia/Shanghai'},
  'attendees': [
    {'self': true, 'optional': false, 'displayName': '李雷', 'responseStatus': 'needsAction'},
    {'self': false, 'optional': false, 'displayName': '韩梅梅', 'responseStatus': 'accepted'},
  ],
  'organizer': {'self': false, 'optional': false, 'displayName': '韩梅梅'},
  ...more,
};

Map<String, dynamic> ok(Object? result) => {
  'success': true,
  'errorCode': '',
  'errorMsg': '',
  'result': result,
};

Map<String, dynamic> profile({String openId = 'open-me'}) => ok([
  {
    'isAdmin': false,
    'orgEmployeeModel': {
      'userId': 'u-1',
      'openDingTalkId': openId,
      'orgUserName': '李雷',
      'orgName': '品胜',
      'orgUserMobile': '13812345678',
    },
  },
]);

void main() {
  late FakeServer s;
  late Logs logs;
  late Map<DingPart, FakeMcp> fake;
  late DingTalk ding;
  late List<ServiceException?> results;

  DingTalk make([Iterable<DingPart> parts = DingPart.values]) {
    final net = logs.net();
    final gate = ServiceGate(
      ServiceId.dingtalk,
      net,
      onResult: results.add,
      retryDelay: Duration.zero,
      now: () => DateTime(2026, 12, 16),
    );
    return DingTalk({for (final p in parts) p: (client: dingClient(net, p, fake[p]!.url), gate: gate)});
  }

  setUp(() async {
    s = await FakeServer.start();
    logs = Logs(['ding-key-hidden', '李雷', '13812345678', '机密']);
    results = [];
    fake = {
      for (final p in DingPart.values)
        p: FakeMcp(s, path: '/server/${p.name}')
          ..key = 'ding-key-hidden'
          ..tools.addAll({for (final t in p.tools.keys) t: (a) => ok(<String, dynamic>{})}),
    };
    fake[DingPart.contact]!.tools['get_current_user_profile'] = (a) => profile();
    ding = make();
  });

  List<(String, Map<String, dynamic>)> used(DingPart p) => fake[p]!.used;

  test('粘贴的地址：缺了问号后面、不是钉钉的、好的', () {
    expect(
      () => checkDingUrl('https://mcp-gw.dingtalk.com/server/abc'),
      fails(ServiceErr.badRequest, '地址没复制完整，要带上问号后面那一段'),
    );
    for (final u in [
      'abc',
      'http://mcp-gw.dingtalk.com/server/a?key=1',
      'https://dingtalk.com.evil.cn/server/a?key=1',
    ]) {
      expect(() => checkDingUrl(u), fails(ServiceErr.badRequest, '这不是钉钉给的地址，去钉钉重新复制一次'), reason: u);
    }
    expect(checkDingUrl(' https://mcp-gw.dingtalk.com/server/abc?key=1 \n').queryParameters['key'], '1');
  });

  group('日历', () {
    test('请求范围、翻页、字段对应、按时间排', () async {
      fake[DingPart.calendar]!.tools['list_calendar_events'] = (a) => a['cursor'] == null
          ? ok({
              'events': [
                event('b', '2026-12-16T15:00:00+08:00', '2026-12-16T16:00:00+08:00', {
                  'location': '3 楼',
                  'meetingRooms': [
                    {'roomId': 'r', 'roomName': '珠峰'},
                  ],
                  'onlineMeetingInfo': {
                    'url': 'dingtalk://dingtalkclient/page/videoConf?x=1',
                    'conferenceId': 'conf-1',
                    'extraInfo': {'roomCode': '988 687 422', 'phones': '[]'},
                  },
                }),
                event('昨天就完了', '2026-12-15T15:00:00+08:00', '2026-12-15T16:00:00+08:00'),
                event('跨夜', '2026-12-15T23:00:00+08:00', '2026-12-16T10:00:00+08:00'),
              ],
              'hasMore': true,
              'nextCursor': 'c2',
            })
          : ok({
              'events': [
                event('全天', '', '', {
                  'isAllDay': true,
                  'start': {'date': '2026-12-16', 'timeZone': 'Asia/Shanghai'},
                  'end': {'date': '2026-12-16', 'timeZone': 'Asia/Shanghai'},
                }),
                event('取消了', '2026-12-16T18:00:00+08:00', '2026-12-16T19:00:00+08:00', {
                  'status': 'cancelled',
                }),
              ],
              'hasMore': false,
            });
      final from = DateTime(2026, 12, 16, 9), to = DateTime(2026, 12, 17);
      final list = await ding.list(from, to);
      expect(used(DingPart.calendar).map((u) => u.$2), [
        {
          'startTime': DateTime(2026, 12, 15).millisecondsSinceEpoch,
          'endTime': to.millisecondsSinceEpoch,
          'limit': 100,
        },
        {
          'startTime': DateTime(2026, 12, 15).millisecondsSinceEpoch,
          'endTime': to.millisecondsSinceEpoch,
          'limit': 100,
          'cursor': 'c2',
        },
      ]);
      expect(list.map((e) => e.id), ['跨夜', '全天', 'b', '取消了']);
      final b = list[2];
      expect(b.start.toUtc(), DateTime.utc(2026, 12, 16, 7));
      expect((b.title, b.place, b.organizer, b.people, b.source), ('周会 b', '3 楼、珠峰', '韩梅梅', 2, 'dingtalk'));
      expect(
        (b.conferenceId, b.roomCode, '${b.joinUrl}'),
        ('conf-1', '988 687 422', 'dingtalk://dingtalkclient/page/videoConf?x=1'),
      );
      expect((b.myReply, b.cancelled, b.allDay), (Reply.none, false, false));
      final day = list[1];
      expect((day.allDay, day.start, day.end), (true, DateTime(2026, 12, 16), DateTime(2026, 12, 17)));
      expect((list[3].cancelled, list[3].joinUrl, list[3].conferenceId), (true, null, null));
    });

    test('我的回复：参会人里有我看我的，自己发起的算参加', () async {
      Map<String, dynamic> me(String status) => {
        'attendees': [
          {'self': true, 'displayName': '李雷', 'responseStatus': status},
        ],
      };
      const at = ('2026-12-16T15:00:00+08:00', '2026-12-16T16:00:00+08:00');
      fake[DingPart.calendar]!.tools['list_calendar_events'] = (a) => ok({
        'events': [
          event('1', at.$1, at.$2, me('accepted')),
          event('2', at.$1, at.$2, me('declined')),
          event('3', at.$1, at.$2, me('tentative')),
          event('4', at.$1, at.$2, {
            'attendees': <Object>[],
            'organizer': {'self': true, 'displayName': '李雷'},
          }),
        ],
        'hasMore': false,
      });
      final r = await ding.list(DateTime(2026, 12, 16), DateTime(2026, 12, 17));
      expect(
        {for (final e in r) e.id: e.myReply},
        {'1': Reply.accepted, '2': Reply.declined, '3': Reply.tentative, '4': Reply.accepted},
      );
    });

    test('回复：四种说法；超时不自动重发，标「可能办了」', () async {
      for (final r in Reply.values) {
        await ding.reply('e1', r);
      }
      expect(used(DingPart.calendar).map((u) => u.$2['responseStatus']), [
        'needsAction',
        'accepted',
        'declined',
        'tentative',
      ]);
      fake[DingPart.calendar]!
        ..used.clear()
        ..tools['respond'] = (a) => const Cut();
      await expectLater(
        ding.reply('e1', Reply.accepted),
        throwsA(isA<ServiceException>().having((e) => (e.maybeDone, e.retriable), '可能办了、可以再试', (true, true))),
      );
      expect(used(DingPart.calendar).length, 1);
    });

    test('今天没有日程、对方少给字段，都不炸', () async {
      fake[DingPart.calendar]!.tools['list_calendar_events'] = (a) => ok(null);
      expect(await ding.list(DateTime(2026, 12, 16), DateTime(2026, 12, 17)), isEmpty);
      fake[DingPart.calendar]!.tools['list_calendar_events'] = (a) => ok({
        'events': [
          {
            'id': 'x',
            'start': {'dateTime': '2026-12-16T15:00:00+08:00'},
          },
          {'id': '没时间'},
        ],
      });
      final e = (await ding.list(DateTime(2026, 12, 16), DateTime(2026, 12, 17))).single;
      expect((e.id, e.title, e.end == e.start, e.people), ('x', '', true, 0));
    });
  });

  group('在不在会里', () {
    final e = CalEvent(
      id: 'e',
      source: 'dingtalk',
      title: 'x',
      start: DateTime(2026),
      end: DateTime(2026),
      conferenceId: 'conf-1',
      roomCode: '988 687 422',
    );
    Map<String, dynamic> page(List<String> ids, {String status = 'ONGOING', String? next}) => ok({
      'meetingStatus': status,
      'members': [
        for (final i in ids) {'openDingTalkId': i, 'nickname': '李雷'},
      ],
      'hasMore': next != null,
      'nextToken': ?next,
    });
    void members(Tool f) => fake[DingPart.conference]!.tools['list_meeting_members'] = f;

    test('在、不在、翻到第二页才找到、会已经散了', () async {
      members((a) => page(['a', 'open-me']));
      expect(await ding.amIn(e), isTrue);
      expect(used(DingPart.conference).single.$2, {'conferenceId': 'conf-1', 'maxResults': 100});
      members((a) => page(['a', 'b']));
      expect(await ding.amIn(e), isFalse);
      members((a) => a['nextToken'] == null ? page(['a'], next: 'n2') : page(['open-me']));
      expect(await ding.amIn(e), isTrue);
      members((a) => page(['open-me'], status: 'ENDED'));
      expect(await ding.amIn(e), isFalse);
    });

    test('查不到一律给 null，不抛错', () async {
      final plain = CalEvent(id: 'p', source: 'phone', title: '', start: DateTime(2026), end: DateTime(2026));
      expect(await ding.amIn(plain), isNull);
      members((a) => {'success': false, 'errorCode': 'NO_PERMISSION', 'errorMsg': '机密'});
      expect(await ding.amIn(e), isNull);
      members((a) => const HttpErr(500));
      expect(await ding.amIn(e), isNull);
      expect(await make([DingPart.calendar]).amIn(e), isNull);
      fake[DingPart.contact]!.tools['get_current_user_profile'] = (a) => profile(openId: '');
      expect(await make().amIn(e), isNull);
    });
  });

  group('待办', () {
    late DingTodos todos;
    setUp(() => todos = DingTodos(ding));

    test('建：参数包一层，执行人是自己；本人信息只查一次', () async {
      fake[DingPart.todo]!.tools['create_personal_todo'] = (a) => ok({'taskId': 'T-1', 'subject': 'x'});
      final due = DateTime(2026, 12, 18, 18);
      expect(await todos.create('交报告', due: due, priority: 30), 'T-1');
      expect(await todos.create('交报告'), 'T-1');
      expect(used(DingPart.todo).map((u) => u.$2), [
        {
          'PersonalTodoCreateVO': {
            'subject': '交报告',
            'executorIds': ['u-1'],
            'priority': 30,
            'dueTime': due.millisecondsSinceEpoch,
          },
        },
        {
          'PersonalTodoCreateVO': {
            'subject': '交报告',
            'executorIds': ['u-1'],
            'priority': 20,
          },
        },
      ]);
      expect(used(DingPart.contact).length, 1);
    });

    test('建的时候断了、或者没给编号：不重发，标「可能建了」', () async {
      fake[DingPart.todo]!.tools['create_personal_todo'] = (a) => const Cut();
      await expectLater(todos.create('x'), fails(ServiceErr.upstream, anything, anything, true));
      expect(used(DingPart.todo).length, 1);
      fake[DingPart.todo]!.tools['create_personal_todo'] = (a) => ok(<String, dynamic>{});
      await expectLater(todos.create('x'), fails(ServiceErr.upstream, anything, 'no_task_id', true));
    });

    test('勾掉：两个参数都是文字', () async {
      fake[DingPart.todo]!.tools['update_todo_done_status'] = (a) => {
        'result': {'success': true},
      };
      await todos.setDone('T-1', true);
      expect(used(DingPart.todo).single.$2, {'taskId': 'T-1', 'isDone': 'true'});
      fake[DingPart.todo]!.tools['update_todo_done_status'] = (a) => {
        'result': {'success': false},
      };
      await expectLater(
        todos.setDone('T-1', false),
        fails(ServiceErr.upstream, '钉钉没办成，过一会儿再试', 'not_updated'),
      );
    });

    test('拉取：三个必填参数都带上；翻页；完成状态', () async {
      fake[DingPart.todo]!.tools['get_user_todos'] = (a) => ok({
        'hasMore': a['pageNum'] == '1',
        'todoCards': [
          {
            'taskId': 'T-${a['pageNum']}',
            'subject': '写周报',
            'dueTime': a['pageNum'] == '1' ? 1797580800000 : null,
            'finalStatusStage': a['pageNum'] == '1' ? 0 : 2,
          },
        ],
      });
      final l = await todos.list(includeDone: true);
      expect(l.map((t) => (t.id, t.title, t.done)), [('T-1', '写周报', false), ('T-2', '写周报', true)]);
      expect(l.first.due!.millisecondsSinceEpoch, 1797580800000);
      expect(l.last.due, isNull);
      expect(used(DingPart.todo).first.$2, {
        'pageNum': '1',
        'pageSize': '50',
        'roleTypes': ['executor'],
      });
      fake[DingPart.todo]!.used.clear();
      await todos.list();
      expect(used(DingPart.todo).first.$2['todoStatus'], 'false');
    });
  });

  group('听记', () {
    late DingMinutes min;
    setUp(() => min = DingMinutes(ding));
    void tool(String name, Tool f) => fake[DingPart.minutes]!.tools[name] = f;

    test('开始上传：明确不推卡片', () async {
      tool(
        'create_upload_session',
        (a) => ok({
          'sessionId': 'S-1',
          'presignedUrl': 'https://oss.example.com/a?Signature=x',
          'expireSeconds': 600,
          'minUploadBytesPerSecond': 2048,
        }),
      );
      final u = await min.createUpload('meeting.ogg', 12345, title: '周会');
      expect((u.session, u.putUrl.host, u.minBytesPerSec), ('S-1', 'oss.example.com', 2048));
      expect(u.expire, DateTime(2026, 12, 16, 0, 10));
      expect(used(DingPart.minutes).single.$2, {
        'fileName': 'meeting.ogg',
        'fileSize': 12345,
        'title': '周会',
        'minutesOption': {'enableMessageCard': false},
      });
    });

    test('上传完成：重复调用没关系，断了自动再来一次；作废的要重新上传', () async {
      var n = 0;
      tool('complete_upload_session', (a) => n++ == 0 ? const Cut() : ok({'taskUuid': 'M-1'}));
      expect(await min.complete('S-1'), 'M-1');
      expect(n, 2);
      tool(
        'complete_upload_session',
        (a) => {
          'success': false,
          'errorCode': 'E',
          'result': {'recoverable': 'false'},
        },
      );
      await expectLater(min.complete('S-1'), fails(ServiceErr.expired, '这次上传作废了，要重新上传', 'E'));
      tool(
        'complete_upload_session',
        (a) => {
          'success': false,
          'errorCode': 'E',
          'result': {'recoverable': 'true'},
        },
      );
      await expectLater(min.complete('S-1'), fails(ServiceErr.upstream, '钉钉还没收到录音，过一会儿再试'));
    });

    test('还没好给 null；好了给纪要、原文、待办', () async {
      tool(
        'get_minutes_ai_summary',
        (a) => {'success': 'true', 'result': <String, dynamic>{}, 'dingOpenErrcode': '0'},
      );
      expect(await min.poll('M-1'), isNull);
      tool(
        'get_minutes_ai_summary',
        (a) => {
          'success': 'true',
          'dingOpenErrcode': 0,
          'result': {'fullSummary': '## 结论\n按期发布'},
        },
      );
      tool('get_minutes_transcription', (a) => ok({'paragraphList': <Object>[], 'hasNext': false}));
      expect(await min.poll('M-1'), isNull, reason: '纪要有了、原文还没有');
      tool(
        'get_minutes_transcription',
        (a) => a['nextToken'] == null
            ? ok({
                'paragraphList': [
                  {
                    'paragraphId': 'p1',
                    'speakerNick': '李雷',
                    'paragraph': '先说进度',
                    'startTime': 100,
                    'endTime': '2300',
                  },
                  {'paragraphId': 'p2', 'speakerNick': '韩梅梅', 'paragraph': '没问题'},
                ],
                'hasNext': true,
                'nextToken': 'n2',
              })
            : ok({
                'paragraphList': [
                  {'paragraphId': 'p2', 'speakerNick': '韩梅梅', 'paragraph': '没问题'},
                  {'paragraphId': 'p3', 'speakerNick': '李雷', 'paragraph': '散会'},
                ],
                'hasNext': false,
              }),
      );
      tool(
        'list_minutes_todos',
        (a) => ok({
          'actions': [
            '发通知',
            {'content': '订场地'},
            {'x': 1},
            '',
          ],
        }),
      );
      final m = (await min.poll('M-1'))!;
      expect(m.summaryMarkdown, '## 结论\n按期发布');
      expect(m.sentences.map((x) => (x.beginMs, x.endMs, x.text, x.speaker)), [
        (100, 2300, '先说进度', 0),
        (0, 0, '没问题', 1),
        (0, 0, '散会', 0),
      ]);
      expect(m.todos, ['发通知', '订场地']);
    });
  });

  group('出错', () {
    test('钉钉说没办成：三种写法都认', () async {
      for (final bad in [
        {'success': false, 'errorMsg': '机密'},
        {'success': 'false', 'errorCode': 'X1'},
        {'success': true, 'dingOpenErrcode': 40035},
      ]) {
        fake[DingPart.calendar]!.tools['list_calendar_events'] = (a) => bad;
        await expectLater(
          ding.list(DateTime(2026, 12, 16), DateTime(2026, 12, 17)),
          fails(ServiceErr.upstream, '钉钉没办成，过一会儿再试'),
          reason: '$bad',
        );
      }
    });

    test('粘贴的地址失效、一个能力都没开通、只缺一项、这一块没连', () async {
      for (final status in [401, 403, 404]) {
        fake[DingPart.calendar]!
          ..keyStatus = status
          ..key = 'changed';
        final net = logs.net();
        final url = s.url('/server/calendar?key=ding-key-hidden');
        final d = DingTalk({
          DingPart.calendar: (
            client: dingClient(net, DingPart.calendar, url),
            gate: ServiceGate(ServiceId.dingtalk, net),
          ),
        });
        await expectLater(d.reply('e', Reply.accepted), fails(ServiceErr.auth, '这个地址被重置过，去钉钉重新复制一次'));
      }
      fake[DingPart.calendar]!
        ..key = 'ding-key-hidden'
        ..tools.clear();
      await expectLater(make().reply('e', Reply.accepted), fails(ServiceErr.toolMissing, '这个服务在钉钉里还没开通能力'));
      fake[DingPart.calendar]!.tools['别的'] = (a) => '';
      await expectLater(make().reply('e', Reply.accepted), fails(ServiceErr.toolMissing, '这个钉钉账号没有开放「回复日程」'));
      await expectLater(
        DingTodos(make([DingPart.calendar])).list(),
        fails(ServiceErr.notConfigured, '钉钉的「待办」还没连上，去「连接与授权」里连一下'),
      );
    });

    test('查询断一次自动好', () async {
      var n = 0;
      fake[DingPart.calendar]!.tools['list_calendar_events'] = (a) =>
          n++ == 0 ? const Cut() : ok({'events': <Object>[]});
      expect(await ding.list(DateTime(2026, 12, 16), DateTime(2026, 12, 17)), isEmpty);
      expect(results.map((e) => e == null), [false, true]);
    });
  });
}
