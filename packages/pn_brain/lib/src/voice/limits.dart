/// 说话这一块的时长、门限、条数和出处。写着「待样机定」的，上板后按实测改。
library;

/* ---------- 收音 ---------- */

/// 边说边出的字最多多久发一次给背夹。docs/02 §14 的字幕也是 400 ms，再快屏上只是闪。
const kPartialEvery = Duration(milliseconds: 400);

/// 从按下到松手短于这个就当没说（docs/07 §6）。背夹自己会拦，这里再挡一次旧固件。
const kMinTalkMs = 1200;

/// 声音流关了却没等到 ai_end，再等多久：它丢了隔 3 秒会重发（docs/02 §3）。
const kEndWait = Duration(seconds: 4);

/// ai_end 到了声音流却不关，最多再等多久。协议包自己 400 ms 没新包就会关，这里只兜底。
const kTailWait = Duration(seconds: 2);

/// 从开始说到收完最多等多久（docs/05 的 ptt.recv 超时）：按住最长 60 秒，留 10 秒给重发。
const kListenMax = Duration(seconds: 70);

/// 丢包超过这个比例就不办。缺了字的命令比没听清更危险：「不要叫车」丢掉头两个字意思就反了。待样机定。
const kLostPct = 30;

/// 没人说话时 Opus 的包很小。几乎每包都不超过这么多字节，就当没听到人声。
/// 只用来选说法、挡「把热词当成结果」，不用来决定听不听。待样机定。
const kQuietBytes = 40;

/* ---------- 从松手算起，什么时候必须说什么 ---------- */

/// 还没结果，先说一声「还在想」（调研 01 §9.4）。
const kStillThinking = Duration(seconds: 8);

/// 还没听懂就不等了（调研 01 §9.4）。
const kGiveUp = Duration(seconds: 15);

/// 剩下的时间少于这个，就不再问第二次大模型：回答还没想出来就到点了。
const kRetryLeast = Duration(seconds: 2);

/// 说完以后，边说边识别的那一路最多等这么久收尾（平常不到 1 秒）。还没好就整段识别一次，时间还够。待样机定。
const kLiveTail = Duration(seconds: 4);

/// 连着说两句时，后一句最多等前一句办这么久再动手。待样机定。
const kWaitBefore = Duration(seconds: 5);

/// 听懂了、事情还没办完，先告诉背夹「还在办」。背夹 20 秒等不到会说「网络有点慢」（docs/07 §6），留 2 秒给蓝牙。
const kMustReply = Duration(seconds: 18);

/// 再久就不等了：办事的模块自己都有超时，到这里还没回说明它出了问题。和 act 模块的 kQuietMax 一样。
const kActMax = Duration(seconds: 60);

/* ---------- 撤销、确认、补发 ---------- */

/// 能撤多久（docs/07 §6）。
const kUndoFor = Duration(seconds: 10);

/// 背夹在第 9.9 秒按下撤销，推送可能晚几秒才到（重发间隔 3 秒），这段时间照样算数。
const kUndoGrace = Duration(seconds: 5);

/// 「确认叫车」这类按钮多久作废。价格和会议都会变，隔久了再按，办的就不是当时那件事了。待样机定。
const kConfirmFor = Duration(minutes: 5);

/// 断线没送到的结果，多久以内连上还补发。再晚人早走开了，只留在对话里。待样机定。
const kLateReply = Duration(minutes: 2);

/// App 被系统杀掉时正在办的事，多久以内重启还接着办。再晚就不替用户做主了。待样机定。
const kResumeFor = Duration(seconds: 60);

/// App 重启后隔多久再接着办没办完的：先等别的模块都读完自己的存盘。
const kPickUpAfter = Duration(seconds: 1);

/// 没连手机时说的话，连上后才办。晚了不到这么久的，就按现在说的算：两边的钟本来就会差一点。
const kSaidLate = Duration(minutes: 1);

/// 比这还早的，多半是背夹的钟不准，不信它。待样机定。
const kSaidOld = Duration(days: 3);

/* ---------- 条数和长度 ---------- */

/// 手机上留多少条对话（TalkApi.entries 写明的）。
const kKeepEntries = 200;

/// 没办成的话留着声音，好「再办一次」。最多留这么多条，60 秒一条约 180 KB。
const kKeepAudio = 20;

/// talk_put 一次最多 8 行（docs/02a）。
const kTalkBatch = 8;

/// 比 ai_begin 先到的 ai_end 先记着，最多记几条。别的模块管的那几种说话也会推 ai_end，这里分不出来，会占地方。
const kEarlyEnds = 8;

/// 一句话最多留多少字节。60 秒最多说三百来字，再长是识别服务出了错。
const kHeardMax = 2000;

/// 打字问最多多少字。再长多半是贴错了。
const kAskMax = 500;

/// 一句话里最多办几件事。再多多半是听错了。
const kMaxIntents = 4;

/// 给大模型看最近几场日程。多了又慢又容易挑错。
const kPromptEvents = 8;

/// 朗读最多多少字，约 30 秒。再长没人站着听完，屏上有全文。
const kSpeakMax = 120;

/// 「改到五点」「那明天呢」没说是哪条、哪件：多久以内说过的算「刚才」。待样机定。
const kJustNow = Duration(minutes: 10);

/// 叫车时说的出发时间离现在超过这个，就不是「现在叫车」：滴滴没有预约参数（调研 01 §9.1 第 16 条）。待样机定。
const kRideNow = Duration(minutes: 20);
