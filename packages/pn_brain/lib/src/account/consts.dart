/// account 模块的名字、时限、门限。改数字只改这里，每个都写了出处。
library;

/* ================= 存在哪 ================= */

/// 丢了也能从云端再问一遍的：名下的背夹、放开申请，还有没报上去的登记。令牌和私钥不在这里。
const String kAccountFile = 'account.json';

/// 密钥库里的三项，分开放是因为各自的寿命不一样：
/// - key 是本机签发的私钥，写一次就不再动，免得跟着别的一起被写坏；
/// - me 是这部手机的编号、选了哪种账号、现在绑着哪台，一直留着；
/// - login 是登录令牌，退出登录就删。
const String kVaultKey = 'pn.account.key';
const String kVaultMe = 'pn.account.me';
const String kVaultLogin = 'pn.account.login';

/// 本机签发时，背夹「设备与账号」里显示的账号名（任务书定的）。
const String kLocalName = '本机';

/* ================= 网络 ================= */

/// 连上服务器最多等多久。待样机定。
const Duration kDialLimit = Duration(seconds: 10);

/// 一次请求多久没动静就算没回应。和 protocol/events.json 里 bind.token 的时限一样。
const Duration kCallLimit = Duration(seconds: 15);

/// 下载时多久没来新的字节就算断了。地铁里换基站常有十来秒的空档，留宽一点。待样机定。
const Duration kDownloadIdle = Duration(seconds: 20);

/// 应答最大收多少字节。最大的是 7 天的云端埋点（接口.md 第 6 节），几百 KB。
const int kReplyMax = 2 * 1024 * 1024;

/// 一次下载最大多少字节。升级包最大的一块是 4.5 MB（firmware/p4/partitions.csv），留一倍。
const int kDownloadMax = 9 * 1024 * 1024;

/// 下载地址最多跳转几次。
const int kRedirects = 3;

/// 云端地址最长多少个字。
const int kServerMax = 256;

/* ================= 登录 ================= */

/// 登录超过这么久，注销前要重新登录一次（接口.md 第 2 节）。
const int kFreshMinutes = 10;

/// 登录时报的手机名、App 版本最长多少字节，心跳里的固件版本也是 24（cloud/lib/src 的 auth.dart、bind.dart）。
const int kModelMax = 64;
const int kVerMax = 24;

/// 令牌、账号编号最长收多少。服务器现在给的是 42 和 17 个字符。
const int kTokenMax = 1024;
const int kAccountIdMax = 64;

/// 「138****6688」这一类账号名最长多少字节。
const int kWhoMax = 32;

/// 服务器给的一句话最长留多少字节，再长手机上放不下。
const int kSayMax = 180;

/// 服务器让我们等的时间最多信到一天，单位秒。它最长的限制就是按天算的（cloud/lib/src/auth.dart）。
const int kWaitMax = 24 * 3600;

/* ================= 对账 ================= */

/// 启动以后隔这么久再问云端：让别的模块先起来，也等手机的网络缓过来。
const Duration kAskAfterStart = Duration(seconds: 3);

/// 没网的时候隔这么久看一眼网回来没有。只问手机系统，不发请求。待样机定。
const Duration kNetLook = Duration(seconds: 30);

/// 横幅停多久。和 files、ota 一样。
const Duration kBannerStay = Duration(seconds: 8);

/// 回到前台时，离上次问云端不到这么久就不再问。待样机定。
const Duration kAskEvery = Duration(minutes: 10);

/// 没报上去的隔多久再报一次。连上背夹、回到前台、登录以后也会报。
const Duration kOwedEvery = Duration(minutes: 30);

/// 没报上去的最多留几份，防止坏数据越攒越多。一部手机一年也换不了几次。
const int kOwedKeep = 16;

/// 名下的背夹最多列几台。
const int kDevicesMax = 20;

/// 放开申请的说明最长多少字节，一次最多跟几张（cloud/lib/src/tickets.dart：600 字节，一天 3 张）。
const int kNoteMax = 600;
const int kTicketsMax = 3;
