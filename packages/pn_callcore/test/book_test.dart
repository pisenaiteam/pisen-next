import 'dart:async';
import 'dart:convert';

import 'package:pn_callcore/pn_callcore.dart';
import 'package:test/test.dart';

import 'util/mem_store.dart';

Matcher coreError(String code) => throwsA(isA<CoreError>().having((e) => e.code, 'code', code));

void main() {
  test('全新的一份：默认设置、四条常备指令，不写盘', () async {
    final store = MemStore();
    final book = await CallBook.open(store);
    addTearDown(book.dispose);
    final s = book.data.settings;
    expect(
      (s.mode, s.typedWait, s.polish, s.salesMode, s.salesMaxTurns, s.learnMyCalls),
      ('auto', const Duration(seconds: 15), false, 'probe', 6, true),
    );
    expect(book.data.scenes.map((e) => e.name), ['快递放门口', '外卖放门口', '工作来电', '亲友约事']);
    expect(book.data.scenes.every((e) => e.status == BookScene.confirmed), isTrue);
    expect([
      book.data.personas,
      book.data.drafts,
      book.data.people,
      book.data.hotwords,
    ], everyElement(isEmpty));
    expect((book.problem, book.dropped, store.writes), (null, 0, 0));
    expect(CallBook.builtinPersonas.map((e) => e.id), ['warm', 'friend', 'work', 'brisk', 'neutral', 'calm']);
  });

  test('改设置、指令、人设、名单、热词，存盘再读回来一样', () async {
    final store = MemStore();
    final book = await CallBook.open(store);
    addTearDown(book.dispose);
    final seen = <BookData>[];
    book.changes.listen(seen.add);
    await book.edit((e) {
      expect(e.setSettings(tellAddress: true).tellAddress, isTrue);
      e.setSettings(
        ownerCall: '林工',
        ownerName: '林小明',
        polish: true,
        typedWait: const Duration(seconds: 20),
        secrets: ['幸福里3栋'],
      );
      // 一整句里有住址：整句都当住址，默认不说。想让「放门口」随时能说，就两样分开给
      final s = e.putScene(const BookScene(name: '外卖', instruction: '外卖放门口不用敲门，进门右转上4楼'));
      expect((s.intent, s.preference, s.address), ('delivery', '', '外卖放门口不用敲门，进门右转上4楼'));
      final t = e.putScene(
        const BookScene(name: '快递', instruction: '放门口，进门右转上4楼', preference: '放门口', address: '进门右转上4楼'),
      );
      expect((t.intent, t.preference, t.address), ('express', '放门口', '进门右转上4楼'));
      final p = e.putPersona(
        const BookPersona(
          name: '老张',
          numbers: ['+86 138-0000-1234'],
          relation: 'friend',
          base: 'friend',
          callThem: '胖子',
          greeting: '喂，{caller}？',
          phrases: ['得嘞'],
          ring: Duration(seconds: 3),
        ),
      );
      expect(
        [p.numbers, p.ring, p.learned],
        [
          ['13800001234'],
          const Duration(seconds: 3),
          isEmpty,
        ],
      );
      e.setSettings(persona: p.id);
      expect(
        e.putPerson(const BookPerson(number: '13900000001', name: '妈妈', tier: BookPerson.vip)).tier,
        'vip',
      );
      e.setHotwords(['品胜', '林工']);
    });
    await pumpEventQueue();
    expect([seen.length, store.writes], [1, 1]);
    final again = await CallBook.open(MemStore(store.text));
    addTearDown(again.dispose);
    expect(again.text, book.text);
    final d = again.data;
    expect(
      [d.settings.ownerCall, d.settings.polish, d.settings.tellAddress, d.settings.secrets],
      [
        '林工',
        true,
        true,
        ['幸福里3栋'],
      ],
    );
    expect(
      [d.scenes.length, d.personas.single.callThem, d.people.single.name, d.hotwords],
      [
        6,
        '胖子',
        '妈妈',
        ['品胜', '林工'],
      ],
    );
  });

  test('改指令原文就重新拆地址，旧的拆法不跟着走', () async {
    final book = await CallBook.open(MemStore());
    addTearDown(book.dispose);
    final s = await book.edit((e) => e.putScene(const BookScene(name: '外卖', instruction: '放门口，进门右转上4楼')));
    final t = await book.edit((e) => e.putScene(s.copyWith(instruction: '放前台')));
    expect((t.id, t.instruction, t.preference, t.address), (s.id, '放前台', '放前台', ''));
    final u = await book.edit((e) => e.putScene(s.copyWith(name: '外卖放门口')));
    expect((u.name, u.address), ('外卖放门口', s.address));
    expect((await book.edit((e) => e.setSceneStatus(s.id, BookScene.off))).status, 'off');
    await book.edit((e) => e.removeScene(s.id));
    expect(book.data.scenes.length, 4);
  });

  test('内容不对：说得出是哪一项，整次改动都不算', () async {
    final store = MemStore();
    final book = await CallBook.open(store);
    addTearDown(book.dispose);
    final before = book.text;
    await expectLater(book.edit((e) => e.setSettings(mode: 'fast')), coreError('bad_field:mode'));
    await expectLater(
      book.edit((e) => e.setSettings(typedWait: const Duration(seconds: 4))),
      coreError('bad_field:typed_wait_s'),
    );
    await expectLater(book.edit((e) => e.setSettings(opener: '长' * 41)), coreError('too_long:opener'));
    await expectLater(book.edit((e) => e.setSettings(persona: 'p99')), coreError('bad_field:persona'));
    await expectLater(
      book.edit((e) => e.putScene(const BookScene(instruction: ''))),
      coreError('bad_field:instruction'),
    );
    await expectLater(
      book.edit((e) => e.putPerson(const BookPerson(note: '谁'))),
      coreError('bad_field:number'),
    );
    await expectLater(book.edit((e) => e.removeScene('s99')), coreError('not_found'));
    await expectLater(
      book.edit((e) {
        e.setSettings(ownerCall: '林工');
        e.setHotwords(['好的', '长' * 11]);
      }),
      coreError('too_long:hotwords'),
    );
    expect((book.text, store.writes, book.data.settings.ownerCall), (before, 0, ''));
  });

  // 留置缺陷 8 的前一半：旧固件先改内存再写盘，写失败了界面上却已经是新的
  test('没存成：抛出来，内存里还是旧的，之后还能再改', () async {
    final store = MemStore();
    final book = await CallBook.open(store);
    addTearDown(book.dispose);
    final seen = <BookData>[];
    book.changes.listen(seen.add);
    await book.edit((e) => e.setSettings(ownerCall: '林工'));
    final before = book.text;
    store.writeError = StateError('盘满了');
    await expectLater(book.edit((e) => e.setSettings(ownerCall: '小林')), throwsStateError);
    expect((book.text, book.data.settings.ownerCall, store.text, seen.length), (before, '林工', before, 1));
    store.writeError = null;
    await book.edit((e) => e.setSettings(ownerCall: '小林'));
    expect((book.data.settings.ownerCall, jsonDecode(store.text!)['settings']['owner_call']), ('小林', '小林'));
  });

  // 留置缺陷 8 的后一半：旧固件读到坏文件就当空的，下一次保存把用户的全盖掉
  test('存的内容坏了：原样留一份，用默认的顶上，说得出原因', () async {
    for (final (text, why) in [
      ('{"schema":"pisen.call/1","scenes":[', 'bad_json'),
      ('{"schema":"别的"}', 'bad_schema'),
      ('', 'bad_json'),
      ('[]', 'bad_json'),
    ]) {
      final store = MemStore(text);
      final book = await CallBook.open(store);
      expect((book.problem, book.data.scenes.length), (why, 4), reason: text);
      expect(store.broken, [text]);
      book.dispose();
    }
  });

  test('个别条目坏了：只丢那几条，数得出来，原文也留一份', () async {
    final good = await CallBook.open(MemStore());
    final j = jsonDecode(good.text) as Map<String, Object?>;
    good.dispose();
    (j['scenes']! as List<Object?>).add({'id': 'x', 'instruction': 5});
    (j['people']! as List<Object?>).addAll([
      {'note': '没号码没名字'},
      {'number': '13800001234'},
    ]);
    (j['settings']! as Map<String, Object?>)['mode'] = 'future';
    final store = MemStore(jsonEncode(j));
    final book = await CallBook.open(store);
    addTearDown(book.dispose);
    expect(
      (book.problem, book.dropped, book.data.scenes.length, book.data.people.length, book.data.settings.mode),
      (null, 3, 4, 1, 'auto'),
    );
    expect(store.broken.length, 1);
  });

  test('读不出来就抛，不拿默认值顶替', () async {
    await expectLater(CallBook.open(MemStore()..readError = StateError('读盘出错')), throwsStateError);
  });

  test('同时改几次：排队，一次也不丢', () async {
    final store = MemStore()..gate = Completer();
    final book = await CallBook.open(store);
    addTearDown(book.dispose);
    final all = [
      for (var i = 0; i < 8; i++) book.edit((e) => e.putPerson(BookPerson(number: '1380000000$i'))),
    ];
    await Future<void>.delayed(Duration.zero);
    expect((store.writes, book.data.people.length), (1, 0), reason: '第一次还没存完，后面的等着');
    store.gate!.complete();
    await Future.wait(all);
    expect((store.writes, book.data.people.length), (8, 8));
  });

  test('没有变化就不写盘', () async {
    final store = MemStore();
    final book = await CallBook.open(store);
    addTearDown(book.dispose);
    await book.edit((e) => e.setSettings(mode: 'auto'));
    await book.record(const []);
    expect(store.writes, 0);
  });

  test('通话收尾记进来：一条不成不影响别的', () async {
    final book = await CallBook.open(MemStore(), now: () => DateTime(2026, 12, 16, 10));
    addTearDown(book.dispose);
    final bad = await book.record([
      {'op': 'call_done', 'number': '13800001234', 'name': '', 'intent': 'delivery', 'risk': false},
      {'op': 'persona_learn', 'id': 'p9', 'hints': <String, Object?>{}},
      {
        'op': 'scene_draft',
        'scene': {'name': '快递放货架', 'intent': 'express', 'instruction': '快递放楼下货架'},
      },
    ]);
    expect(bad, ['persona_learn: not_found']);
    expect(
      (book.data.people.single.calls, book.data.people.single.deliveries, book.data.people.single.last),
      (1, 1, DateTime(2026, 12, 16, 10)),
    );
    final d = book.data.scenes.last;
    expect((d.name, d.status), ('快递放货架', BookScene.draft));
    expect((await book.edit((e) => e.setSceneStatus(d.id, BookScene.confirmed))).status, BookScene.confirmed);
  });

  test('放掉以后：不能再改，正在存的那次照样算数', () async {
    final store = MemStore()..gate = Completer();
    final book = await CallBook.open(store);
    final done = book.edit((e) => e.setSettings(ownerCall: '林工'));
    await Future<void>.delayed(Duration.zero);
    book.dispose();
    book.dispose();
    store.gate!.complete();
    expect((await done).ownerCall, '林工');
    expect(store.text, contains('林工'));
    await expectLater(book.edit((e) => e.setHotwords([])), throwsStateError);
    expect(() => CallSession(book, const CallStart(callId: 'c', backend: 'sim')), throwsStateError);
  });

  test('edit() 里 await 之后再改：抛，不碰已经放掉的内存', () async {
    final book = await CallBook.open(MemStore());
    addTearDown(book.dispose);
    final late = await book.edit(
      (e) => [
        () async {
          await Future<void>.delayed(const Duration(milliseconds: 5));
          e.setHotwords(['晚了']);
        },
      ],
    );
    await expectLater(late.single(), throwsStateError);
    expect(book.data.hotwords, isEmpty);
  });
}
