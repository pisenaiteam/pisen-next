/// 听记用到的时长、门限、条数。后面写出处；写「待样机定」的是还没有实机数据、先用着的。
library;

import 'package:pn_protocol/pn_protocol.dart';

/// 打开 App 时同时读几条记录。苹果手机上一个 App 最多同时开 256 个文件，几百条一起读会有一半读不出来
/// （在电脑上把上限设成 256，600 条只读出 248 条）。
const int kLoadAtOnce = 16;

/* ---------------- 对账和取声音 ---------------- */

/// rec_list 一页最多 10 条（docs/02a）。翻到背夹能存的上限就停，防止对方翻页出错时没完没了。
const int kListLimit = 10;
const int kListPages = Lim.recMax ~/ kListLimit + 1;

/// 隔多久把背夹上的记录从头到尾对一遍。平时只看最近的：删除、改名背夹会推 rec_evt，断线也会补。待样机定。
const Duration kFullListEvery = Duration(hours: 24);

/// rec_get 最多翻几页。一场最多 240 段、500 个标记（调研 03 §3.5），每页 60 段、40 个标记，13 页够了。
const int kGetPages = 16;

/// 一段最长、最大能有多少。正常 60 秒、约 180 KB（docs/01 D10）；超过这些就是乱写的，不按它去取。
const int kSegMaxMs = 10 * 60 * 1000;
const int kSegMaxBytes = 4 * 1024 * 1024;

/// 一场最多几段、多长。协议上限 4 小时 240 段，「继续录」和断电恢复会多出几段短的；512 和背夹的段表一样大。
/// 超过的不认，免得拿错的数字去占内存。
const int kSegsMax = 512;
const int kRecMaxMs = 2 * Lim.recLimitMs;

/// 一场最多记几个标记。原型和报告写的上限是 200 个（docs/03 P11），留一倍多的余量。
const int kMarksMax = 500;

/// 闪记、对话两边各存一份，时间差在这以内才可能是同一条。待样机定。
const Duration kTwinGap = Duration(minutes: 2);

/// 同一段传过来对不上时，当场最多取几次。待样机定。
const int kFetchTries = 3;

/// 没办成隔多久再试。出处 docs/08 第 7 节。三次都不行就停下，等连上背夹、回到前台、换了配置，或用户点「再试」。
const List<Duration> kBackoff = [Duration(minutes: 1), Duration(minutes: 5), Duration(minutes: 30)];

/// 没网、没连 Wi-Fi 时隔多久看一眼。手机能力里没有「网络变了」的通知，只能问。待样机定。
const Duration kNetPoll = Duration(seconds: 30);

/// 删除记录留多久：编号、时间、谁删的、删了哪边，不含标题和内容（调研 03 §3.13）。
const Duration kGoneKeep = Duration(days: 180);

/// 刚删的这么久以内又被背夹提到，是路上的旧消息，不当成「找回来了」。待样机定。
const Duration kGoneEcho = Duration(seconds: 30);

/// 回到前台也算一次「再试」的机会，但隔这么久才算一次，来回切 App 不会反复去试。待样机定。
const Duration kChanceGap = Duration(minutes: 5);

/* ---------------- 转文字 ---------------- */

/// 同时最多识别几段。再多容易撞上对方的频率限制，待样机定。
const int kSttParallel = 2;

/// 一段 60 秒的声音转出来的字不会比这多；多出来的是对方乱给的。正常说话每分钟 250 到 300 字。
const int kSegMaxChars = 2000;

/// 全文最多几句。4 小时每 2 秒一句是 7200 句；再多就超过背夹的 999 页了。
const int kLinesMax = 7500;

/// 一句在协议里最多多少字节（utt.text），一页最多几句。
const int kUttBytes = Lim.bodyMax;
const int kPageLines = 12;

/// 一页的内容最多多少字节。控制消息上限 8192，留出外壳和转义的余量。
const int kPageBytes = 6800;

/// 前一段说到段尾、后一段从段首就开口，中间空得比这少，就当一句话被分段切断了。待样机定。
const int kCutMs = 400;

/// 前一段最后一句没有句号时，中间空多久以内还算同一句。待样机定。
const int kPauseMs = 1500;

/// 协议里最多给 8 个说话人起名字（minutes_put.spks）。
const int kSpeakersMax = 8;

/// 从日程标题里最多取几个热词。
const int kEventWords = 10;

/// 钉钉听记开头多久问一次好了没有（越等越久，见 pipe.dart），等多久算没成。官方没写要多久，待实测。
const Duration kDingPoll = Duration(seconds: 20);
const Duration kDingWait = Duration(hours: 2);

/* ---------------- 总结 ---------------- */

/// 三句话、五条待办（minutes_put）。
const int kSumLines = 3;
const int kSumTodos = 5;

/// 会后待办的编号协议里只有一个字节。一场重新整理五十次才用得完，到头就不再加新的。
const int kTaskIdxMax = 255;

/// 一次给大模型多少字。一小时的会约 15000 字；各家上下文不一样，自己填地址的可能更小，按 6000 字切。待实测。
const int kChunkChars = 6000;

/// 标记前后各多少毫秒当重点：标记附近 30 秒（调研 03 §3.5）。
const int kFocusMs = 15000;

/// 全文比这还短就不用大模型，原话就是要点。
const int kTinyChars = 30;

/// 写出来的话里，至少要有这么多相邻两字能在依据的原话里找到，不然当成编的。没有实测数据，待样机定。
const double kGroundMin = 0.1;

/// 会上说的时间最远算到多久以后。再远多半是听错、算错。
const Duration kDueMax = Duration(days: 366);

/// 大模型起的标题最多几个字；人名最多多少字节（mtodo.who、spk.name）。
const int kTitleChars = 20;
const int kNameBytes = 48;

/// 回答最多多少个词元：三句话加五条待办约 600，留一倍余量。
const int kSumTokens = 1200;

/// 等大模型多久。一次要读几千字、写几百字。待实测。
const Duration kSumTimeout = Duration(seconds: 60);

/* ---------------- 告诉背夹、提醒用户 ---------------- */

/// 进度每多少个百分点告诉背夹一次（docs/08 第 7 节）。
const int kPctStep = 10;

/// 停了以后这么久还没好，用户多半已经走开，好了要另外提醒（docs/03 G08、C12）。
const Duration kSlow = Duration(seconds: 8);

/// 录完超过这么久才整理好的不再弹卡：多半是补传的旧录音。待样机定。
const Duration kCardFresh = Duration(hours: 12);

/* ---------------- 正在录 ---------------- */

/// 字幕最多多久发一次（docs/02 第 14 节）。
const Duration kCaptionGap = Duration(milliseconds: 400);

/// 字幕最多几个字。录音页放一两行，待样机定。
const int kCaptionChars = 40;

/// 一路字幕听这么久就换一路：识别服务每次都给「从头到现在」的全文，开一下午会越给越长。待实测。
const Duration kCaptionTurn = Duration(minutes: 5);

/// 字幕连着断几次就不再试。
const int kCaptionTries = 3;

/// 停了以后背夹留 5 秒给「继续录」（docs/07 第 7 节），多等 3 秒路上的时间。
const Duration kUndoStop = Duration(seconds: 8);

/// 音量条的 0 对应多少分贝。0 dB 是满幅；安静房间约 -60 dB，待样机定。
const int kLevelFloorDb = -60;

/* ---------------- 播放 ---------------- */

/// 一次拼多长的声音给手机放。太短换段时会顿，太长占内存：10 分钟约 1.8 MB。待样机定。
const int kChunkMs = 10 * 60 * 1000;

/// 离结尾这么近就算放完了。
const Duration kPlayEnd = Duration(milliseconds: 60);

/// 这么久没有新的位置，就是被别的声音打断了。App 每 200 毫秒报一次。刚开始放时系统要准备，多等一会儿。
const Duration kPlayQuiet = Duration(seconds: 3);
const Duration kPlayWarm = Duration(seconds: 10);

/// 手机报的位置最多比实际过去的时间快这么多；再快的是上一截没来得及撤掉的。
const Duration kPlaySlack = Duration(milliseconds: 1500);

/// 声音还在背夹上时，点了播放最多等多久。取一段约 5 秒（调研 02 §2.9 的目标值）。
const Duration kPlayWait = Duration(seconds: 60);

/* ---------------- 别的模块存进来的 ---------------- */

/// 正文最多几个字、事实最多几行。手机上打字的长对话也就几千字，再多是哪里出错了。
const int kBodyChars = 20000;
const int kFactsMax = 20;

/* ---------------- 清理 ---------------- */

/// 隔多久看一次有没有到期的原声。
const Duration kCleanEvery = Duration(hours: 6);
