/// 名片存在哪。
library;

import '../kernel.dart';
import '../todo/kept.dart';
import 'book.dart';

final class BadgeDb extends Kept<BadgeBook> {
  BadgeDb(Kernel k, {super.blank})
    : super(k.store, 'badge.json', const BadgeBook(), read: BadgeBook.fromJson, show: (b) => b.toJson()) {
    onBroken = () =>
        tellBroken(k, 'badge', '名片打不开了', '网页开着的，登录以后会从云端补回来；没开的，要重新填一次。收到的名片能补回最近 30 天的。', route: '/card');
  }
}
