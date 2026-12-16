/// protocol/events.json 里还没有的埋点名，集中放这里。补进那张表以后换成 TraceName 的常量。
/// 三条都不带手机号、令牌，没成时 s 只放错误码。
library;

/// 用验证码登录。a = 用了多少毫秒。
const String kTraceLogin = 'acct.login';

/// 换新的登录令牌。s 是 need_login = 这次登录作废了，用户得重新登录。
const String kTraceToken = 'acct.token';

/// 连上背夹后跟云端对账，或者云端给了话。s = 云端记着的状态。
const String kTraceBeat = 'acct.beat';
