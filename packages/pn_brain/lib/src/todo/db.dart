/// 待办主库存在哪。
library;

import '../ids.dart';
import '../kernel.dart';
import 'book.dart';
import 'kept.dart';

final class TodoDb extends Kept<TodoBook> {
  /// 到期的在每次存盘时顺手清掉：没有改动就不会越攒越多，不用另外定时。
  TodoDb(Kernel k, {super.blank})
    : super(
        k.store,
        'todo.json',
        const TodoBook(),
        read: TodoBook.fromJson,
        show: (b) => b.toJson(),
        tidy: (b) => b.purged(toSec(k.now())) ?? b,
      ) {
    onBroken = () => tellBroken(k, 'todo', '待办打不开了', '绑着背夹的话，连上以后会从背夹上补回来。', route: '/records/todos');
  }

  TodoBook get book => value;
}
