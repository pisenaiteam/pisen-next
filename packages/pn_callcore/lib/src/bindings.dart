/// src/pn_callcore.h 的对照，改了头文件这里要跟着改。动态库由 hook/build.dart 编出来。
library;

import 'dart:ffi';

import 'package:ffi/ffi.dart';

typedef _Free = Void Function(Pointer<Void>);

@Native<Pointer<Void> Function(Pointer<Utf8>, Int64, Pointer<Utf8>)>(symbol: 'pn_book_new')
external Pointer<Void> bookNew(Pointer<Utf8> json, int nowS, Pointer<Utf8> err);

@Native<_Free>(symbol: 'pn_book_free')
external void bookFree(Pointer<Void> book);

@Native<Pointer<Utf8> Function(Pointer<Void>, Pointer<Utf8>, Int64)>(symbol: 'pn_book_op')
external Pointer<Utf8> bookOp(Pointer<Void> book, Pointer<Utf8> op, int nowS);

@Native<Pointer<Utf8> Function(Pointer<Void>)>(symbol: 'pn_book_json')
external Pointer<Utf8> bookJson(Pointer<Void> book);

@Native<Int32 Function(Pointer<Void>)>(symbol: 'pn_book_dropped')
external int bookDropped(Pointer<Void> book);

@Native<Pointer<Utf8> Function()>(symbol: 'pn_personas')
external Pointer<Utf8> personas();

@Native<Pointer<Void> Function(Pointer<Void>, Pointer<Utf8>, Int64, Pointer<Utf8>)>(symbol: 'pn_call_new')
external Pointer<Void> callNew(Pointer<Void> book, Pointer<Utf8> start, int nowMs, Pointer<Utf8> err);

@Native<_Free>(symbol: 'pn_call_free')
external void callFree(Pointer<Void> call);

@Native<Pointer<Utf8> Function(Pointer<Void>, Pointer<Utf8>, Int64)>(symbol: 'pn_call_feed')
external Pointer<Utf8> callFeed(Pointer<Void> call, Pointer<Utf8> ev, int nowMs);

@Native<Pointer<Utf8> Function(Pointer<Void>)>(symbol: 'pn_call_next')
external Pointer<Utf8> callNext(Pointer<Void> call);

@Native<Int64 Function(Pointer<Void>)>(symbol: 'pn_call_deadline')
external int callDeadline(Pointer<Void> call);

@Native<_Free>(symbol: 'pn_free')
external void free(Pointer<Void> p);

/// 忘了 dispose 也不漏：对象被回收时由虚拟机调 C 的释放函数。
final NativeFinalizer bookFinalizer = NativeFinalizer(Native.addressOf<NativeFunction<_Free>>(bookFree));
final NativeFinalizer callFinalizer = NativeFinalizer(Native.addressOf<NativeFunction<_Free>>(callFree));
