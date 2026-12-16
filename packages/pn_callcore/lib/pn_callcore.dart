/// 电话助理的对话规则：谁打来的、怎么开口、常备指令、反诈、承诺边界、打字代说、请本人接、挂断后的要点和待办。
///
/// 规则是 C 写的（src/），App 和云端用同一份。这里不联网、不放音、不碰电话：要做的事从 [CallSession.out] 出来，
/// 宿主做完再喂回去。配置（设置、常备指令、人设、名单、热词）在 [CallBook] 里。
library;

export 'src/book.dart' show BookEdit, CallBook, CallBookStore;
export 'src/book_data.dart';
export 'src/native.dart' show CoreError;
export 'src/out.dart';
export 'src/session.dart' show CallSession, CallStart, OwnerState;
