/// protocol/events.json 里还没有的埋点名，集中放这里。补进那张表以后换成 TraceName 的常量。
library;

/// 给「公司」「家」搜地点。a = 用了多少毫秒。
const String kTracePlace = 'prefs.place';

/// 导出全部数据。a = 用了多少毫秒，b = 几个文件，c = 多少 KB。清空不记：清完还留一条日志，就不叫清空了。
const String kTraceExport = 'prefs.export';
