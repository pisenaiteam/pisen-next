import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import 'cards.dart';
import 'tokens.dart';

/// 开关。单独用时点击区是 44 高；放在列表里用 [PnSwitchRow]，整行都能点。
class PnSwitch extends StatelessWidget {
  const PnSwitch({super.key, required this.value, required this.onChanged, this.label});
  final bool value;
  final ValueChanged<bool>? onChanged;
  final String? label;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    final ms = context.still ? Duration.zero : PnMotion.toggle;
    return Semantics(
      toggled: value,
      enabled: onChanged != null,
      label: label,
      onTap: onChanged == null ? null : () => onChanged!(!value),
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        excludeFromSemantics: true,
        onTap: onChanged == null
            ? null
            : () {
                HapticFeedback.selectionClick();
                onChanged!(!value);
              },
        child: SizedBox(
          width: 44,
          height: 44,
          child: Center(
            child: Opacity(
              opacity: onChanged == null ? .4 : 1,
              child: AnimatedContainer(
                duration: ms,
                width: 44,
                height: 26,
                padding: const EdgeInsets.all(2),
                alignment: value ? Alignment.centerRight : Alignment.centerLeft,
                decoration: BoxDecoration(
                  color: value ? c.switchOn : c.weak.withValues(alpha: .45),
                  borderRadius: BorderRadius.circular(PnRadius.pill),
                ),
                child: const DecoratedBox(
                  decoration: BoxDecoration(
                    color: Color(0xFFFFFFFF),
                    shape: BoxShape.circle,
                    boxShadow: [BoxShadow(color: Color(0x33000000), blurRadius: 3, offset: Offset(0, 1))],
                  ),
                  child: SizedBox.square(dimension: 22),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class PnSwitchRow extends StatelessWidget {
  const PnSwitchRow(this.title, {super.key, this.sub, required this.value, required this.onChanged});
  final String title;
  final String? sub;
  final bool value;
  final ValueChanged<bool>? onChanged;

  @override
  Widget build(BuildContext context) => MergeSemantics(
    child: GestureDetector(
      behavior: HitTestBehavior.opaque,
      excludeFromSemantics: true,
      onTap: onChanged == null ? null : () => onChanged!(!value),
      child: PnRow(
        title,
        sub: sub,
        trailing: PnSwitch(value: value, onChanged: onChanged),
      ),
    ),
  );
}

/// 滑条：亮度、音量。拖动时 [onChanged] 连续给值，松手给 [onDone]（这时才发给背夹）。
class PnSlider extends StatelessWidget {
  const PnSlider({
    super.key,
    required this.label,
    required this.value,
    required this.onChanged,
    this.onDone,
    this.min = 0,
    this.max = 100,
    this.divisions,
    this.text,
  });
  final String label;
  final double value;
  final ValueChanged<double>? onChanged;
  final ValueChanged<double>? onDone;
  final double min;
  final double max;
  final int? divisions;

  /// 显示的值，默认取整加「%」。
  final String Function(double v)? text;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    final show = text ?? (v) => '${v.round()}%';
    return Padding(
      padding: const EdgeInsets.fromLTRB(16, 12, 16, 6),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          ExcludeSemantics(
            child: Row(
              children: [
                Expanded(
                  child: Text(label, style: PnText.row.copyWith(color: c.ink)),
                ),
                Text(show(value), style: PnText.status.copyWith(color: c.sub)),
              ],
            ),
          ),
          SliderTheme(
            data: SliderThemeData(
              trackHeight: 4,
              activeTrackColor: c.ink,
              inactiveTrackColor: c.line,
              disabledActiveTrackColor: c.weak,
              disabledInactiveTrackColor: c.line,
              thumbColor: c.ink,
              disabledThumbColor: c.weak,
              overlayColor: c.ink.withValues(alpha: .08),
              overlayShape: const RoundSliderOverlayShape(overlayRadius: 20),
              thumbShape: const RoundSliderThumbShape(enabledThumbRadius: 10),
              tickMarkShape: SliderTickMarkShape.noTickMark,
              trackShape: const _FullTrack(),
              showValueIndicator: ShowValueIndicator.never,
            ),
            // 读屏：念「亮度，60%」，上下划就能调。
            child: MergeSemantics(
              child: Semantics(
                label: label,
                child: Material(
                  type: MaterialType.transparency,
                  child: Slider(
                    value: value.clamp(min, max),
                    min: min,
                    max: max,
                    divisions: divisions,
                    semanticFormatterCallback: show,
                    onChanged: onChanged,
                    onChangeEnd: onDone,
                  ),
                ),
              ),
            ),
          ),
        ],
      ),
    );
  }
}

/// 轨道左右不留白，和上面的文字对齐。
class _FullTrack extends RoundedRectSliderTrackShape {
  const _FullTrack();
  @override
  Rect getPreferredRect({
    required RenderBox parentBox,
    Offset offset = Offset.zero,
    required SliderThemeData sliderTheme,
    bool isEnabled = false,
    bool isDiscrete = false,
  }) {
    final h = sliderTheme.trackHeight ?? 4;
    return Rect.fromLTWH(
      offset.dx + 10,
      offset.dy + (parentBox.size.height - h) / 2,
      parentBox.size.width - 20,
      h,
    );
  }
}

/// 一行输入框，放在 [PnList] 里。[secret] 用来粘 key：默认打点，点右边的字看明文。
class PnField extends StatefulWidget {
  const PnField({
    super.key,
    required this.label,
    this.controller,
    this.hint,
    this.secret = false,
    this.keyboard,
    this.onChanged,
    this.onSubmitted,
    this.autofocus = false,
  });
  final String label;
  final TextEditingController? controller;
  final String? hint;
  final bool secret;
  final TextInputType? keyboard;
  final ValueChanged<String>? onChanged;
  final ValueChanged<String>? onSubmitted;
  final bool autofocus;

  @override
  State<PnField> createState() => _PnFieldState();
}

class _PnFieldState extends State<PnField> {
  late bool _hide = widget.secret;

  @override
  Widget build(BuildContext context) {
    final c = context.pn;
    return Padding(
      padding: const EdgeInsets.fromLTRB(16, 10, 16, 8),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          ExcludeSemantics(
            child: Text(widget.label, style: PnText.small.copyWith(color: c.sub)),
          ),
          Row(
            children: [
              Expanded(
                child: Semantics(
                  label: widget.label,
                  child: Material(
                    type: MaterialType.transparency,
                    child: TextField(
                      controller: widget.controller,
                      obscureText: _hide,
                      autofocus: widget.autofocus,
                      keyboardType: widget.keyboard,
                      onChanged: widget.onChanged,
                      onSubmitted: widget.onSubmitted,
                      // 密钥不让输入法记，也不做联想。
                      autocorrect: !widget.secret,
                      enableSuggestions: !widget.secret,
                      style: PnText.row.copyWith(color: c.ink),
                      decoration: InputDecoration(
                        isDense: true,
                        border: InputBorder.none,
                        hintText: widget.hint,
                        hintStyle: PnText.row.copyWith(color: c.weak),
                        contentPadding: const EdgeInsets.symmetric(vertical: 8),
                      ),
                    ),
                  ),
                ),
              ),
              if (widget.secret)
                Semantics(
                  button: true,
                  child: GestureDetector(
                    behavior: HitTestBehavior.opaque,
                    onTap: () => setState(() => _hide = !_hide),
                    child: Container(
                      constraints: const BoxConstraints(minWidth: 44, minHeight: 44),
                      alignment: Alignment.centerRight,
                      child: Text(_hide ? '显示' : '隐藏', style: PnText.status.copyWith(color: c.blue)),
                    ),
                  ),
                ),
            ],
          ),
        ],
      ),
    );
  }
}
