/// protocol/events.json 里还没有的埋点名，集中放这里。补进那张表以后换成 TraceName 的常量。
library;

/// 名片网页：看现在什么样、更新、关掉、换链接。a = 用了多少毫秒。
const String kTraceWeb = 'badge.web';

/// 去云端看有没有新的回递，没看成。看成了不记：亮着名片时几秒一次，没有用处。
const String kTracePeers = 'badge.peers';
