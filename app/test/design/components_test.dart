import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:pisen_next/debug/gallery.dart';
import 'package:pisen_next/design/design.dart';
import 'package:pisen_next/design/icons.dart' show buildIconPath;

import '../support/app_frame.dart';

void main() {
  Widget page(List<Widget> children, {double scale = 1, Brightness b = Brightness.light}) => frame(
    null,
    (_) => PnPage(title: '测试', children: children),
    scale: scale,
    brightness: b,
  );

  test('每个图标都画得出来，而且不出 24 格的框', () {
    for (final i in PnIcons.values) {
      final box = buildIconPath(i).getBounds();
      expect(box.isEmpty && box.width == 0 && box.height == 0, isFalse, reason: i.name);
      expect(
        const Rect.fromLTRB(0, 0, 24, 24).expandToInclude(box),
        const Rect.fromLTRB(0, 0, 24, 24),
        reason: i.name,
      );
    }
  });

  group('按钮', () {
    testWidgets('点得动；忙的时候、没给动作时点不动，读屏也知道', (t) async {
      var n = 0;
      await t.pumpWidget(
        page([
          PnButton.primary('绑定', onTap: () => n++),
          PnButton('等一下', onTap: () => n++, busy: true),
          const PnButton('还不能点', onTap: null),
        ]),
      );
      await t.tap(find.text('绑定'));
      await t.tap(find.text('等一下'));
      await t.tap(find.text('还不能点'));
      expect(n, 1);
      expect(
        t.getSemantics(find.text('绑定')),
        isSemantics(label: '绑定', isButton: true, isEnabled: true, hasTapAction: true),
      );
      expect(
        t.getSemantics(find.text('等一下')),
        isSemantics(isButton: true, isEnabled: false, hasTapAction: false),
      );
      await t.pumpWidget(const SizedBox());
    });

    testWidgets('键盘能选中并触发（macOS）', (t) async {
      var n = 0;
      await t.pumpWidget(page([PnButton('确定', onTap: () => n++)]));
      await t.sendKeyEvent(LogicalKeyboardKey.tab);
      await t.pump();
      await t.sendKeyEvent(LogicalKeyboardKey.enter);
      expect(n, 1);
    });
  });

  group('开关和滑条', () {
    testWidgets('整行都能点；读屏念成一个开关', (t) async {
      var on = false;
      await t.pumpWidget(
        page([
          StatefulBuilder(
            builder: (_, set) => PnList(
              children: [PnSwitchRow('勿扰', sub: '只留来电', value: on, onChanged: (v) => set(() => on = v))],
            ),
          ),
        ]),
      );
      await t.tap(find.text('勿扰'));
      await t.pumpAndSettle();
      expect(on, isTrue);
      final s = t.getSemantics(find.text('勿扰'));
      expect(s, isSemantics(label: '勿扰\n只留来电', hasToggledState: true, isToggled: true, hasTapAction: true));
      await t.tap(find.byType(PnSwitch));
      await t.pumpAndSettle();
      expect(on, isFalse);
    });

    testWidgets('滑条：拖动连续给值，松手才给最后的值', (t) async {
      var v = 50.0;
      final moves = <double>[], done = <double>[];
      await t.pumpWidget(
        page([
          StatefulBuilder(
            builder: (_, set) => PnList(
              children: [
                PnSlider(
                  label: '亮度',
                  value: v,
                  onChanged: (x) {
                    moves.add(x);
                    set(() => v = x);
                  },
                  onDone: done.add,
                ),
              ],
            ),
          ),
        ]),
      );
      final g = await t.startGesture(t.getCenter(find.byType(Slider)));
      await g.moveBy(const Offset(60, 0));
      await g.moveBy(const Offset(40, 0));
      await t.pump();
      expect(moves.length, greaterThan(1));
      expect(done, isEmpty);
      await g.up();
      await t.pump();
      expect(done, [v]);
      expect(find.text('${v.round()}%'), findsOneWidget);
      expect(
        t.getSemantics(find.byType(Slider)),
        isSemantics(
          label: '亮度',
          isSlider: true,
          value: '${v.round()}%',
          hasIncreaseAction: true,
          hasDecreaseAction: true,
        ),
      );
    });

    testWidgets('填 key 的框：默认不显示明文，输入法不记', (t) async {
      final c = TextEditingController(text: 'sk-abc');
      addTearDown(c.dispose);
      await t.pumpWidget(
        page([
          PnList(
            children: [PnField(label: 'API Key', controller: c, secret: true)],
          ),
        ]),
      );
      TextField field() => t.widget(find.byType(TextField));
      expect((field().obscureText, field().enableSuggestions, field().autocorrect), (true, false, false));
      await t.tap(find.text('显示'));
      await t.pump();
      expect(field().obscureText, isFalse);
      expect(find.text('隐藏'), findsOneWidget);
    });
  });

  group('步骤', () {
    const steps = [PnStep('安全连接'), PnStep('核对账号'), PnStep('绑到你的账号')];
    String say(WidgetTester t, String title) => t.getSemantics(find.text(title)).label;

    testWidgets('进行中、失败、做完，读屏都说得清', (t) async {
      await t.pumpWidget(page([const PnSteps(steps: steps, current: 1)]));
      expect(say(t, '安全连接'), contains('第 1 步，已完成'));
      expect(say(t, '核对账号'), contains('第 2 步，正在进行'));
      expect(say(t, '绑到你的账号'), contains('第 3 步，还没开始'));
      await t.pumpWidget(page([const PnSteps(steps: steps, current: 1, failed: true)]));
      expect(say(t, '核对账号'), contains('没成功'));
      await t.pumpWidget(page([const PnSteps(steps: steps, current: 3)]));
      expect(say(t, '绑到你的账号'), contains('已完成'));
      expect(find.byType(PnSpinner), findsNothing);
    });

    testWidgets('不给进度就是说明清单，显示编号', (t) async {
      await t.pumpWidget(page([const PnSteps(steps: steps)]));
      expect(find.text('3'), findsOneWidget);
      expect(say(t, '核对账号'), isNot(contains('进行')));
    });
  });

  group('弹层', () {
    Future<T?> show<T>(
      WidgetTester t,
      Future<T?> Function(BuildContext c) f,
      Future<void> Function() act,
    ) async {
      late BuildContext ctx;
      await t.pumpWidget(
        page([
          Builder(
            builder: (c) {
              ctx = c;
              return const Text('底下的页');
            },
          ),
        ]),
      );
      T? r;
      var done = false;
      f(ctx).then((v) {
        r = v;
        done = true;
      }).ignore();
      await t.pumpAndSettle();
      await act();
      await t.pumpAndSettle();
      expect(done, isTrue);
      return r;
    }

    testWidgets('确认框：确认 true，取消和点空白都是 false', (t) async {
      Future<bool?> ask(Future<void> Function() act) => show(
        t,
        (c) => showPnConfirm(c, title: '删掉这条录音？', text: '背夹和手机上的都会删掉。', ok: '删除', danger: true),
        act,
      );
      expect(await ask(() => t.tap(find.text('删除'))), isTrue);
      expect(await ask(() => t.tap(find.text('取消'))), isFalse);
      expect(await ask(() => t.tapAt(const Offset(5, 5))), isFalse);
    });

    testWidgets('操作表：选了哪个给哪个，取消是 null', (t) async {
      Future<int?> ask(String label) => show(
        t,
        (c) => showPnActions(
          c,
          title: '解绑这台背夹？',
          actions: const [PnAction('解绑并清空背夹', 1, danger: true), PnAction('只在这台手机上忘掉', 2)],
        ),
        () => t.tap(find.text(label)),
      );
      expect(await ask('只在这台手机上忘掉'), 2);
      expect(await ask('取消'), isNull);
    });

    testWidgets('系统开了「减弱动态效果」：弹层不动画，骨架屏不闪', (t) async {
      t.platformDispatcher.accessibilityFeaturesTestValue = const FakeAccessibilityFeatures(
        disableAnimations: true,
      );
      addTearDown(t.platformDispatcher.clearAccessibilityFeaturesTestValue);
      await t.pumpWidget(page([const PnSkeleton()]));
      await t.pump();
      expect(t.binding.hasScheduledFrame, isFalse);
      late BuildContext ctx;
      await t.pumpWidget(
        page([
          Builder(
            builder: (c) {
              ctx = c;
              return const SizedBox();
            },
          ),
        ]),
      );
      showPnSheet<void>(ctx, title: '说明', children: const [Text('内容')]).ignore();
      await t.pump();
      await t.pump();
      expect(t.binding.hasScheduledFrame, isFalse);
      expect(find.text('内容'), findsOneWidget);
    });
  });

  testWidgets('提示条：带下一步的按钮点得到', (t) async {
    var n = 0;
    await t.pumpWidget(
      page([PnNotice('手机里有一条对不上的旧配对。', tone: Tone.bad, action: '去蓝牙设置', onAction: () => n++)]),
    );
    await t.tap(find.text('去蓝牙设置'));
    expect(n, 1);
    expect(t.getSemantics(find.byType(PnNotice)), isSemantics(isLiveRegion: true));
  });

  // 组件陈列页里什么都有，拿它当总验收。
  for (final b in Brightness.values) {
    for (final scale in [1.0, 2.0, 3.1]) {
      testWidgets('全部组件：${b.name}、字号 $scale 倍，窄屏不溢出', (t) async {
        setScreen(t, narrow);
        await t.pumpWidget(frame(null, (_) => const GalleryPage(), brightness: b, scale: scale));
        await t.pump(const Duration(milliseconds: 300));
        final list = find.byType(Scrollable).first;
        for (var i = 0; i < 40; i++) {
          await t.drag(list, const Offset(0, -500));
          await t.pump(const Duration(milliseconds: 50));
        }
        expect(t.takeException(), isNull);
        await t.pumpWidget(const SizedBox());
      });
    }
  }
}
