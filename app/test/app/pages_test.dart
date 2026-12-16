import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/app/dev.dart';
import 'package:pisen_next/app/page_spec.dart';
import 'package:pisen_next/app/routes.dart';
import 'package:pisen_next/app/shell.dart';
import 'package:pisen_next/design/design.dart';
import 'package:pisen_next/pages/placeholder.dart';

import '../support/app_frame.dart';
import '../support/fake_native.dart';

void main() {
  group('路由表', () {
    test('路径不重复；页签都在；二级页的「返回」写的是真有的页', () {
      final paths = [for (final p in kPages) p.path];
      expect(paths.toSet(), hasLength(paths.length));
      expect(paths, containsAll(kTabs));
      final titles = {for (final p in kPages) p.title};
      for (final p in kPages) {
        expect(p.back.isEmpty, kTabs.contains(p.path), reason: p.path);
        if (p.back.isNotEmpty) expect(titles, contains(p.back), reason: p.path);
        // 还没做的页必须写清楚该有什么，接手的人才有得对。
        if (p.build == null) expect(p.outline, isNotEmpty, reason: p.path);
      }
    });

    test('任务里点名要有的页都登记了', () {
      const must = {
        '/services': '连接与授权',
        '/device/storage': '存储与文件',
        '/device/selftest': '硬件自检',
        '/call': '来电助理',
        '/diagnose': '诊断',
        '/about': '关于',
        '/permissions': '手机权限',
        '/device/settings': '背夹设置',
        '/device/wifi': '背夹的 Wi-Fi',
        '/device/firmware': '固件升级',
        '/device/reclaim': '是你恢复的出厂吗',
        '/device/forget': '还差一步',
        '/card/received': '收到的名片',
        '/records/todos': '待办',
        '/records/live': '正在录',
        '/today/event': '日程详情',
        '/device/factory': '产线自检',
        '/privacy': '隐私',
        '/help': '帮助与反馈',
        '/help/report': '举报这条',
      };
      for (final e in must.entries) {
        expect(pageOf(e.key)?.title, e.value);
      }
    });

    test('代码里写到的每个跳转地址都有对应的页', () {
      final go = RegExp(r"""(?:go\(|row\([^)]*?)'(/[a-z/]+)""");
      for (final f in Directory('lib').listSync(recursive: true).whereType<File>()) {
        if (!f.path.endsWith('.dart')) continue;
        for (final m in go.allMatches(f.readAsStringSync())) {
          // 正式版没有调试页，入口也不画出来。
          if (!kDevBuild && m[1]!.startsWith('/debug')) continue;
          expect(pageOf(m[1]!), isNotNull, reason: '${f.path}：${m[1]}');
        }
      }
    });

    test('大脑里写死的页面地址也都有对应的页', () {
      final groups = {for (final p in kPages) p.path.split('/')[1]};
      // 名字对不上任何一组的是接口地址、文件路径，不归这里管。
      final path = RegExp(r"'(/([a-z]+)(?:/[a-z]+)*)[?']");
      var n = 0;
      for (final f in Directory('../packages/pn_brain/lib').listSync(recursive: true).whereType<File>()) {
        if (!f.path.endsWith('.dart')) continue;
        for (final m in path.allMatches(f.readAsStringSync())) {
          if (!groups.contains(m[2])) continue;
          n++;
          expect(pageOf(m[1]!), isNotNull, reason: '${f.path}：${m[1]}');
        }
      }
      expect(n, greaterThan(0));
    });

    // docs/02 第 13 节：背夹上「在手机上看」带过来的 arg，每一种都要有页面接。
    test('背夹能叫手机打开的每一种内容都有页面', () {
      const to = {
        'rec': '/records/minutes?id=r1',
        'rec（闪记）': '/records/memo?id=m1',
        'rec（通话）': '/records/call?id=p1',
        'todo': '/records/todo?id=1',
        'event': '/today/event?id=1',
        'wifi': '/device/wifi?ssid=x',
        'badge': '/card',
        'setup': '/services/edit?id=bailian',
      };
      for (final e in to.entries) {
        expect(pageOf(e.value), isNotNull, reason: e.key);
      }
    });

    test('带参数的地址认得；不认识的是 null', () {
      expect(pageOf('/records/minutes?id=12')?.title, '会议纪要');
      expect(pageOf('/no/such'), isNull);
    });

    // 正式包里不许有调试页：flutter test --dart-define=PN_DEV=false 再跑一遍。
    test('调试页只在开发版', () {
      expect(kPages.any((p) => p.path.startsWith('/debug')), kDevBuild);
    });
  });

  group('参数传到页面', () {
    testWidgets('问号后面的参数原样给到 build', (t) async {
      final s = PageSpec(
        '/x',
        'x',
        back: '',
        build: (_, a) => Text('id=${a['id']}', textDirection: TextDirection.ltr),
      );
      await t.pumpWidget(Builder(builder: (c) => s.build!(c, Uri.parse('/x?id=a%20b').queryParameters)));
      expect(find.text('id=a b'), findsOneWidget);
    });

    testWidgets('不认识的地址给说明页，不崩', (t) async {
      await t.pumpWidget(frame(null, (c) => buildPage(c, '/old/link')));
      expect(find.byType(UnknownPage), findsOneWidget);
    });
  });

  // 每一页 × 浅色深色 × 三种字号，用最窄的屏。溢出、没有主题、读不到数据都会在这里报错。
  for (final b in Brightness.values) {
    for (final scale in [1.0, 2.0, 3.1]) {
      testWidgets('全部页面：${b.name}、字号 $scale 倍，窄屏不溢出', (t) async {
        setScreen(t, narrow);
        final native = FakeNative()..perms['calendar'] = 'granted';
        native.perms['location'] = 'blocked';
        final host = (await t.runAsync(native.host))!;
        for (final p in [...kPages.map((p) => p.path), 'shell']) {
          await t.pumpWidget(
            frame(
              host,
              (c) => KeyedSubtree(key: ValueKey(p), child: p == 'shell' ? const Shell() : buildPage(c, p)),
              brightness: b,
              scale: scale,
            ),
          );
          await t.pump(const Duration(milliseconds: 100));
          await t.drag(find.byType(Scrollable).first, const Offset(0, -3000));
          await t.pump(const Duration(milliseconds: 100));
          expect(t.takeException(), isNull, reason: p);
        }
        await t.pumpWidget(const SizedBox());
      });
    }
  }

  testWidgets('每一页：能点的都够大、都有读屏的字', (t) async {
    setScreen(t, normal);
    final handle = t.ensureSemantics();
    final host = (await t.runAsync(FakeNative().host))!;
    for (final b in Brightness.values) {
      for (final p in [...kPages.map((p) => p.path), 'shell']) {
        await t.pumpWidget(
          frame(
            host,
            (c) => KeyedSubtree(key: ValueKey('$b$p'), child: p == 'shell' ? const Shell() : buildPage(c, p)),
            brightness: b,
          ),
        );
        await t.pump(const Duration(milliseconds: 100));
        await expectLater(t, meetsGuideline(iOSTapTargetGuideline), reason: p);
        await expectLater(t, meetsGuideline(labeledTapTargetGuideline), reason: p);
      }
    }
    await t.pumpWidget(const SizedBox());
    handle.dispose();
  });

  testWidgets('每一页都有大标题，读屏能按标题跳', (t) async {
    setScreen(t, normal);
    final host = (await t.runAsync(FakeNative().host))!;
    for (final p in kPages) {
      await t.pumpWidget(
        frame(host, (c) => KeyedSubtree(key: ValueKey(p.path), child: buildPage(c, p.path))),
      );
      await t.pump(const Duration(milliseconds: 100));
      final title = t.widget<PnPage>(find.byType(PnPage)).title;
      expect(title, p.title, reason: p.path);
      expect(t.getSemantics(find.text(title).first), isSemantics(isHeader: true), reason: p.path);
    }
    await t.pumpWidget(const SizedBox());
  });
}
