/// link 模块的时限、门限、条数。改数字只改这里，每个都写了出处。
library;

/* ================= 重连 ================= */

/// 连不上时隔多久再试，最后一个封顶。任务书定的：1、2、5、10、30、60 秒。
const List<Duration> kBackoff = [
  Duration(seconds: 1),
  Duration(seconds: 2),
  Duration(seconds: 5),
  Duration(seconds: 10),
  Duration(seconds: 30),
  Duration(seconds: 60),
];

/// 正在办长活（busy）时最多隔这么久就再试：断了要尽快接上。待样机定。
const Duration kBusyBackoff = Duration(seconds: 5);

/// 直连一次最多等多久。和 HostLinks.connect 的默认值一样。
const Duration kConnectLimit = Duration(seconds: 15);

/// iPhone 上交给系统一直等，App 在后台也能被叫醒（调研 02 §1.10）。一天重新挂一次，免得系统把它忘了。
const Duration kSystemWait = Duration(days: 1);

/// 这么久还没连上，界面就从「正在连接」换成「没连上」。背夹断开后先快速广播 30 秒（docs/02 §1.1），
/// 在身边的话 5 秒内能连回，留三倍余量。
const Duration kAwayAfter = Duration(seconds: 15);

/// 用户点「连接」以后最多等多久给结果：直连一次，加上核对身份。
const Duration kReconnectLimit = Duration(seconds: 25);

/// 连上以后核对身份最多多久，包括手机系统弹窗让人确认的 45 秒。
const Duration kCheckLimit = Duration(seconds: 75);

/// 这么久还没连上就扫一下：背夹清空过会换蓝牙地址，老编号永远连不上，要按设备编号把它认回来。
const Duration kFindAfter = Duration(seconds: 20);

/// 用户点了「连接」时不等那么久：直连先跑一会儿，还没成就扫。
const Duration kFindSoon = Duration(seconds: 3);

/// 认回来时每次扫多久、隔多久再扫。扫描费电，而且只有前台能扫（调研 02 §1.10）。
const Duration kFindFor = Duration(seconds: 8);
const Duration kFindEvery = Duration(minutes: 2);

/// 会话校验连着几次不对，才下结论说配对没了。一两次可能是信号不好串了。
const int kAuthStrikes = 3;

/// 背夹说重启，或者刚发过重启命令以后，多久之内的断开算「正在重启」。
const Duration kRebootSpan = Duration(seconds: 60);

/// 只有 TCP、USB 用得着的心跳；蓝牙自己会发现断线。
const Duration kTcpBeat = Duration(seconds: 20);

/// 办长活时多久问一次状态。半死的连接系统要很久才发现。待样机定。
const Duration kBusyBeat = Duration(seconds: 20);

/// 存盘的绑定没读出来（手机重启后还没解锁过）时，隔多久再读。
const Duration kLoadAgain = Duration(seconds: 3);

/* ================= 会话 ================= */

/// 这个 App 还会说的最低协议版本。背夹比它还低，就只能升级（docs/02 第 12 节）。
const int kProtoMin = 1;

/// 上次解绑办到一半 App 就没了：重启后隔这么久再接着清，等别的模块都启动好。
const Duration kAfterStart = Duration(seconds: 2);

/// onReady 里每个模块最多占多久，超了就先跑后面的。最大的一批是 300 条待办，四十来条消息，几秒钟。
const Duration kSyncLimit = Duration(seconds: 30);

/// 没有模块要的推送。protocol/events.json 里还没有这个名字，记在交接说明里了。
const String kUnheard = 'link.unheard';

/// 处理一条推送最多多久，超了当作没处理好。背夹 3 秒重发、最多 2 次（docs/02 §3），早就不等了；
/// 留这个时限是为了不把同一种推送后面的都堵死。
const Duration kPushLimit = Duration(seconds: 30);

/// 解绑完成时，每个模块清自己的东西最多多久。
const Duration kUnboundLimit = Duration(seconds: 10);

/// 陌生手机来试过的次数留多久。过了一天就没什么可提醒的了。
const Duration kStrangerKeep = Duration(hours: 24);

/// 慢操作的结果早到了、还没人来等时，最多替人留几条。
const int kOpDoneKeep = 16;

/* ================= 对时 ================= */

/// 隔多久再对一次。走时误差 100 ppm 时一天差 8.6 秒（docs/05 的 time.set）。
const Duration kClockEvery = Duration(hours: 24);

/// 多久看一眼手机的时间和时区变没变。
const Duration kClockLook = Duration(minutes: 1);

/// 手机时间和单调时钟差出这么多，就当用户改了时间。
const Duration kClockJump = Duration(seconds: 2);

/// 对时的应答超过这么久才回来，说明路上耽搁过，发过去的时间已经旧了，再对一次，最多三次。
const Duration kClockSlow = Duration(seconds: 1);
const int kClockTries = 3;

/* ================= 扫描 ================= */

/// 这么久没再听到它广播，就从列表里拿掉。背夹配对时 20–30 毫秒播一次，手机几百毫秒报一次。
const Duration kAdvKeep = Duration(seconds: 6);

/// 列表多久更新一次。更勤的话，信号一跳几行就换位置，点不准。
const Duration kScanTick = Duration(seconds: 1);

/// 系统那边的扫描自己停了（切后台、蓝牙抖一下），隔多久再开。
const Duration kScanAgain = Duration(seconds: 1);

/// 停扫描最多等多久。一般几毫秒，蓝牙刚被关掉时可能一直不回。
const Duration kScanStop = Duration(seconds: 2);

/// 扫码以后最多找多久（api.dart 里写的 30 秒）。
const Duration kFindByCode = Duration(seconds: 30);

/// 二维码最多多长。我们的码是一个短网址，更长的一定不是。
const int kQrMax = 256;

/* ================= 绑定、解绑 ================= */

/// 添加时连几次。刚扫到就连，失败多半是信号抖了一下。
const int kBindConnTries = 2;

/// 绑好以后等用户在 iPhone 上点「允许」多久（任务书定的 60 秒）。
const Duration kAncsWait = Duration(seconds: 60);

/// 测试通知从弹出到背夹显示出来，原型 2000 毫秒（phone.js）。
const Duration kTestShow = Duration(seconds: 2);

/// 背夹回了解绑证明以后，最多等它多久清完断开。原型四样东西各 650 毫秒，真机要删录音，留宽一些。待样机定。
const Duration kWipeWait = Duration(seconds: 20);

/// 换手机时，附近每台绑过的背夹都要连上问一遍，最多问几台、找多久。
const int kSwapMax = 4;
const Duration kSwapScan = Duration(seconds: 6);

/// 结束证明、解绑回执没报上去时，隔多久再报。每次连上、回到前台也会报。
const Duration kReportEvery = Duration(minutes: 30);

/// 没报上去的证明最多留几份，防止坏数据越攒越多。
const int kReportKeep = 8;

/* ================= 云端 ================= */

/// 原主人回答「是你本人吗」（cloud/docs/接口.md 第 3 节）。其余的云端请求都归 account。
String reclaimPath(String deviceId) => '/v1/devices/$deviceId/reclaim';

/* ================= Wi-Fi ================= */

/// 背夹扫一遍最多 25 秒（固件 pn_net.c 的 SCAN_MS，前面可能还要等 Wi-Fi 打开），多等 5 秒。
const Duration kWifiScan = Duration(seconds: 30);

/// 连一个 Wi-Fi 背夹最多试 25 秒（固件 pn_net.c），多等 5 秒。
const Duration kWifiJoin = Duration(seconds: 30);

/// 名字最长 32 字节、密码 8–63 位：802.11 规定的。
const int kSsidMax = 32;
const int kPskMin = 8;
const int kPskMax = 63;

/// 扫到的网络最多列几个。
const int kWifiFound = 30;

/* ================= 声音 ================= */

/// 这么久没有新的一包、也没有 ai_end，就当背夹那边断了。ai_end 最多重发到第 9 秒（docs/02 §3）。
const Duration kVoiceIdle = Duration(seconds: 10);

/// 一处最多补多少个空包（一分钟）。序号是背夹给的，不能它说丢了六万包就真补六万个。
const int kGapMax = 1000;

/* ================= 文件 ================= */

/// 背夹同时最多传两个（docs/02 §7）。
const int kFetchSlots = 2;

/// 文件从这么大开始才值得开局域网直连。开一次要两三秒，蓝牙按 40 KB/s 算（调研 02 §2.9）正好传这么多。待样机定。
const int kLanFrom = 128 * 1024;

/// 一个文件最大收多少。一场 4 小时的录音约 60 MB，再大的一定不对。
const int kFetchMax = 100 * 1024 * 1024;

/// 传到一半断线，等背夹回来多久。超过就报失败，由调用方决定什么时候再来。
const Duration kResumeWait = Duration(seconds: 60);

/// 一个文件最多断几次。每次都要重新连接，一直断说明信号根本不行。
const int kResumeMax = 8;

/// 背夹说忙（两个位子都占着）时隔多久再问、问几次。
const Duration kBusyRetry = Duration(seconds: 2);
const int kBusyTries = 5;

/// 背夹开好端口以后等我们多久（lan_open 的 ttl_s）。
const int kLanTtlS = 30;

/// 局域网连不上以后，多久之内不再试。多半是手机和背夹不在同一个 Wi-Fi，或路由器不许互访。
const Duration kLanCool = Duration(minutes: 5);

/// 没有文件在传以后，局域网留多久。留着费电，马上关又怕下一段还要重开。
const Duration kLanIdle = Duration(seconds: 20);

/* ================= 显示 ================= */

/// 录音盘剩不到这么多分钟就提醒去清理。和存储页（演示数据）同一个数，待样机定。
const int kLowMinutes = 60;
