import 'package:flutter_test/flutter_test.dart';
import 'package:pn_callcore/pn_callcore.dart';

void main() {
  test('电话对话规则的 C 库编得出来、加载得上、叫得动', () {
    expect(CallBook.builtinPersonas, hasLength(6));
  });
}
