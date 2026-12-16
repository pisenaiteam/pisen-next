// 由 protocol/gen_diag.py 从 selftest.json、events.json 生成，不要手改。说明见 docs/05-自检与埋点.md。
// ignore_for_file: constant_identifier_names

import 'messages.g.dart';

/* ==================== 归因层 ==================== */

/// 一层是谁、该找谁。
class LayerInfo {
  const LayerInfo(this.name, this.user, this.who);
  final String name;

  /// 给用户看的一句话。
  final String user;

  /// 谁去处理。
  final String who;
}

const Map<ELayer, LayerInfo> kLayers = {
  ELayer.hardware: LayerInfo('硬件', '背夹里有零件坏了', '送修。把没过的自检项一起给维修'),
  ELayer.firmware: LayerInfo('背夹程序', '背夹自己的程序没办成，重启或升级多半能好', '固件工程师'),
  ELayer.link: LayerInfo('蓝牙', '手机和背夹没连好，靠近一点再试', '用户先靠近、开关一次手机蓝牙；还不行，固件和 App 一起看'),
  ELayer.app: LayerInfo('手机 App', '手机上的 App 没办成', 'App 工程师'),
  ELayer.network: LayerInfo('网络', '网络不通或太慢', '用户检查手机网络、路由器'),
  ELayer.cloud: LayerInfo('第三方服务', '对方的服务没回应，不是背夹的事', '过一会儿再试；一直这样由 App 工程师查接口'),
  ELayer.config: LayerInfo('没配置', '还差一步设置', '用户照提示去设置里补上'),
  ELayer.user: LayerInfo('等人操作', '在等你操作', '不用处理'),
};

/* ==================== 自检 ==================== */

enum DiagBy { p4, c6, human }

/// 上下限从哪来：规格书、计算、待样机定。
enum DiagBasis { spec, calc, tbd }

/// 要背夹配合显示的画面，和固件的 pn_diag_ask_t 同序。
enum DiagAsk { plain, red, green, blue, white, black, gradient, touchGrid, keys }

class DiagDef {
  const DiagDef(this.id, this.group, this.name, {required this.by, required this.stimulus, required this.measure, this.unit = '', this.lo, this.hi, required this.basis, required this.ref, this.needs = const [], required this.absent, required this.layer, required this.why, required this.fix, this.ask, this.askText = '', required this.suites, required this.ms});
  final String id;

  /// [kDiagGroups] 的键。
  final String group;
  final String name;
  final DiagBy by;
  final String stimulus;
  final String measure;
  final String unit;

  /// null = 没有这一头的限。
  final double? lo;
  final double? hi;

  /// tbd 时界面要注明「门限还没定」，没过不等于坏了。
  final DiagBasis basis;

  /// 上下限的出处。
  final String ref;
  final List<String> needs;

  /// 怎么判「没装」。
  final String absent;
  final ELayer layer;

  /// 坏了大概率是什么、怎么排查。
  final String why;
  final String fix;
  final DiagAsk? ask;
  final String askText;
  final List<EDiagSuite> suites;
  final int ms;
}

const Map<String, String> kDiagGroups = {'chip': '主控和内存', 'fw': '固件和分区', 'power': '供电和开关机', 'store': '录音盘', 'c6': '无线芯片', 'clock': '时钟和温度', 'nfc': 'NFC 名片', 'mic': '麦克风', 'spk': '喇叭', 'io': '按键、灯、振动', 'disp': '屏和触摸', 'radio': '天线和信号', 'usb': 'USB', 'conn': '连手机和网络', 'aging': '老化'};

/// 套件：名字、说明、预算毫秒。
const Map<EDiagSuite, (String, String, int)> kDiagSuites = {
  EDiagSuite.quick: ('开机快检', '每次开机自动跑，升级后也靠它决定新版本留不留', 1500),
  EDiagSuite.full: ('整机自检', '设置里或售后点一下，有几步要人配合，2–3 分钟', 180000),
  EDiagSuite.factory: ('产线', '工装上跑，要万用表、声学工装和一台电脑', 360000),
  EDiagSuite.audio: ('声音', '录音小、没声、有杂音时', 90000),
  EDiagSuite.display: ('屏和触摸', '黑屏、花屏、点不准时', 90000),
  EDiagSuite.radio: ('无线', '连不上、距离近、传得慢时', 60000),
  EDiagSuite.storage: ('存储', '录音丢了、存不进去时', 60000),
  EDiagSuite.chain: ('连接', '零件都好、但连不上手机或没提醒时。查连接和配置，零件只看无线芯片在不在', 60000),
  EDiagSuite.aging: ('老化', '装机前插着电连续跑一遍，单项都好也要跑', 3600000),
};

/// 表的顺序就是执行顺序。
const List<DiagDef> kDiagItems = [
  DiagDef('chip.rev', 'chip', '主控版本', by: DiagBy.p4, stimulus: '读芯片信息', measure: '版本号 ×100（v3.1 = 301）', lo: 300.0, basis: DiagBasis.spec, ref: '调研 08 §3.11；深睡时单独保持引脚要 v3.0 以上', absent: '不会没装', layer: ELayer.hardware, why: '贴了 v3.0 以前的老批次主控：深睡时引脚保持不住，别的功能能用。', fix: '看 U1 丝印批次，换 v3.0 以上的；换之前固件里关掉深睡（CONFIG_PN_SLEEP_DEEP）。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 1),
  DiagDef('chip.strap', 'chip', '启动脚', by: DiagBy.p4, stimulus: '不按任何键，读 GPIO35、GPIO36', measure: '两只都为高 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.15、§6.2；P4 规 p36', absent: '不会没装', layer: ELayer.hardware, why: 'AI 键卡住，或 R504 没焊好。下次开机会停在下载模式，黑屏像死机。', fix: '先松开 AI 键再测；量 TP105 和 R504 两端，都应接近 3.25 V。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 1),
  DiagDef('chip.crash', 'chip', '上次没有死机', by: DiagBy.p4, stimulus: '读复位原因', measure: '正常 = 1；上次是程序死机或看门狗 = 0', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.3、§7.5 第 4 条；IDF esp_reset_reason', absent: '不会没装', layer: ELayer.firmware, why: '上次是程序死机或卡住被强制重启，不是零件坏。', fix: '用 crash_get 取摘要，用 file_open(src=crash) 取完整转储，对着同一版固件的 ELF 解。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.aging], ms: 1),
  DiagDef('chip.brownout', 'chip', '上次没有掉电', by: DiagBy.p4, stimulus: '读复位原因，再看有没有人按过左键', measure: '正常 = 1；欠压复位，或没人按键却是上电复位 = 0', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §1.5、§7.5 第 4 条', absent: '不会没装', layer: ELayer.hardware, why: '主电源掉过：屏满亮、大音量、Wi-Fi 同时开拉垮了 U4，或电池快没电。', fix: '看掉电前一刻的电池电压（extra）。电压正常还掉，查有没有代码动了 GPIO8；再查 U4、U5 和电池内阻。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.aging], ms: 1),
  DiagDef('chip.temp', 'clock', '主控温度', by: DiagBy.p4, stimulus: '读片内温度', measure: '温度', unit: '℃', basis: DiagBasis.tbd, ref: '只有「刚上电时和环境差 ≤10 ℃」（调研 08 §3.19），绝对范围没查到。产线对着温度计看', absent: '不会没装', layer: ELayer.hardware, why: '刚上电就比室温高 10 ℃ 以上：某一路电源短路在发热。', fix: '断电，用热像仪或手背找热点；逐个量电源对地阻值。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.aging], ms: 2),
  DiagDef('mem.size', 'chip', '大内存容量', by: DiagBy.p4, stimulus: '读 PSRAM 容量', measure: '容量', unit: 'MB', lo: 16.0, hi: 16.0, basis: DiagBasis.spec, ref: '调研 08 §3.11；封装在主控里，16 线 200 MHz', absent: '不会没装', layer: ELayer.hardware, why: '主控里的大内存没认出来：它的 1.8 V 没起来，或主控虚焊。', fix: '看串口有没有 PSRAM init failed；重新回流 U1，还不行换主控。这时界面和长录音都不能用。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.aging], ms: 1),
  DiagDef('mem.rw', 'chip', '大内存读写', by: DiagBy.p4, stimulus: '在空闲的块里写棋盘格、走 1、走 0', measure: '读回来不对的字数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 08 §3.11', needs: ['mem.size'], absent: '不会没装', layer: ELayer.hardware, why: '大内存有坏位，表现是随机花屏、随机重启。', fix: '把内存降到 80 MHz 再测：好了是供电或时序余量，还不行就是主控坏。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.aging], ms: 600),
  DiagDef('mem.heap', 'chip', '小内存剩余', by: DiagBy.p4, stimulus: '读片内内存', measure: '历史最低剩余', unit: 'KB', basis: DiagBasis.tbd, ref: '静态占用后剩 342 KB（调研 07 §11.3），够用的下限待样机定', absent: '不会没装', layer: ELayer.firmware, why: '片内内存快用完：有模块没还内存，或大缓冲没放到 PSRAM。', fix: '看 extra 里最大连续块；对比刚开机和跑久了的数，一直往下掉就是泄漏。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.aging], ms: 1),
  DiagDef('chip.uart', 'chip', '调试串口', by: DiagBy.p4, stimulus: '工装把 TP103、TP104 短接，发 256 字节自收', measure: '错的字节数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 08 §6.2', absent: '工装没短接就一个字节都收不到，判没装', layer: ELayer.hardware, why: '主控串口 0 的焊盘没接通，救机时看不到启动日志。', fix: '看 TP103、TP104 到 U1 的走线。', ask: DiagAsk.plain, askText: '请让工装短接 TP103 和 TP104', suites: [EDiagSuite.factory], ms: 50),
  DiagDef('flash.id', 'fw', '固件闪存型号', by: DiagBy.p4, stimulus: '读 JEDEC 编号', measure: '编号（0x0B4018 = 737304）', lo: 737304.0, hi: 737304.0, basis: DiagBasis.spec, ref: 'NOR 规 p18；调研 08 §3.10', absent: '不会没装：没有它机器起不来', layer: ELayer.hardware, why: 'U2 贴了别的型号。能开机就不耽误用，但要确认料没换错。', fix: '看 U2 丝印是不是 XT25F128F；换了料要重核读写时序。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 1),
  DiagDef('flash.qe', 'fw', '闪存四线模式', by: DiagBy.p4, stimulus: '读状态寄存器 2', measure: 'QE 位', lo: 1.0, basis: DiagBasis.spec, ref: 'NOR 规 p10、p12，出厂是 0，启动程序会置上；调研 08 §3.10', needs: ['flash.id'], absent: '不会没装', layer: ELayer.firmware, why: '四线没开，机器能用但读固件慢。多半是镜像没按 QIO 编。', fix: '看启动日志里有没有 Failed to set QIE bit；配置是 QIO 还不行，查 R507、R508（四线多出来的两根）。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 1),
  DiagDef('flash.rw', 'fw', '固件闪存读写', by: DiagBy.p4, stimulus: '在 selftest 分区留出的扇区里擦、写、读回', measure: '错的字节数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: 'NOR 规 p55–56：擦一个扇区典型 40 ms、最大 800 ms；调研 08 §3.10', needs: ['flash.id'], absent: '不会没装', layer: ELayer.hardware, why: 'U2 写坏或虚焊：设置存不住，升级会失败。', fix: '降到两线再试；不行就查 R505–R511 和 U2 焊接，再不行换 U2。', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 100),
  DiagDef('fw.parts', 'fw', '分区表', by: DiagBy.p4, stimulus: '读分区表，和固件里记的那份比', measure: '对不上的分区数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 07 §11.2', absent: '不会没装', layer: ELayer.firmware, why: '只换了固件、没烧配套的分区表。接着用会写坏数据。', fix: '用 USB 重新整包烧录（含分区表）。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.storage], ms: 5),
  DiagDef('fw.assets', 'fw', '字库和图片', by: DiagBy.p4, stimulus: '算 assets 分区的校验值，和它自己头里记的比', measure: '一致 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 07 §11.2', needs: ['fw.parts'], absent: '分区是空的 = 没烧，判没装；界面只剩英文和数字', layer: ELayer.firmware, why: '字库没烧，或和固件不是一套：屏上会缺字、出方框。', fix: '在手机上重新升级一次，或用 USB 单独烧 assets 分区。', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 200),
  DiagDef('fw.trial', 'fw', '新版本已转正', by: DiagBy.p4, stimulus: '读启动分区状态', measure: '已确认 = 1；还在试运行 = 0', lo: 1.0, basis: DiagBasis.spec, ref: '调研 07 §8；ota_apply 的说明', absent: '不会没装', layer: ELayer.firmware, why: '刚升级的版本还没确认，再重启一次会退回旧版。', fix: '看开机快检哪一项没过，所以没敢转正。', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 1),
  DiagDef('nvs.open', 'fw', '设置区', by: DiagBy.p4, stimulus: '打开 NVS，读绑定和设备信息', measure: '读得出 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 07 §11.2', needs: ['fw.parts'], absent: '不会没装', layer: ELayer.firmware, why: '设置区坏了，多半是写到一半断电。重建后要重新绑定手机。', fix: '先导出 nvs 分区留证据，再擦掉重建；反复坏就查 flash.rw。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 5),
  DiagDef('data.mount', 'fw', '待办日程小盘', by: DiagBy.p4, stimulus: '挂载 storage 分区（LittleFS）', measure: '挂得上 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 07 §11.2', needs: ['fw.parts'], absent: '不会没装', layer: ELayer.firmware, why: '存待办、日程、录音目录的小盘坏了。连上手机会重新同步回来。', fix: '导出 storage 分区留证据，格式化后重新连手机；反复坏就查 flash.rw。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.storage], ms: 60),
  DiagDef('data.rw', 'fw', '小盘读写', by: DiagBy.p4, stimulus: '写一个 4 KB 文件、读回、改名、删掉', measure: '出错的步数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: 'docs/01 §3 第 7 条', needs: ['data.mount'], absent: '不会没装', layer: ELayer.firmware, why: '小盘写不进去，多半是写满了。', fix: '看剩余空间（extra）；没满就查 flash.rw。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.storage], ms: 150),
  DiagDef('fac.id', 'fw', '设备编号', by: DiagBy.p4, stimulus: '读产线写的设备编号、硬件版本、设备密钥', measure: '三样都有 = 1（只报有没有，不报内容）', lo: 1.0, basis: DiagBasis.spec, ref: 'docs/02 §5.1；V3 板上没有版本识别电阻，硬件版本只能产线写（调研 08 §7.1）', needs: ['nvs.open'], absent: '没写过 = 开发板，判没装，能用但云端不认', layer: ELayer.config, why: '没走过产线写号，或写号后擦过设置区。', fix: '接 USB 用产线工具 fac_write 写一次，写完 fac_lock。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 1),
  DiagDef('pwr.vbat', 'power', '电池电压', by: DiagBy.p4, stimulus: 'GPIO16 连读 16 次取平均，乘 3', measure: '电压', unit: 'mV', lo: 3000.0, hi: 4300.0, basis: DiagBasis.spec, ref: '调研 08 §3.2；误差换到电池端 ±36 mV（P4 规 p90）', absent: '看 pwr.batt_in', layer: ELayer.hardware, why: '一直是 0：R218 断了。一直 4.2 V 上下：R219 断了或没装电池。', fix: '量电池焊盘和 C211 两端，后者应是前者的三分之一。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.aging], ms: 20),
  DiagDef('pwr.ext', 'power', '有没有接电源', by: DiagBy.p4, stimulus: '读 GPIO9', measure: '接着 = 1，用电池 = 0', lo: 0.0, hi: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.2；BQ24072 的 PGOOD，低有效', absent: '没接电源就是 0，不算没装', layer: ELayer.hardware, why: '没插线却一直是 1：R606 没焊好，或 U4 的 PGOOD 对地短路。', fix: '拔掉线量 GPIO9，应接近 3.25 V。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.aging], ms: 1),
  DiagDef('pwr.batt_in', 'power', '电池装着没有', by: DiagBy.p4, stimulus: '接着电源时连读 2 秒电池电压', measure: '最大减最小', unit: 'mV', hi: 300.0, basis: DiagBasis.tbd, ref: '没电池时充电芯片每 250 ms 试探一次，会让读数来回跳（调研 08 §3.2，300 mV 是估的）', needs: ['pwr.vbat', 'pwr.ext'], absent: '读数来回跳超过 300 mV = 没装电池。没接电源时能跑就说明有电池，直接算过', layer: ELayer.hardware, why: '电池没焊，或焊盘 BTP1、BTP2 虚焊。', fix: '量电池焊盘；重焊后拔掉电源看机器还在不在跑。', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 2000),
  DiagDef('key.stuck', 'io', '没有键卡住', by: DiagBy.p4, stimulus: '开机判定过后、松手满 3 秒，读三颗键', measure: '还按着的键数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 08 §3.15、§7.2；3 秒的等待不占快检时间', absent: '不会没装；AI 键的软排线没插时读到松开', layer: ELayer.hardware, why: '哪颗键卡住看后面的原始值：左 SW1、右 SW2、AI 键 SW3 或软排线 J7。', fix: '按几下看能不能弹开；量 R601、R602、R603 对应的脚，松手应为高。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 1),
  DiagDef('sd.mount', 'store', '录音盘在不在', by: DiagBy.p4, stimulus: 'GPIO24 拉低，等 50 ms，初始化并读容量', measure: '容量', unit: 'MB', lo: 460.0, hi: 500.0, basis: DiagBasis.spec, ref: 'SD 规 p5 实际 480 MB；调研 08 §3.9', absent: '初始化超时 = 没装。不能录音，别的照常', layer: ELayer.hardware, why: 'U3 虚焊，Q4 没给电，或上次断电没放够 100 ms。', fix: '量 C902 有没有 3.25 V：没有查 Q4、R901；有就查 R904–R909 和 U3 焊接。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.storage, EDiagSuite.aging], ms: 250),
  DiagDef('sd.rw', 'store', '录音盘读写', by: DiagBy.p4, stimulus: '写 8 MB 随机数再读回', measure: '错的字节数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 08 §3.9。IDF 6.1.0 会把写失败报成成功，必须读回比（调研 07 §3.1）', needs: ['sd.mount'], absent: '看 sd.mount', layer: ELayer.hardware, why: '数据线时序不够或供电被拉低。也可能是盘有坏块。', fix: '降到 20 MHz 再测：好了是走线余量，降频用；不行就换个位置写，还错换 U3。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.storage, EDiagSuite.aging], ms: 2500),
  DiagDef('sd.speed_w', 'store', '录音盘写速度', by: DiagBy.p4, stimulus: '用 sd.rw 那次的用时', measure: '写速度', unit: 'MB/s', lo: 4.0, basis: DiagBasis.calc, ref: '规格 10 MB/s，取一半（调研 08 §3.9）', needs: ['sd.rw'], absent: '看 sd.mount', layer: ELayer.hardware, why: '四根数据线里有断的，退成了一根；或盘老化。', fix: '看 extra 里的线数和频率；单线就查 R905–R907、R912–R914。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.storage], ms: 1),
  DiagDef('sd.speed_r', 'store', '录音盘读速度', by: DiagBy.p4, stimulus: '用 sd.rw 那次的用时', measure: '读速度', unit: 'MB/s', lo: 8.0, basis: DiagBasis.calc, ref: '规格 18 MB/s，取一半不到（调研 08 §3.9）', needs: ['sd.rw'], absent: '看 sd.mount', layer: ELayer.hardware, why: '同写速度：数据线断了几根，或频率没升上去。', fix: '看 extra 里的线数和频率。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.storage], ms: 1),
  DiagDef('sd.sync', 'store', '存一次要多久', by: DiagBy.p4, stimulus: '连续 100 次写 4 KB 并落盘', measure: '最慢的那 1% 用了多久', unit: 'ms', hi: 100.0, basis: DiagBasis.tbd, ref: '调研 03 §4.12 的建议值，上板后校', needs: ['sd.rw'], absent: '看 sd.mount', layer: ELayer.hardware, why: '盘内部在整理，偶尔慢。一直慢就是快写满或老化了。', fix: '清掉旧录音再测；还慢就格式化一次。超过 1 秒会让录音丢包。', suites: [EDiagSuite.storage], ms: 3000),
  DiagDef('sd.fs', 'store', '录音盘文件完整', by: DiagBy.p4, stimulus: '只查不修：对一遍目录、段文件和序号', measure: '有问题的录音场数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: 'docs/01 §3 第 7 条；操作 fs_check', needs: ['sd.mount'], absent: '看 sd.mount', layer: ELayer.firmware, why: '录到一半断电，有没收尾的文件。不是盘坏，修一下就好。', fix: '用 fs_check(repair=true) 修；修完还报，再跑 sd.rw。', suites: [EDiagSuite.full, EDiagSuite.storage], ms: 1500),
  DiagDef('sd.free', 'store', '录音盘剩余空间', by: DiagBy.p4, stimulus: '读剩余空间', measure: '剩余', unit: 'MB', lo: 50.0, basis: DiagBasis.tbd, ref: '调研 03 §4.12 的建议值；50 MB 约能录 4 小时（24 kbps）', needs: ['sd.mount'], absent: '看 sd.mount', layer: ELayer.user, why: '录音快把盘占满了。', fix: '在手机上清理已经传过去的录音；传不过去的先查连接。', suites: [EDiagSuite.full, EDiagSuite.storage], ms: 200),
  DiagDef('sd.off', 'store', '录音盘断得了电', by: DiagBy.p4, stimulus: 'GPIO24 拉高，等 150 ms，再去叫它', measure: '不应答 = 1', lo: 1.0, basis: DiagBasis.calc, ref: '放电到 0.5 V 约 43 ms（调研 08 §3.9）', needs: ['sd.mount'], absent: '看 sd.mount', layer: ELayer.hardware, why: 'Q4 关不断，或数据线还挂着上拉在给它倒灌电。待机会多耗电。', fix: '量 C902，应掉到 0.5 V 以下；不掉查 Q4、R901、R902 和放电电阻 R903。', suites: [EDiagSuite.factory, EDiagSuite.storage], ms: 300),
  DiagDef('sd.cycle', 'store', '录音盘反复上电', by: DiagBy.p4, stimulus: '断 150 ms 再上电，重复 10 次', measure: '认到的次数', unit: '次', lo: 10.0, hi: 10.0, basis: DiagBasis.calc, ref: '调研 08 §3.9：断电至少 100 ms，留余量取 150', needs: ['sd.off'], absent: '看 sd.mount', layer: ELayer.hardware, why: '偶尔认不到：断电放得不够干净，盘的状态乱了。', fix: '把断电时间加到 300 ms 再测；好了就改固件里的时间，不好查 R903。', suites: [EDiagSuite.factory, EDiagSuite.storage], ms: 4000),
  DiagDef('c6.boot', 'c6', '无线芯片起来了', by: DiagBy.p4, stimulus: '等 C6 报到；没报到就拉 GPIO15 复位，最多 3 次', measure: '从上电到报到', unit: 'ms', hi: 2000.0, basis: DiagBasis.tbd, ref: '调研 08 §7.2 的建议值，待样机定。快检只看结果，不干等', absent: '不会没装', layer: ELayer.hardware, why: 'U20 没供电、固件是空的，或 SDIO 线虚焊。录音和界面照常用。', fix: '看 TP203 上 C6 的启动打印：没有打印查 TP207 和 3.25 V；有打印查 R610–R615。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio, EDiagSuite.chain, EDiagSuite.aging], ms: 300),
  DiagDef('c6.fw', 'c6', '两颗芯片版本配套', by: DiagBy.c6, stimulus: 'C6 报版本，和主控要的比', measure: '配套 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 07 §8.5', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.firmware, why: '只升级了其中一颗。连手机、连 Wi-Fi 可能时好时坏。', fix: '在手机上重新升级一次，会把两颗一起配齐；救不回来走 c6.dl 那条路烧。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio, EDiagSuite.chain, EDiagSuite.aging], ms: 1),
  DiagDef('c6.crash', 'c6', '无线芯片上次没死机', by: DiagBy.c6, stimulus: '看 C6 报到时带的复位原因', measure: '正常 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'pn_rl.h pn_rl_boot_t.reset_reason', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.firmware, why: 'C6 的程序死机过，或发射时供电被拉垮。期间手机会断一下。', fix: '原因是欠压就按掉电查（chip.brownout）；是死机就收 TP203 上的打印。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio, EDiagSuite.aging], ms: 1),
  DiagDef('c6.sdio.echo', 'c6', '两颗芯片之间的线', by: DiagBy.c6, stimulus: '20 MHz 来回发 1000 包随机数', measure: '错的包数', unit: '包', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 08 §3.16', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.hardware, why: 'SDIO 六根线里有虚焊，或取样沿没设对。', fix: '换另外三种取样沿再测；都不行查 R610–R615 和 R708–R712、R720。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio, EDiagSuite.aging], ms: 1500),
  DiagDef('c6.sdio.fast', 'c6', '两颗芯片之间跑快档', by: DiagBy.c6, stimulus: '40 MHz 再来 1000 包', measure: '错的包数', unit: '包', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: 'C6 规 p54 上限 50 MHz；调研 08 §3.16', needs: ['c6.sdio.echo'], absent: '不会没装', layer: ELayer.hardware, why: '线通但余量不够。锁在 20 MHz 照样能用，只是传录音慢些。', fix: '固件记下来以后都用 20 MHz；想治本看 SDIO 走线等长。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio], ms: 1000),
  DiagDef('c6.wake_p4', 'c6', '无线芯片叫醒主控的线', by: DiagBy.c6, stimulus: '让 C6 把 GPIO2 拉高再放低。先确认 esp_hosted 没占着 GPIO7 的中断，否则主控会当场重启', measure: '主控 GPIO7 两次都跟上 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.16', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.hardware, why: '这根线断了：熄屏后来电、消息叫不醒背夹。', fix: '查 R607 和 U20 第 8 脚到 U1 的线。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio], ms: 50),
  DiagDef('c6.wake_c6', 'c6', '主控叫醒无线芯片的线', by: DiagBy.c6, stimulus: '主控把 GPIO34 拉低 20 ms。期间绝不碰 GPIO15，否则 C6 进下载模式', measure: 'C6 看到 GPIO9 低过一次 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.16', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.hardware, why: '这根线断了：睡醒后连不回手机，也没法给 C6 救砖。', fix: '查 R616、R715，量 TP205 平时应接近 3.25 V。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio], ms: 60),
  DiagDef('c6.heap', 'c6', '无线芯片剩余内存', by: DiagBy.c6, stimulus: '读 C6 的统计', measure: '历史最低剩余', unit: 'KB', basis: DiagBasis.tbd, ref: '静态占 180 / 452 KB（docs/01 §4），运行时没有实机数据', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.firmware, why: 'C6 内存快用完，Wi-Fi 和蓝牙会互相挤掉。', fix: '看跑久了是不是一直往下掉；减小 Wi-Fi 收发缓冲再比。', suites: [EDiagSuite.full, EDiagSuite.radio, EDiagSuite.aging], ms: 20),
  DiagDef('c6.drop', 'c6', '发给手机没丢包', by: DiagBy.c6, stimulus: '读 C6 的统计', measure: '开机以来丢掉的通知数', unit: '包', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: 'pn_rl.h pn_rl_stats_t.tx_dropped；主控按额度发，不该丢', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.firmware, why: '主控没等额度就硬塞，或 C6 的发送缓冲不够。', fix: '对照 link.bad_frame 埋点；查主控侧的额度计数。', suites: [EDiagSuite.radio, EDiagSuite.aging], ms: 20),
  DiagDef('clk.src', 'clock', '准时钟起振', by: DiagBy.c6, stimulus: '看 C6 报到时用的是哪个慢时钟', measure: '用的是外部晶振 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.19', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.hardware, why: 'X3 没起振。机器能用，但离开手机久了时间会不准。', fix: '重焊 X3，清掉旁边的助焊剂；它很怕潮和手汗。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio, EDiagSuite.aging], ms: 1),
  DiagDef('clk.freq', 'clock', '准时钟频率', by: DiagBy.c6, stimulus: 'C6 用 40 MHz 主晶振数 32768 个周期', measure: '频率', unit: 'Hz', lo: 32764.72, hi: 32771.28, basis: DiagBasis.calc, ref: '32768 ±100 ppm：X3 本身 ±20 ppm，加老化和主晶振（调研 08 §3.19）', needs: ['clk.src'], absent: '不会没装', layer: ELayer.hardware, why: 'X3 负载电容不对或晶振坏。差 100 ppm 一天偏约 9 秒。', fix: '换 X3；批量偏同一个方向就调负载电容。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio], ms: 1100),
  DiagDef('c6.temp', 'clock', '无线芯片温度', by: DiagBy.c6, stimulus: '读 C6 片内温度', measure: '温度', unit: '℃', basis: DiagBasis.tbd, ref: '没有出处，待样机定', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.hardware, why: '比主控高很多：一直在满功率发射，或射频匹配不好。', fix: '停掉 Wi-Fi 传输看降不降；不降查 U20 附近有没有短路。', suites: [EDiagSuite.full, EDiagSuite.aging], ms: 10),
  DiagDef('nfc.tag', 'nfc', 'NFC 芯片', by: DiagBy.p4, stimulus: 'I2C 0x55 读块 0', measure: '第 0 字节（厂商号 0x04）', lo: 4.0, hi: 4.0, basis: DiagBasis.spec, ref: 'NFC 规 p15、p39；调研 08 §3.12', absent: '芯片焊在主板上，不应答就是坏；可能没装的是线圈，看 nfc.field', layer: ELayer.hardware, why: 'U21 虚焊，或 R1105、R1106 没上拉。也可能它的地址被写坏了。', fix: '改用 0x02 叫一次：应答就是地址被改坏，写块 0 时第 0 字节填 0xAA 能救回来。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory], ms: 5),
  DiagDef('nfc.format', 'nfc', '名片标签已初始化', by: DiagBy.p4, stimulus: '读块 0 的最后 4 字节', measure: '是 E1 10 6D = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'NFC 规 p21–22，出厂全 0；调研 08 §3.12', needs: ['nfc.tag'], absent: '看 nfc.field', layer: ELayer.firmware, why: '标签没初始化，手机碰上去没反应。正常情况固件开机会补写。', fix: '重开机再测；还是不对，查静态锁位是不是被写成了 1。', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 5),
  DiagDef('nfc.rw', 'nfc', 'NFC 读写', by: DiagBy.p4, stimulus: '写 16 字节，等 5 ms 读回，再写回原来的', measure: '错的字节数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: 'NFC 规 p38–44，写一块 4.5 ms；调研 08 §3.12', needs: ['nfc.tag'], absent: '看 nfc.field', layer: ELayer.hardware, why: '偶尔写不进：手机正在碰它。一直写不进：U21 坏或被锁。', fix: '把手机拿开重测；还不行读 NS_REG 和静态锁。', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 40),
  DiagDef('nfc.field', 'nfc', '手机靠近能感觉到', by: DiagBy.c6, stimulus: '请人把手机贴上再拿开', measure: '1 秒内有反应、拿开能恢复 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'FD 脚只接 C6 GPIO3；调研 08 §3.12', needs: ['nfc.tag', 'c6.boot'], absent: '芯片正常、场一直不来 = 线圈没装（J9、J10）', layer: ELayer.hardware, why: '手机能读出名片却没反应：R1104 或 FD 线断。都没反应：线圈没接好。', fix: '量 R1104 平时为高、贴上变低；查 J9、J10 弹片压没压到线圈。', ask: DiagAsk.plain, askText: '把手机背面贴到背夹背后，停两秒再拿开', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 6000),
  DiagDef('nfc.phone', 'nfc', '手机读得到名片', by: DiagBy.human, stimulus: '写一张测试名片，请人用手机碰', measure: '手机有没有弹出网页', basis: DiagBasis.spec, ref: '调研 08 §3.12', needs: ['nfc.field'], absent: '看 nfc.field', layer: ELayer.hardware, why: '线圈谐振偏了，或被磁铁、电池、金属壳挡住。', fix: '换一台手机再试；都要贴得很准才行，就调 C1102–C1104。', ask: DiagAsk.plain, askText: '用手机碰一下，手机上弹出网页提示了吗？', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 6000),
  DiagDef('mic.alive', 'mic', '四颗麦都有声音', by: DiagBy.p4, stimulus: '开麦，丢掉前 20 ms，采 1 秒', measure: '不为 0 也没顶满的路数', unit: '路', lo: 4.0, hi: 4.0, basis: DiagBasis.spec, ref: '调研 08 §3.7；麦规 p2–4', absent: '四颗都焊在主板上，不会没装', layer: ELayer.hardware, why: '全没有：时钟 R620、R626 或 1.8 V 没起来。只有两路：22 或 23 脚那组断了。', fix: '先确认 16 kHz 用的是 128 倍取样（64 倍麦不工作）；再量 FB1–FB4 有没有 1.8 V。', ask: DiagAsk.plain, askText: '接下来十几秒请保持安静', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 1100),
  DiagDef('mic.pair12', 'mic', '机底两颗麦各管各的', by: DiagBy.p4, stimulus: '用 mic.alive 那 1 秒，麦 1 和麦 2 逐点相减', measure: '差的均方根', unit: 'LSB', lo: 0.5, basis: DiagBasis.calc, ref: '两颗共用一根线，坏一颗时会照抄另一颗，差正好是 0（调研 08 §3.7，推断，待断开 R633 验证）；两颗好麦在安静处相减，按底噪算约 1.01，取中间', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.hardware, why: '机底 MK1、MK2 有一颗没工作，它那一路是抄的邻居。', fix: '跑 mic.map：敲哪边都更响的那颗是好的，换另一颗；查 R632、R633。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 5),
  DiagDef('mic.pair34', 'mic', '两侧的麦各管各的', by: DiagBy.p4, stimulus: '用 mic.alive 那 1 秒，麦 3 和麦 4 逐点相减', measure: '差的均方根', unit: 'LSB', lo: 0.5, basis: DiagBasis.calc, ref: '同 mic.pair12（调研 08 §3.7）', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.hardware, why: '侧面 MK3、MK4 有一颗没工作，它那一路是抄的邻居。', fix: '跑 mic.map：敲哪边都更响的那颗是好的，换另一颗；查 R634、R635。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 5),
  DiagDef('mic.ch1.noise', 'mic', '麦 1 底噪（机底左）', by: DiagBy.p4, stimulus: '安静环境采 5 秒，四路一起测', measure: 'A 计权底噪', unit: 'dBFS', hi: -85.0, basis: DiagBasis.calc, ref: '麦规信噪比 65 dB、灵敏度 −26 dBFS，理论约 −91（调研 08 §3.7）', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.hardware, why: '环境太吵，或 MK1 的供电磁珠、电容没焊好。', fix: '换安静地方重测；四颗都高是电源噪声，只有它高查 MK1、FB1、R632。', ask: DiagAsk.plain, askText: '请保持安静', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 5000),
  DiagDef('mic.ch2.noise', 'mic', '麦 2 底噪（机底右）', by: DiagBy.p4, stimulus: '同上一项的录音', measure: 'A 计权底噪', unit: 'dBFS', hi: -85.0, basis: DiagBasis.calc, ref: '同 mic.ch1.noise', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.hardware, why: '环境太吵，或 MK2 的供电磁珠、电容没焊好。', fix: '只有它高查 MK2、FB2、R633。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 5),
  DiagDef('mic.ch3.noise', 'mic', '麦 3 底噪（左侧）', by: DiagBy.p4, stimulus: '同上一项的录音', measure: 'A 计权底噪', unit: 'dBFS', hi: -85.0, basis: DiagBasis.calc, ref: '同 mic.ch1.noise', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.hardware, why: '环境太吵，或 MK3 的供电磁珠、电容没焊好。', fix: '只有它高查 MK3、FB3、R634。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 5),
  DiagDef('mic.ch4.noise', 'mic', '麦 4 底噪（右侧）', by: DiagBy.p4, stimulus: '同上一项的录音', measure: 'A 计权底噪', unit: 'dBFS', hi: -85.0, basis: DiagBasis.calc, ref: '同 mic.ch1.noise', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.hardware, why: '环境太吵，或 MK4 的供电磁珠、电容没焊好。', fix: '只有它高查 MK4、FB4、R635。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 5),
  DiagDef('mic.balance', 'mic', '四颗麦一样响', by: DiagBy.p4, stimulus: '用同一段环境音', measure: '最响和最轻差多少', unit: 'dB', hi: 6.0, basis: DiagBasis.tbd, ref: '调研 08 §3.7 的建议值，待样机定', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.hardware, why: '最轻的那颗音孔堵了（胶、灰、没撕的保护膜）。', fix: '看音孔和外壳开孔对没对齐；清掉堵的东西再测。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 5),
  DiagDef('mic.map', 'mic', '麦的位置对得上', by: DiagBy.p4, stimulus: '请人依次轻敲四个位置，看哪一路最响', measure: '对上的位置数', unit: '个', lo: 4.0, hi: 4.0, basis: DiagBasis.spec, ref: '网表和 V3 说明的位置表（调研 08 §3.7）', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.firmware, why: '位置对调：固件里槽位次序写反。同一根线两路一起响：有一颗麦坏。', fix: '对调就改槽位表（或 clk_inv）；一起响先看 mic.pair12、mic.pair34。', ask: DiagAsk.plain, askText: '用指节依次轻敲：底边左、底边右、左侧、右侧', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 12000),
  DiagDef('mic.sens', 'mic', '麦的灵敏度', by: DiagBy.p4, stimulus: '工装放 1 kHz、94 dB 的声音', measure: '四路最大差多少（期望每路约 −26 dBFS）', unit: 'dB', hi: 3.0, basis: DiagBasis.tbd, ref: '−26 dBFS 来自麦规；3 dB 是调研 08 §3.7 的建议值', needs: ['mic.alive'], absent: '没有声学工装就跳过', layer: ELayer.hardware, why: '某颗麦偏灵敏或偏钝，多半是装配时音道漏气。', fix: '看麦和外壳之间的密封垫；换位置复测确认是麦还是音道。', ask: DiagAsk.plain, askText: '放进声学工装，开 1 kHz、94 dB', suites: [EDiagSuite.factory], ms: 3000),
  DiagDef('mic.drop', 'mic', '录音不掉数据', by: DiagBy.p4, stimulus: '边写盘边采 10 秒', measure: '丢掉的采样帧数', unit: '帧', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 05 §4.15：I2S0 不许丢帧', needs: ['mic.alive'], absent: '不会没装', layer: ELayer.firmware, why: '采集任务被别的事挤掉了，不是麦坏。', fix: '看采集任务的优先级和缓冲块数；写盘、Wi-Fi 各关一次，看是谁挤的。', suites: [EDiagSuite.audio], ms: 10000),
  DiagDef('spk.loop', 'spk', '喇叭放得出声', by: DiagBy.p4, stimulus: '放 1 kHz、−20 dBFS、1 秒，四颗麦听', measure: '1 kHz 比静音时高多少', unit: 'dB', lo: 20.0, basis: DiagBasis.tbd, ref: '调研 08 §3.8 的建议值，待样机定', needs: ['mic.alive'], absent: '四颗麦都一点没变 = 喇叭或它的软排线没装', layer: ELayer.hardware, why: 'J7 软排线没插好、喇叭断线，或功放 U30 没开（R1004）。', fix: '先用 spk.hear 让人听；没声再量 U30 第 4 脚和喇叭两端的直流电阻。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.audio], ms: 1800),
  DiagDef('spk.hear', 'spk', '人耳听得到', by: DiagBy.human, stimulus: '放一声「嘀」。麦坏了也能靠它判断喇叭', measure: '听没听到、破不破音', basis: DiagBasis.spec, ref: 'docs/01 §7', absent: '没听到，而且 spk.loop 也没反应 = 没装', layer: ELayer.hardware, why: '有声但很小或发破：喇叭极性、音腔密封或排线接触不好。', fix: '量喇叭电阻；看出音孔堵没堵；装配时排线有没有压住。', ask: DiagAsk.plain, askText: '听到一声清楚、不破的「嘀」了吗？', suites: [EDiagSuite.full, EDiagSuite.audio], ms: 3000),
  DiagDef('spk.linear', 'spk', '音量档位', by: DiagBy.p4, stimulus: '依次放 −40、−30、−20、−10 dBFS', measure: '离「每档 10 dB」最远差多少', unit: 'dB', hi: 3.0, basis: DiagBasis.tbd, ref: '调研 08 §3.8 的建议值，待样机定', needs: ['spk.loop'], absent: '看 spk.loop', layer: ELayer.hardware, why: '大声时上不去：喇叭被顶住，或功放供电不足。', fix: '看外壳有没有碰到振膜；放音时量 SYS 有没有往下掉。', suites: [EDiagSuite.factory, EDiagSuite.audio], ms: 4000),
  DiagDef('spk.slot', 'spk', '左右声道都放了', by: DiagBy.p4, stimulus: '只写左声道，和两路都写比', measure: '低了多少', unit: 'dB', lo: 5.0, hi: 7.0, basis: DiagBasis.calc, ref: '功放取左右平均，少一路低 6.02 dB（MAX98357A p16；调研 08 §3.8）', needs: ['spk.loop'], absent: '看 spk.loop', layer: ELayer.hardware, why: '功放没在「左右平均」档：R1004 阻值不对，声音会只有一半。', fix: '量 R1004 是不是 232 kΩ、U30 第 4 脚电压落在平均档。', suites: [EDiagSuite.factory, EDiagSuite.audio], ms: 2500),
  DiagDef('spk.thd', 'spk', '喇叭失真', by: DiagBy.p4, stimulus: '放 1 kHz、−6 dBFS', measure: '二次、三次谐波里大的那个', unit: 'dBc', hi: -30.0, basis: DiagBasis.tbd, ref: '调研 08 §3.8 的粗判值，麦和外壳共振会影响', needs: ['spk.loop'], absent: '看 spk.loop', layer: ELayer.hardware, why: '喇叭磨圈、有异物，或外壳在共振。', fix: '手按住外壳再测：变好是外壳共振，不变换喇叭。', suites: [EDiagSuite.factory, EDiagSuite.audio], ms: 1500),
  DiagDef('spk.delay', 'spk', '放音到收音的延时', by: DiagBy.p4, stimulus: '放一段扫频，录回来对齐', measure: '固定延时', unit: 'ms', basis: DiagBasis.tbd, ref: '空气里只有 0.22–0.29 ms（调研 05 §4.15），其余是缓冲，待样机定', needs: ['spk.loop'], absent: '看 spk.loop', layer: ELayer.firmware, why: '每次开机测出来不一样：收音和放音没有同时启动。消回声会失效。', fix: '连测 5 次看散不散；散就固定两路 I2S 的启动次序。', suites: [EDiagSuite.audio], ms: 2000),
  DiagDef('motor.run', 'io', '振动', by: DiagBy.p4, stimulus: '占空比 85% 转 200 ms，麦听 167–283 Hz', measure: '比不振时高多少', unit: 'dB', lo: 15.0, basis: DiagBasis.tbd, ref: '频段来自马达规（13500 ±3500 转）；15 dB 是调研 08 §3.13 的建议值', needs: ['mic.alive'], absent: '一点峰都没有 = 马达没焊', layer: ELayer.hardware, why: '马达两根线没焊好，或 Q2 坏。', fix: '量 C1105 两端转的时候有没有 3 V；停不下来查 R1111。', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 700),
  DiagDef('motor.feel', 'io', '手感觉得到振动', by: DiagBy.human, stimulus: '振两下。麦坏了也能靠它判断马达', measure: '有没有振', basis: DiagBasis.spec, ref: 'docs/01 §7', absent: '没振，而且 motor.run 也没反应 = 没装', layer: ELayer.hardware, why: '马达没装、没焊好，或没贴牢外壳传不出来。', fix: '看 motor.run：它有反应而手感弱，就是没贴牢。', ask: DiagAsk.plain, askText: '背夹振了两下吗？', suites: [EDiagSuite.full], ms: 2000),
  DiagDef('led.left', 'io', '左键灯', by: DiagBy.human, stimulus: '只亮左键灯 1 秒（低 = 亮）', measure: '亮不亮', basis: DiagBasis.spec, ref: '固件读不回灯亮没亮（调研 08 §3.14）', absent: '灯焊在主板上，不会没装', layer: ELayer.hardware, why: '灯 D7 或电阻 R1101 没焊好、焊反。', fix: '亮的时候量 R1101 两端，应约 1.4 V（2.9 mA × 470 Ω）。', ask: DiagAsk.plain, askText: '左边按键的灯亮了吗？', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 1500),
  DiagDef('led.right', 'io', '右键灯', by: DiagBy.human, stimulus: '只亮右键灯 1 秒（低 = 亮）', measure: '亮不亮', basis: DiagBasis.spec, ref: '同 led.left', absent: '灯焊在主板上，不会没装', layer: ELayer.hardware, why: '灯 D8 或电阻 R1102 没焊好。也可能 GPIO27 还归 USB 管。', fix: '确认固件启动时用 gpio_config 配过 GPIO27（它默认是 USB 脚）；再查 D8、R1102。', ask: DiagAsk.plain, askText: '右边按键的灯亮了吗？', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 1500),
  DiagDef('led.rec', 'io', '录音灯', by: DiagBy.human, stimulus: '只亮录音灯 1 秒（低 = 亮）', measure: '亮不亮', basis: DiagBasis.spec, ref: '同 led.left', absent: '灯焊在主板上，不会没装', layer: ELayer.hardware, why: '灯 D9 或电阻 R1103 没焊好。它不亮，别人就不知道在录音。', fix: '亮的时候量 R1103 两端，应约 1.4 V（7.5 mA × 180 Ω）。', ask: DiagAsk.plain, askText: '录音指示灯亮了吗？', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 1500),
  DiagDef('key.left', 'io', '左键', by: DiagBy.p4, stimulus: '请人按一下左键', measure: '按住的时长；另两颗没跟着动', unit: 'ms', lo: 20.0, basis: DiagBasis.spec, ref: '去抖 20 ms（调研 08 §3.15）', needs: ['key.stuck'], absent: '10 秒没按 = 跳过', layer: ELayer.hardware, why: 'SW1、R601 接触不好，或 D3 焊反。偶尔失灵多半是 D3。', fix: '按住量 GPIO0，应在 0.45–0.6 V；高于 0.8 V 就会漏按。', ask: DiagAsk.keys, askText: '请按一下左键', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 3000),
  DiagDef('key.right', 'io', '右键', by: DiagBy.p4, stimulus: '请人按一下右键', measure: '按住的时长；另两颗没跟着动', unit: 'ms', lo: 20.0, basis: DiagBasis.spec, ref: '去抖 20 ms（调研 08 §3.15）', needs: ['key.stuck'], absent: '10 秒没按 = 跳过', layer: ELayer.hardware, why: 'SW2 或 R602、R628 没焊好。', fix: '按住量 GPIO1，应接近 0 V。', ask: DiagAsk.keys, askText: '请按一下右键', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 3000),
  DiagDef('key.ai', 'io', 'AI 键', by: DiagBy.p4, stimulus: '请人按一下侧边 AI 键', measure: '按住的时长；另两颗没跟着动', unit: 'ms', lo: 20.0, basis: DiagBasis.spec, ref: '去抖 20 ms（调研 08 §3.15）', needs: ['key.stuck'], absent: '10 秒没按 = 跳过。机顶软排线没插时选「没有这颗键」判没装', layer: ELayer.hardware, why: '机顶软排线 J7 没插好，或 R603、R629 没焊好。', fix: '重插 J7；按住量 GPIO2，应接近 0 V。', ask: DiagAsk.keys, askText: '请按一下侧边的 AI 键', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 3000),
  DiagDef('key.ai_boot', 'io', 'AI 键能进救砖模式', by: DiagBy.p4, stimulus: 'key.ai 按住的时候读 GPIO35', measure: '同时为低 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.15', needs: ['key.ai'], absent: '看 key.ai', layer: ELayer.hardware, why: 'D10、R630 断：按住 AI 键开机进不了下载模式，机器砖了救不回来。', fix: '按住 AI 键量 TP105，应低于 0.8 V。', suites: [EDiagSuite.factory], ms: 1),
  DiagDef('tp.id', 'disp', '屏装了没有', by: DiagBy.p4, stimulus: '开屏的 1.8 V、3.0 V，放开触摸复位，等 50 ms，读触摸芯片信息', measure: '型号和线数都对 = 1', lo: 1.0, basis: DiagBasis.tbd, ref: '0xCACA220E、12×16 来自公开驱动，没有触摸芯片规格书（调研 08 §3.6）', absent: '不应答 = 没装屏：屏和触摸的项全部跳过，绝不开高压、不发屏命令。屏好触摸坏的机器靠产线标志放行', layer: ELayer.hardware, why: '屏的软排线 J1 没插好，或 U9（1.8 V）、U22（3.0 V）没输出。', fix: '重插 J1；量 2 脚 1.8 V、24 脚 3.0 V；都有就查 R807、R808、R810。', suites: [EDiagSuite.quick, EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display, EDiagSuite.aging], ms: 150),
  DiagDef('disp.dsi', 'disp', '屏有回话', by: DiagBy.p4, stimulus: '初始化后读电源状态寄存器，必须用带时限的读法', measure: '时限内读到 = 1', lo: 1.0, basis: DiagBasis.tbd, ref: '屏的编号和初始化命令没有资料，先只看有没有回读（调研 08 §3.5、§4）', needs: ['tp.id'], absent: '看 tp.id', layer: ELayer.hardware, why: 'J1 里 DSI 那几根线没接好，或屏没初始化成功。', fix: '量 J1 第 6 脚复位已放开；确认初始化表是屏厂给的那份；再查 DSI 焊接。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display, EDiagSuite.aging], ms: 400),
  DiagDef('disp.bars', 'disp', '彩条', by: DiagBy.human, stimulus: '开高压，让 DSI 自己出竖条、再出横条（不经过画面缓冲）。先把问题显示 2 秒，再出图', measure: '条纹完整、没有缺线', basis: DiagBasis.spec, ref: '调研 08 §3.4、§3.5', needs: ['tp.id'], absent: '看 tp.id', layer: ELayer.hardware, why: '全黑：高压 U8（L11、L12）没起。有竖线缺失：DSI 线或屏体坏。', fix: '彩条正常、平时画面不对 = 固件问题；彩条也不对 = 屏或供电。量 J1 的 14、23、30 脚。', ask: DiagAsk.plain, askText: '屏上先竖后横的彩条完整吗？有没有缺线？', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 5000),
  DiagDef('disp.red', 'disp', '纯红', by: DiagBy.human, stimulus: '整屏填红', measure: '均匀、没有坏点坏线', basis: DiagBasis.spec, ref: '调研 08 §3.5', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: '亮点、暗线是屏体坏；整屏不是红的是颜色次序写错（固件）。', fix: '颜色不对查 DSI 的颜色格式和 3Ah；坏点换屏。', ask: DiagAsk.red, askText: '整屏是均匀的红色、没有坏点吗？', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 2500),
  DiagDef('disp.green', 'disp', '纯绿', by: DiagBy.human, stimulus: '整屏填绿', measure: '均匀、没有坏点坏线', basis: DiagBasis.spec, ref: '调研 08 §3.5', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: '亮点、暗线是屏体坏；整屏不是绿的是颜色次序写错（固件）。', fix: '同 disp.red。', ask: DiagAsk.green, askText: '整屏是均匀的绿色、没有坏点吗？', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 2500),
  DiagDef('disp.blue', 'disp', '纯蓝', by: DiagBy.human, stimulus: '整屏填蓝', measure: '均匀、没有坏点坏线', basis: DiagBasis.spec, ref: '调研 08 §3.5', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: '亮点、暗线是屏体坏；整屏不是蓝的是颜色次序写错（固件）。', fix: '同 disp.red。', ask: DiagAsk.blue, askText: '整屏是均匀的蓝色、没有坏点吗？', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 2500),
  DiagDef('disp.white', 'disp', '纯白', by: DiagBy.human, stimulus: '整屏填白', measure: '均匀、不偏色、没有残影', basis: DiagBasis.spec, ref: '调研 08 §3.5', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: '发灰、偏紫：屏的负高压停在 −4 V，U8 的脉冲个数没数对。', fix: '量 J1 第 23 脚，应 −2.74 到 −2.86 V；−4 V 附近就重发 27 个脉冲。', ask: DiagAsk.white, askText: '整屏是干净的白色、不偏色、没有残影吗？', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 2500),
  DiagDef('disp.black', 'disp', '纯黑', by: DiagBy.human, stimulus: '整屏填黑', measure: '全黑、没有亮点', basis: DiagBasis.spec, ref: 'AMOLED 黑场应当全黑（调研 08 §3.5）', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: '有亮点是屏体坏；整片发灰是供电不对，同纯白那一项。', fix: '暗处看；亮点换屏，发灰量 J1 的 14、23 脚。', ask: DiagAsk.black, askText: '整屏全黑、没有亮点吗？', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 2500),
  DiagDef('disp.gradient', 'disp', '灰阶', by: DiagBy.human, stimulus: '从黑到白的渐变', measure: '过渡平滑', basis: DiagBasis.spec, ref: '调研 08 §3.5；RGB565 会有细微台阶，属正常', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.firmware, why: '有明显断层或花块：画面缓冲或颜色格式不对，不是屏坏。', fix: '彩条正常就查画面缓冲的行宽和颜色格式。', ask: DiagAsk.gradient, askText: '从黑到白的过渡平滑吗？', suites: [EDiagSuite.display], ms: 3000),
  DiagDef('disp.dim', 'disp', '亮度调节', by: DiagBy.human, stimulus: '亮度依次 0、64、128、255', measure: '一档比一档亮', basis: DiagBasis.spec, ref: '51h 亮度指令（调研 08 §3.5）', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.firmware, why: '亮度不变：亮度指令没送进去，多半是初始化次序不对。', fix: '看 disp.dsi 过没过；过了就查 53h、51h 的次序。', ask: DiagAsk.gradient, askText: '屏幕是一档比一档亮吗？', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 4000),
  DiagDef('tp.grid', 'disp', '触摸划满', by: DiagBy.p4, stimulus: '请人把每个格子划到', measure: '没划到的格子数', unit: '格', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '12×16 个节点（屏体规 p17；调研 08 §3.6）', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: '一片没反应：屏体坏或贴膜鼓了。全没反应：中断线 GPIO51 没来。', fix: '撕掉贴膜再划；全没反应先确认固件开了 GPIO51 的上拉。位置反了是固件的坐标换算。', ask: DiagAsk.touchGrid, askText: '用手指把每个格子都划亮', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.display], ms: 12000),
  DiagDef('tp.raw', 'disp', '触摸节点原始值', by: DiagBy.p4, stimulus: '手离开屏，读 12×16 个节点', measure: '离中位数最远的偏差', unit: '%', basis: DiagBasis.tbd, ref: '没有厂家门限，先采 20 台以上良品再定（调研 08 §3.6）', needs: ['tp.id'], absent: '看 tp.id', layer: ELayer.hardware, why: '个别节点差很多：触摸线有断或短，划线不一定看得出来。', fix: '看 extra 里是哪一行哪一列；整行整列一起偏是软排线，单点是屏体。', ask: DiagAsk.plain, askText: '手请离开屏幕', suites: [EDiagSuite.factory, EDiagSuite.display], ms: 500),
  DiagDef('disp.elvdd', 'disp', '屏正高压', by: DiagBy.human, stimulus: '亮屏时量 J1 第 14 脚', measure: '电压', unit: 'V', lo: 4.5, hi: 4.7, basis: DiagBasis.spec, ref: 'TPS65632 规；调研 08 §7.4', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: 'U8 或 L11 坏；亮几毫秒就灭是 U8 过流锁死。', fix: '断电再上一次解锁；还这样查屏端有没有短路。', ask: DiagAsk.white, askText: 'J1 第 14 脚是 4.5–4.7 V 吗？', suites: [EDiagSuite.factory], ms: 4000),
  DiagDef('disp.elvss', 'disp', '屏负高压', by: DiagBy.human, stimulus: '亮屏时量 J1 第 23 脚', measure: '电压', unit: 'V', lo: -2.86, hi: -2.74, basis: DiagBasis.spec, ref: '发 27 个脉冲后的值，TPS65632 规；调研 08 §3.4', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.firmware, why: '在 −3.9 到 −4.1 V：27 个脉冲没数对，是固件时序，不是零件坏。', fix: '示波器看 GPIO6 的脉冲个数和宽度。', ask: DiagAsk.white, askText: 'J1 第 23 脚是 −2.74 到 −2.86 V 吗？', suites: [EDiagSuite.factory], ms: 4000),
  DiagDef('disp.avdd', 'disp', '屏驱动电压', by: DiagBy.human, stimulus: '亮屏时量 J1 第 30 脚', measure: '电压', unit: 'V', lo: 7.5, hi: 7.8, basis: DiagBasis.spec, ref: '由屏自己打开，主控管不了；调研 08 §1.1、§7.4', needs: ['disp.bars'], absent: '看 tp.id', layer: ELayer.hardware, why: '屏没把它打开（J1 第 28 脚），或 U8 这一路坏。', fix: '量 J1 第 28 脚为高没有；为高还没电压就换 U8。', ask: DiagAsk.white, askText: 'J1 第 30 脚是 7.5–7.8 V 吗？', suites: [EDiagSuite.factory], ms: 4000),
  DiagDef('rf.ble', 'radio', '蓝牙收信号', by: DiagBy.c6, stimulus: '扫 3 秒；产线上放一个固定信标', measure: '最强的信号', unit: 'dBm', basis: DiagBasis.tbd, ref: '门限要先采良品分布，不许拍脑袋（调研 08 §3.17）', needs: ['c6.boot'], absent: '一台设备都扫不到 = 周围没有蓝牙设备，跳过', layer: ELayer.hardware, why: '信号弱：天线匹配 C713、L3、C714、R717 或 ANT1 没焊好，或被金属挡住。', fix: '换个位置再测；和好机器放一起比，明显更弱就查这几颗料。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio], ms: 3200),
  DiagDef('rf.ble_tx', 'radio', '蓝牙发信号', by: DiagBy.human, stimulus: '背夹发广播，工装电脑或手机收', measure: '工装收到的信号，单位 dBm', basis: DiagBasis.tbd, ref: '门限同 rf.ble，要先采良品分布（调研 08 §3.17）', needs: ['c6.boot'], absent: '没有工装就跳过', layer: ELayer.hardware, why: '收得到、发不出：天线匹配 C713、L3、C714、R717 有虚焊，或 U20 射频坏。', fix: '和 rf.ble 一起看：都弱查天线，只有发弱换 U20。', ask: DiagAsk.plain, askText: '工装收到背夹的广播了吗？信号正常吗？', suites: [EDiagSuite.factory], ms: 4000),
  DiagDef('rf.wifi', 'radio', 'Wi-Fi 收信号', by: DiagBy.c6, stimulus: '扫一遍 2.4 GHz；产线上放一台固定路由器', measure: '最强的信号', unit: 'dBm', basis: DiagBasis.tbd, ref: '同 rf.ble', needs: ['c6.boot'], absent: '一个都扫不到 = 周围没有 2.4 GHz 的 Wi-Fi，跳过', layer: ELayer.hardware, why: '和蓝牙同一根天线：两项都弱查天线；只有它弱看路由器。', fix: '同 rf.ble。', suites: [EDiagSuite.full, EDiagSuite.factory, EDiagSuite.radio], ms: 3000),
  DiagDef('usb.enum', 'usb', '电脑认得出', by: DiagBy.p4, stimulus: '请人接电脑', measure: '连上的速率', unit: 'Mbps', lo: 480.0, hi: 480.0, basis: DiagBasis.spec, ref: '高速 USB；调研 08 §3.18', absent: '30 秒没接电脑 = 跳过', layer: ELayer.hardware, why: '能充电但电脑不认：线不带数据，或 J2 的 D+、D−、U14、U32 坏。', fix: '先换一根数据线、换个电脑口；还是只有 12 Mbps，查 J2 到 U1 的 D+、D− 走线和 U14、U32。', ask: DiagAsk.plain, askText: '请用数据线把背夹接到电脑', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 5000),
  DiagDef('usb.echo', 'usb', 'USB 传数据', by: DiagBy.p4, stimulus: '电脑发 10 MB，原样发回', measure: '错的字节数', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 08 §3.18', needs: ['usb.enum'], absent: '看 usb.enum', layer: ELayer.hardware, why: '数据线质量差，或接口虚焊。', fix: '换线、换电脑口；还错就重焊 J2。', suites: [EDiagSuite.factory], ms: 3000),
  DiagDef('pwr.chg_usb', 'power', 'USB 口充得进', by: DiagBy.p4, stimulus: '请人插上充电线再拔掉。自检本身就是从 USB 口跑的时候不用拔：线插着、GPIO9 为低就算过', measure: '看到外电来了 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '固件分不清是 USB 还是触点，只能按次序提示人（调研 08 §3.2）', needs: ['pwr.ext'], absent: '30 秒没人插 = 跳过', layer: ELayer.hardware, why: 'USB 这一路坏：U11、D1、R203、R204。也可能只是线坏。', fix: '换线；再试背面触点，触点能充就只查 USB 这几颗料。', ask: DiagAsk.plain, askText: '插上充电线，等三秒，再拔掉', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 6000),
  DiagDef('pwr.chg_contact', 'power', '背面触点充得进', by: DiagBy.p4, stimulus: '请人放上充电座再拿开', measure: '放上、拿开都看到变化 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '同 pwr.chg_usb', needs: ['pwr.ext'], absent: '没有触点小板时选「没有」，判没装', layer: ELayer.hardware, why: '触点这一路坏：U10，或触点小板、软排线没接好。', fix: '擦干净触点再试；量触点到 U10 输入有没有 5 V。', ask: DiagAsk.plain, askText: '放上充电座，等三秒，再拿开', suites: [EDiagSuite.full, EDiagSuite.factory], ms: 6000),
  DiagDef('pwr.adc', 'power', '电压读得准', by: DiagBy.p4, stimulus: '工装在电池焊盘上依次给 3.30 V、4.10 V', measure: '校准后的最大误差', unit: 'mV', hi: 15.0, basis: DiagBasis.calc, ref: '不校准 ±36 mV，两点校准后约 ±15 mV（调研 08 §3.2）', needs: ['pwr.vbat'], absent: '没有工装就跳过', layer: ELayer.hardware, why: '分压电阻 R218、R219 阻值不对。会让电量显示不准。', fix: '量这两颗，应是 2 MΩ 和 1 MΩ；对的话重做一次两点校准。', ask: DiagAsk.plain, askText: '工装依次给电池焊盘 3.30 V、4.10 V', suites: [EDiagSuite.factory], ms: 6000),
  DiagDef('rail.3v25', 'power', '主电源 3.25 V', by: DiagBy.human, stimulus: '量 TP405', measure: '电压', unit: 'V', lo: 3.16, hi: 3.34, basis: DiagBasis.calc, ref: '反馈基准和电阻 1% 算出来的；空载进省电模式会到约 3.4 V，也算对（调研 08 §3.3）', absent: '不会没装', layer: ELayer.hardware, why: 'U5、L1 或反馈电阻不对。整机不稳、随机重启先看它。', fix: '量 U5 反馈脚应约 0.5 V；带负载掉得多查 L1 和输出电容 C303–C307。', ask: DiagAsk.plain, askText: 'TP405 是 3.16–3.34 V 吗？（空载到 3.4 V 也对）', suites: [EDiagSuite.factory], ms: 5000),
  DiagDef('rail.en', 'power', '开机自保持', by: DiagBy.human, stimulus: '松开左键后量 TP301', measure: '电压，应是 TP405 实测值的 0.757 倍', unit: 'V', lo: 2.39, hi: 2.53, basis: DiagBasis.calc, ref: '调研 08 §3.1、§7.4', needs: ['rail.3v25'], absent: '不会没装', layer: ELayer.hardware, why: 'R309、R310 虚焊，或 Q6、U6 把它拉低了。表现是一松手就关机。', fix: '量 TP302，应接近 3.25 V；偏低逐个断开 Q6、U6。', ask: DiagAsk.plain, askText: 'TP301 是 2.39–2.53 V 吗？', suites: [EDiagSuite.factory], ms: 5000),
  DiagDef('rail.1v1', 'power', '主控内核电源', by: DiagBy.human, stimulus: '量 U7 的输出（1V1_HP）', measure: '电压，约 1.1 V', unit: 'V', basis: DiagBasis.tbd, ref: '允许范围没查到（调研 08 §7.4 只写「约 1.1 V」）', needs: ['rail.3v25'], absent: '不会没装', layer: ELayer.hardware, why: 'U7 或它的电感不对。主控会发热或随机死机。', fix: '看 U7 输出电容两端的波形。', ask: DiagAsk.plain, askText: 'U7 输出大约是 1.1 V 吗？', suites: [EDiagSuite.factory], ms: 5000),
  DiagDef('rail.1v8', 'power', '1.8 V 常供电源', by: DiagBy.human, stimulus: '量 U23 的输出（1V8_AON）', measure: '电压，约 1.8 V', unit: 'V', basis: DiagBasis.tbd, ref: 'DS8571 的允许误差没查到（调研 08 §3.3）', needs: ['rail.3v25'], absent: '不会没装', layer: ELayer.hardware, why: 'U23 坏。四颗麦和触摸、功放的控制脚都靠它。', fix: '量 U23 使能脚是不是 3.25 V；是就换 U23。', ask: DiagAsk.plain, askText: 'U23 输出大约是 1.8 V 吗？', suites: [EDiagSuite.factory], ms: 5000),
  DiagDef('conn.bound', 'conn', '绑定过手机', by: DiagBy.p4, stimulus: '看有没有绑定记录', measure: '绑定了 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'docs/02 §5', absent: '没绑定不算坏，判没装', layer: ELayer.config, why: '还没绑定手机。', fix: '在手机 App 里点「添加背夹」。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 1),
  DiagDef('conn.phone', 'conn', '手机连着', by: DiagBy.p4, stimulus: '看有没有加密的蓝牙连接', measure: '连着 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'docs/02 §4', needs: ['c6.boot', 'conn.bound'], absent: '不会没装', layer: ELayer.link, why: '手机蓝牙关了、离得远、App 被划掉，或手机里「忽略」过背夹。', fix: '打开 App 靠近一点；还不行，在手机蓝牙设置里忽略 PISEN，再从 App 重新连。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 1),
  DiagDef('conn.session', 'conn', '和 App 互认通过', by: DiagBy.p4, stimulus: '看会话校验过没过', measure: '过了 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'docs/02 §4', needs: ['conn.phone'], absent: '不会没装', layer: ELayer.app, why: '蓝牙连着但 App 没来互认：App 在后台被冻住，或重装过丢了钥匙。', fix: '把 App 打开到前台；提示要重新绑定就照做。看埋点 link.auth_fail。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 1),
  DiagDef('conn.time', 'conn', '时间对过', by: DiagBy.p4, stimulus: '看时间有没有效', measure: '对过 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'docs/02 §4；时间早于 2025-01-01 当没对过，见 §11', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.link, why: '上电后还没连过手机。没对时就不会到点提醒。', fix: '连一次手机就好；连着还不对，查 App 有没有发 time_set。', suites: [EDiagSuite.chain], ms: 1),
  DiagDef('conn.rtt', 'conn', 'App 回话快不快', by: DiagBy.p4, stimulus: '推一条要确认的消息，等 App 回', measure: '来回用时', unit: 'ms', hi: 3000.0, basis: DiagBasis.spec, ref: 'protocol.json limits.rsp_timeout_ms', needs: ['conn.session'], absent: '不会没装', layer: ELayer.app, why: '蓝牙通但 App 不回：被手机系统放到后台冻住了。', fix: 'App 切到前台再测：变快就是后台限制，去手机设置里允许它后台运行。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 500),
  DiagDef('conn.rssi', 'conn', '和手机之间的信号', by: DiagBy.c6, stimulus: '读当前连接的信号', measure: '信号', unit: 'dBm', basis: DiagBasis.tbd, ref: '门限待样机定（调研 02 §2.9 没有实机数据）', needs: ['conn.phone'], absent: '不会没装', layer: ELayer.link, why: '隔着身体、金属或离得远。背夹贴在手机上还弱，才查天线。', fix: '贴着手机测一次，再和 rf.ble 比。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 50),
  DiagDef('conn.tput', 'conn', '蓝牙传文件速度', by: DiagBy.p4, stimulus: '给 App 传一份 200 KB 的测试数据', measure: '速度', unit: 'KB/s', lo: 40.0, basis: DiagBasis.tbd, ref: '目标值，没有实机数据（调研 02 §2.9）', needs: ['conn.session'], absent: '不会没装', layer: ELayer.link, why: '信号弱，或手机给的连接间隔太长。传录音会慢。', fix: '看 extra 里的间隔和一帧多大；Wi-Fi 同时在用也会变慢。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 5500),
  DiagDef('conn.ancs', 'conn', 'iPhone 来电通知', by: DiagBy.c6, stimulus: '看 iPhone 有没有把通知交给背夹', measure: '能收 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'pn_rl.h pn_rl_ancs_state_t', needs: ['conn.phone'], absent: '安卓手机没有这一项，判没装', layer: ELayer.config, why: 'iPhone 上没打开「共享系统通知」，来电就不会弹到背夹。', fix: 'iPhone 设置 → 蓝牙 → PISEN 右边的 i → 打开「共享系统通知」，再重连一次。', suites: [EDiagSuite.chain], ms: 5),
  DiagDef('conn.wifi_cfg', 'conn', '存过 Wi-Fi', by: DiagBy.p4, stimulus: '看存了几个 Wi-Fi', measure: '个数', unit: '个', lo: 1.0, basis: DiagBasis.spec, ref: 'docs/02a wifi_set', needs: ['c6.boot'], absent: '没存过 = 没配置，判没装。不配也能用，只是传录音慢', layer: ELayer.config, why: '还没给背夹配 Wi-Fi。', fix: '在 App 的「背夹 → Wi-Fi」里选一个 2.4 GHz 的。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 1),
  DiagDef('conn.wifi', 'conn', '连得上路由器', by: DiagBy.p4, stimulus: '连一次存过的 Wi-Fi，拿到地址', measure: '连上 = 1', lo: 1.0, basis: DiagBasis.spec, ref: 'docs/02a wifi_evt；C6 只支持 2.4 GHz', needs: ['conn.wifi_cfg'], absent: '看 conn.wifi_cfg', layer: ELayer.network, why: '密码改过、路由器关了、离得远，或那是个 5 GHz 的 Wi-Fi。', fix: '原因码看埋点 wifi.join；换手机热点试一次，热点能连就是路由器的事。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 8000),
  DiagDef('conn.gw', 'conn', '路由器有回应', by: DiagBy.p4, stimulus: '给网关发 5 个 ping', measure: '丢了几个', unit: '个', hi: 1.0, basis: DiagBasis.tbd, ref: '允许丢 1 个是先用着的', needs: ['conn.wifi'], absent: '看 conn.wifi_cfg', layer: ELayer.network, why: '信号边缘，或路由器限制了新设备。', fix: '靠近路由器再测；公共 Wi-Fi 要网页登录的，背夹用不了。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 1500),
  DiagDef('conn.lan', 'conn', '和手机走局域网直传', by: DiagBy.p4, stimulus: '和 App 开一条直连，传 2 MB', measure: '速度', unit: 'KB/s', lo: 200.0, basis: DiagBasis.tbd, ref: '目标值，没有实机数据（调研 02 §2.9）', needs: ['conn.wifi', 'conn.session'], absent: '看 conn.wifi_cfg', layer: ELayer.network, why: '手机和背夹不在同一个 Wi-Fi，或路由器开了「AP 隔离」。', fix: '看两边连的是不是同一个名字；关掉 AP 隔离；不行就走蓝牙，只是慢。', suites: [EDiagSuite.chain, EDiagSuite.radio], ms: 12000),
  DiagDef('clk.drift', 'clock', '走时准不准', by: DiagBy.c6, stimulus: '隔 60 秒读两次 C6 的时间，和主控的计时比', measure: '差多少（取绝对值）', unit: 'ms', hi: 60.0, basis: DiagBasis.calc, ref: '1000 ppm，含两次通信延迟（调研 08 §3.16）', needs: ['clk.src'], absent: '不会没装', layer: ELayer.hardware, why: 'X3 停振过，或 C6 睡醒后补时间算错。', fix: 'clk.freq 过了它没过，就查 C6 睡眠前后的时间换算。', suites: [EDiagSuite.aging], ms: 60000),
  DiagDef('pwr.charge', 'power', '真的在充电', by: DiagBy.p4, stimulus: '接着电源，关屏关无线，等 5 分钟', measure: '电池电压涨了多少。已经高于 4150 mV 就跳过', unit: 'mV', lo: 1.0, basis: DiagBasis.tbd, ref: '调研 08 §3.2 只说「电压上升即算通过」，没说涨多少才不是读数抖动', needs: ['pwr.vbat', 'pwr.ext'], absent: '没接电源 = 跳过', layer: ELayer.hardware, why: 'U4 没在充：板上测温电阻 R205 让它以为太冷或太热，或电池没接好。', fix: '量 R205 那一脚的电压；室温下还判冷热就换 R205。', ask: DiagAsk.plain, askText: '请一直接着电源', suites: [EDiagSuite.aging], ms: 300000),
  DiagDef('age.mix', 'aging', '一起干活不出错', by: DiagBy.p4, stimulus: '半小时：录音写盘 + Wi-Fi 连发 + 正常音量放音，每分钟振一下', measure: '写错、链路重启、丢帧加起来的次数', unit: '次', lo: 0.0, hi: 0.0, basis: DiagBasis.spec, ref: '调研 03 §4.12、§4.13 第 4 条', needs: ['sd.rw', 'c6.sdio.echo'], absent: '看 sd.mount', layer: ELayer.hardware, why: '单项都好、一起就错：多半是 3.25 V 被拉低，看 U5 和它的电容。', fix: '逐个停掉负载，看停哪个就好了；示波器看 TP405 的最低点。', suites: [EDiagSuite.aging], ms: 1800000),
  DiagDef('age.temp', 'aging', '跑热以后的温度', by: DiagBy.p4, stimulus: 'age.mix 跑完马上读', measure: '主控最高温度', unit: '℃', basis: DiagBasis.tbd, ref: '没有整机温升门限，待样机定', needs: ['age.mix'], absent: '不会没装', layer: ELayer.hardware, why: '散热不好，或有器件一直在满负荷。', fix: '和别的机器比；明显更热就用热像仪找热点。', suites: [EDiagSuite.aging], ms: 5),
  DiagDef('age.leak', 'aging', '内存不往下掉', by: DiagBy.p4, stimulus: 'age.mix 前后各读一次片内剩余', measure: '少了多少', unit: 'KB', basis: DiagBasis.tbd, ref: '没有出处，待样机定', needs: ['age.mix'], absent: '不会没装', layer: ELayer.firmware, why: '有模块用了内存没还，跑久了会死机。', fix: '开 IDF 的堆跟踪，分别跑录音、连接、放音，看是谁。', suites: [EDiagSuite.aging], ms: 5),
  DiagDef('disp.cycle', 'aging', '屏反复开关 100 次', by: DiagBy.p4, stimulus: '走完整的上电、下电表，每次读一下屏的状态', measure: '读到回话的次数', unit: '次', lo: 100.0, hi: 100.0, basis: DiagBasis.spec, ref: '调研 08 §3.4', needs: ['disp.dsi'], absent: '看 tp.id', layer: ELayer.firmware, why: '偶尔不亮：上下电次序或等待时间卡在边上。', fix: '看第几次失败；把等待加倍再跑，好了就是时序余量。', suites: [EDiagSuite.aging], ms: 120000),
  DiagDef('age.reboot', 'aging', '重启 50 次', by: DiagBy.p4, stimulus: '每次起来后跑一遍开机快检，计数存在 NVS', measure: '全部正常的次数', unit: '次', lo: 50.0, hi: 50.0, basis: DiagBasis.spec, ref: '调研 08 §2.2；次数可改', needs: ['mem.size'], absent: '不会没装', layer: ELayer.firmware, why: '偶尔起不来：看是哪一项快检没过，那就是原因。', fix: 'extra 里有每次没过的项；只有录音盘偶尔不认，把断电时间加长。', suites: [EDiagSuite.aging], ms: 400000),
  DiagDef('c6.reset', 'c6', '主控能重启无线芯片', by: DiagBy.p4, stimulus: 'GPIO15 拉低 100 ms 再放开，等它重新报到。手机会断一下', measure: '重新报到、版本不变 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.16', needs: ['c6.boot'], absent: '不会没装', layer: ELayer.hardware, why: 'C6 死机时救不回来：复位线断，或 R702、C712 不对。', fix: '量 TP207：拉低时应接近 0 V，放开后 15 ms 内回到高。', suites: [EDiagSuite.factory], ms: 2500),
  DiagDef('c6.dl', 'c6', '无线芯片能救砖', by: DiagBy.p4, stimulus: 'GPIO34 拉低的同时复位 C6，等 30 ms，串口发同步帧；完了再复位回正常固件', measure: 'ROM 应答、且回得来 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §3.16：1 µF 让复位变慢，保持要 ≥30 ms', needs: ['c6.reset'], absent: '不会没装', layer: ELayer.hardware, why: '串口两根线或启动脚断了（R631、R716、R703、R616）。', fix: '在 TP203、TP204 上看有没有收发；启动脚看 TP205 和 R703。', suites: [EDiagSuite.factory], ms: 4000),
  DiagDef('pwr.restart', 'power', '自己能重启', by: DiagBy.p4, stimulus: '存下标记，重启一次', measure: '起来后原因是软件重启、没走开机长按判定 = 1', lo: 1.0, basis: DiagBasis.spec, ref: '调研 08 §2.2', needs: ['key.stuck'], absent: '不会没装', layer: ELayer.firmware, why: '重启后停在长按判定里，或 AI 键按着进了下载模式。', fix: '松开所有键再测；看启动日志停在哪一步。', suites: [EDiagSuite.factory], ms: 4000),
  DiagDef('pwr.kill', 'power', '关得了机', by: DiagBy.p4, stimulus: '最后一项。存下标记，GPIO8 拉高，然后死等', measure: '拉高后还跑了多久，下次开机补报', unit: 'ms', hi: 500.0, basis: DiagBasis.calc, ref: '正常 8–21 ms 就断（调研 08 §1.4）', needs: ['nvs.open'], absent: '不会没装', layer: ELayer.hardware, why: 'D11、Q6 坏，关不断电。也可能固件把极性写反（V3 是高 = 关）。', fix: '量 Q6 栅极在关机时有没有变高；有就换 Q6，没有查 D11。', ask: DiagAsk.keys, askText: '马上关机。灯灭后请按住左键 3 秒开机', suites: [EDiagSuite.factory], ms: 8000),
];

/// V3 测不到的：什么、为什么、拿什么代替。
const List<(String, String, String)> kDiagCannot = [
  ('正在充电、充满了没有', '充电芯片的状态脚（CHG_STAT_N）只接了上拉 R605，没接到主控（调研 08 §3.2，V3 说明 L86）', '只显示「接着电源」或「用电池」。接着电源 5 分钟看电压涨没涨（`pwr.charge`）'),
  ('电量百分比准不准、充放电电流、电池健康', '板上没有电量计和电流采样，只有一路电压', '按电压估百分比，界面不写「准确到 1%」；老化后的容量只能用计时放电测'),
  ('电池温度、板子温度', '测温电阻 R205 只给充电芯片用，没接主控', '用两颗芯片的片内温度近似，忙的时候偏高，低温限流只能在刚开机时读一次'),
  ('插的是 USB 还是背面触点、USB 有没有插着', 'USB 的 5 V 没接到主控，两路汇在一起后只有一根「有外电」的信号（GPIO9）', '测两路时按次序提示人插拔。接着电脑时可以靠 USB 有没有枚举来判断'),
  ('姿态、翻转、抬手、扣桌、跌落', '板上没有加速度计、陀螺仪（调研 01 §8.6）', '「给对方看」做成按钮；不做抬手亮屏'),
  ('环境光、自动亮度', '没有光线传感器', '手动亮度加夜间时段'),
  ('有没有贴着脸、有没有被盖住', '没有接近传感器', '大面积触摸可以粗略判断，等触摸芯片资料到了再做'),
  ('各路电源的实际电压', '除了电池，没有一路接到主控的采样脚', '产线用万用表量（`rail.*`、`disp.elv*`）；平时靠「用它的零件能不能干活」间接判断'),
  ('灯亮没亮', '灯是主控直接驱动，没有回读', '人看，或产线用相机'),
  ('功放过热、屏高压短路', 'U30、U8 都没有故障输出脚接到主控', '功放靠麦听；屏高压锁死后关掉再开一次试'),
  ('屏的垂直同步', '屏的 TE 信号没接到主控', '用三缓冲避免撕裂；常显时主控得一直送画面'),
  ('手机通话里的声音', 'ESP32-C6 没有经典蓝牙，背夹听不到也说不进手机通话（docs/01 §6.1）', '只能做来电提醒、接听拒接和免提旁听'),
  ('板子是哪一版、装的哪种电池', '没有版本识别电阻', '产线写进 NVS（`fac.id`），没写过的机器分不出来'),
  ('名片有没有真的被对方手机读走', 'NFC 芯片只告诉我们「有手机靠近」', '名片页在云端时，用页面打开回执（`badge_evt.opened`）'),
];

final Map<String, DiagDef> _diagById = {for (final d in kDiagItems) d.id: d};
DiagDef? diagDef(String id) => _diagById[id];

/* ==================== 埋点 ==================== */

/// 埋点名。手机端打点用这里的常量，不要手写字符串。
abstract final class TraceName {
  /// 通电，程序开始跑
  static const String bootStart = 'boot.start';
  /// 按够了时间
  static const String bootHold = 'boot.hold';
  /// 读出设置
  static const String bootCfg = 'boot.cfg';
  /// 待办日程小盘挂上
  static const String bootFs = 'boot.fs';
  /// 无线芯片报到
  static const String bootC6 = 'boot.c6';
  /// 界面起来
  static const String bootUi = 'boot.ui';
  /// 开机快检跑完
  static const String bootCheck = 'boot.check';
  /// 可以用了
  static const String bootReady = 'boot.ready';
  /// 点了添加背夹
  static const String bindOpen = 'bind.open';
  /// 找到背夹
  static const String bindFound = 'bind.found';
  /// 蓝牙连上
  static const String bindConn = 'bind.conn';
  /// 读到设备信息
  static const String bindInfo = 'bind.info';
  /// 云端签发
  static const String bindIssue = 'bind.issue';
  /// 拿到绑定许可
  static const String bindToken = 'bind.token';
  /// 屏上显示配对码
  static const String bindNum = 'bind.num';
  /// 两边都点了配对
  static const String bindPair = 'bind.pair';
  /// 背夹验过许可
  static const String bindVerify = 'bind.verify';
  /// 收到背夹的证明
  static const String bindOk = 'bind.ok';
  /// 两边都记下了
  static const String bindCommit = 'bind.commit';
  /// 第一次同步完
  static const String bindDone = 'bind.done';
  /// 线路连上
  static const String sessConn = 'sess.conn';
  /// 读到设备信息
  static const String sessInfo = 'sess.info';
  /// 加密好了
  static const String sessEnc = 'sess.enc';
  /// 背夹应了
  static const String sessHello = 'sess.hello';
  /// 互相认出来
  static const String sessAuth = 'sess.auth';
  /// 对好时间
  static const String sessTime = 'sess.time';
  /// 收到背夹状态
  static const String sessState = 'sess.state';
  /// 日程待办补齐
  static const String sessSync = 'sess.sync';
  /// 背夹攒的都发完
  static const String sessOutbox = 'sess.outbox';
  /// 可以用了
  static const String sessReady = 'sess.ready';
  /// 断开了
  static const String relinkLost = 'relink.lost';
  /// 背夹开始等手机
  static const String relinkAdv = 'relink.adv';
  /// 又找到背夹
  static const String relinkSeen = 'relink.seen';
  /// 重新连上
  static const String relinkOk = 'relink.ok';
  /// 按下 AI 键
  static const String pttDown = 'ptt.down';
  /// 麦开了
  static const String pttMic = 'ptt.mic';
  /// 说得太短
  static const String pttShort = 'ptt.short';
  /// 没连手机，先记下
  static const String pttSave = 'ptt.save';
  /// 开始往手机送
  static const String pttBegin = 'ptt.begin';
  /// 松手，送完了
  static const String pttEnd = 'ptt.end';
  /// 手机收齐声音
  static const String pttRecv = 'ptt.recv';
  /// 听懂了
  static const String pttStt = 'ptt.stt';
  /// 想好了
  static const String pttThink = 'ptt.think';
  /// 结果送回背夹
  static const String pttReply = 'ptt.reply';
  /// 屏上显示结果
  static const String pttShow = 'ptt.show';
  /// 要读出来
  static const String sayAsk = 'say.ask';
  /// 合成好声音
  static const String sayTts = 'say.tts';
  /// 开始往背夹送
  static const String sayBegin = 'say.begin';
  /// 喇叭响了
  static const String sayPlay = 'say.play';
  /// 放完了
  static const String sayDone = 'say.done';
  /// 生成一张卡
  static const String cardMake = 'card.make';
  /// 送到背夹
  static const String cardPut = 'card.put';
  /// 背夹存下
  static const String cardRecv = 'card.recv';
  /// 弹出来提醒
  static const String cardShow = 'card.show';
  /// 不办或先放着
  static const String cardSkip = 'card.skip';
  /// 按了「办」
  static const String cardYes = 'card.yes';
  /// 办完了
  static const String cardDone = 'card.done';
  /// 按了「入会」
  static const String joinDo = 'join.do';
  /// 手机收到
  static const String joinRecv = 'join.recv';
  /// 打开会议软件
  static const String joinOpen = 'join.open';
  /// 告诉背夹进展
  static const String joinPut = 'join.put';
  /// 确认人已进会
  static const String joinIn = 'join.in';
  /// 背夹显示已打开
  static const String joinShow = 'join.show';
  /// 开始叫车
  static const String rideAsk = 'ride.ask';
  /// 拿到上车点
  static const String rideFrom = 'ride.from';
  /// 估价回来
  static const String rideQuote = 'ride.quote';
  /// 送到背夹
  static const String ridePut = 'ride.put';
  /// 你按了确认
  static const String rideYes = 'ride.yes';
  /// 下单
  static const String rideOrder = 'ride.order';
  /// 查有没有订单
  static const String rideCheck = 'ride.check';
  /// 有司机接单
  static const String rideMatch = 'ride.match';
  /// 取消了
  static const String rideCancel = 'ride.cancel';
  /// 车到了
  static const String rideArrive = 'ride.arrive';
  /// 行程结束
  static const String rideDone = 'ride.done';
  /// 开始比价
  static const String priceAsk = 'price.ask';
  /// 云端代查
  static const String priceRelay = 'price.relay';
  /// 有一家回来了
  static const String priceOne = 'price.one';
  /// 各家都回来了
  static const String priceQuery = 'price.query';
  /// 送到背夹
  static const String pricePut = 'price.put';
  /// 屏上显示
  static const String priceShow = 'price.show';
  /// 你选了一个
  static const String pricePick = 'price.pick';
  /// 在手机上打开
  static const String priceOpen = 'price.open';
  /// 开始录
  static const String recStart = 'rec.start';
  /// 开麦
  static const String recMic = 'rec.mic';
  /// 编码出第一包
  static const String recEnc = 'rec.enc';
  /// 第一次落盘
  static const String recDisk = 'rec.disk';
  /// 封好一段
  static const String recSeal = 'rec.seal';
  /// 手机取到一段
  static const String recFetch = 'rec.fetch';
  /// 转好一段
  static const String recStt = 'rec.stt';
  /// 不要了
  static const String recCancel = 'rec.cancel';
  /// 停下并存好
  static const String recStop = 'rec.stop';
  /// 声音全部到手机
  static const String recGot = 'rec.got';
  /// 全部转成文字
  static const String recText = 'rec.text';
  /// 整理好了
  static const String recSum = 'rec.sum';
  /// 待办提出来
  static const String recTodo = 'rec.todo';
  /// 纪要到背夹
  static const String recShow = 'rec.show';
  /// 改了一条
  static const String todoEdit = 'todo.edit';
  /// 背夹存下
  static const String todoSave = 'todo.save';
  /// 手机收到
  static const String todoRecv = 'todo.recv';
  /// 合并好了
  static const String todoMerge = 'todo.merge';
  /// 写回外部待办
  static const String todoCloud = 'todo.cloud';
  /// 结果送回背夹
  static const String todoBack = 'todo.back';
  /// 开始拉日程
  static const String calPull = 'cal.pull';
  /// 拉到一个来源
  static const String calOne = 'cal.one';
  /// 日程拉到了
  static const String calGot = 'cal.got';
  /// 发给背夹
  static const String calSend = 'cal.send';
  /// 背夹存好、排好提醒
  static const String calStore = 'cal.store';
  /// 要一个文件
  static const String xferOpen = 'xfer.open';
  /// 背夹打开文件
  static const String xferStart = 'xfer.start';
  /// 第一块到了
  static const String xferFirst = 'xfer.first';
  /// 断过，接着传
  static const String xferHalf = 'xfer.half';
  /// 最后一块到了
  static const String xferLast = 'xfer.last';
  /// 校验对上
  static const String xferCrc = 'xfer.crc';
  /// 知道有来电
  static const String ringIn = 'ring.in';
  /// 来电屏出来
  static const String ringShow = 'ring.show';
  /// 来电人补上
  static const String ringName = 'ring.name';
  /// 振动
  static const String ringBuzz = 'ring.buzz';
  /// 你按了键
  static const String ringKey = 'ring.key';
  /// 手机照办了
  static const String ringAct = 'ring.act';
  /// 来电结束
  static const String ringEnd = 'ring.end';
  /// 开始演示
  static const String callStart = 'call.start';
  /// 背夹响了
  static const String callRing = 'call.ring';
  /// 转给 AI 或自己接
  static const String callTake = 'call.take';
  /// AI 说开场白
  static const String callGreet = 'call.greet';
  /// 听到对方说话
  static const String callHear = 'call.hear';
  /// 听懂了
  static const String callAsr = 'call.asr';
  /// 想好怎么回
  static const String callLlm = 'call.llm';
  /// 说出来
  static const String callTts = 'call.tts';
  /// 喇叭放出来
  static const String callPlay = 'call.play';
  /// 挂断
  static const String callEnd = 'call.end';
  /// 通话小结好了
  static const String callSum = 'call.sum';
  /// 小结到背夹
  static const String callShow = 'call.show';
  /// 打开名片
  static const String badgeOpen = 'badge.open';
  /// 名片写进标签
  static const String badgeTag = 'badge.tag';
  /// 有手机靠近
  static const String badgeNear = 'badge.near';
  /// 对方打开了网页
  static const String badgePage = 'badge.page';
  /// 收起名片
  static const String badgeClose = 'badge.close';
  /// 发给背夹
  static const String wifiSet = 'wifi.set';
  /// 背夹存下
  static const String wifiSave = 'wifi.save';
  /// 连上路由器
  static const String wifiJoin = 'wifi.join';
  /// 路由器给了地址
  static const String wifiIp = 'wifi.ip';
  /// 手机看到连上了
  static const String wifiOk = 'wifi.ok';
  /// 想走直传
  static const String lanOpen = 'lan.open';
  /// 背夹准备好
  static const String lanListen = 'lan.listen';
  /// 手机连上背夹
  static const String lanConn = 'lan.conn';
  /// 认出是绑定的手机
  static const String lanAuth = 'lan.auth';
  /// 传完一个文件
  static const String lanMove = 'lan.move';
  /// 关掉了
  static const String lanClose = 'lan.close';
  /// 点了升级
  static const String otaStart = 'ota.start';
  /// 手机下载好
  static const String otaGet = 'ota.get';
  /// 背夹同意升级
  static const String otaBegin = 'ota.begin';
  /// 背夹收齐
  static const String otaData = 'ota.data';
  /// 验过没问题
  static const String otaVerify = 'ota.verify';
  /// 装好，重启
  static const String otaApply = 'ota.apply';
  /// 新版本跑起来
  static const String otaTrial = 'ota.trial';
  /// 两边版本对上
  static const String otaDone = 'ota.done';
  /// 要关机
  static const String offAsk = 'off.ask';
  /// 没关
  static const String offNo = 'off.no';
  /// 确认关机
  static const String offYes = 'off.yes';
  /// 都存好了
  static const String offSave = 'off.save';
  /// 断电
  static const String offCut = 'off.cut';
  /// 打算睡
  static const String sleepAsk = 'sleep.ask';
  /// 有人不让睡
  static const String sleepHold = 'sleep.hold';
  /// 睡着了
  static const String sleepIn = 'sleep.in';
  /// 醒了
  static const String sleepWake = 'sleep.wake';
  /// 和无线芯片说上话
  static const String sleepC6 = 'sleep.c6';
  /// 能用了
  static const String sleepReady = 'sleep.ready';
  /// 点了解绑
  static const String unbindAsk = 'unbind.ask';
  /// 云端签发
  static const String unbindSign = 'unbind.sign';
  /// 拿到解绑许可
  static const String unbindGrant = 'unbind.grant';
  /// 背夹同意了
  static const String unbindSend = 'unbind.send';
  /// 背夹开始清
  static const String unbindWipe = 'unbind.wipe';
  /// 手机这边也删了
  static const String unbindGone = 'unbind.gone';
  /// 确认清空
  static const String resetHold = 'reset.hold';
  /// 告诉手机
  static const String resetTell = 'reset.tell';
  /// 录音和传输都停了
  static const String resetStop = 'reset.stop';
  /// 数据清完
  static const String resetWipe = 'reset.wipe';
  /// 换了新的蓝牙身份
  static const String resetRadio = 'reset.radio';
  /// 回到配对页
  static const String resetDone = 'reset.done';
  /// 收到坏数据
  static const String linkBadFrame = 'link.bad_frame';
  /// 认人连续 3 次不对
  static const String linkAuthFail = 'link.auth_fail';
  /// 拦下陌生手机
  static const String linkReject = 'link.reject';
  /// 安卓手机报来电
  static const String ringSent = 'ring.sent';
  /// 到点提醒响了
  static const String alarmFire = 'alarm.fire';
  /// 对了一次时
  static const String timeSet = 'time.set';
  /// 时间丢了
  static const String timeLost = 'time.lost';
  /// 上次死机了
  static const String sysPanic = 'sys.panic';
  /// 上次掉电了
  static const String sysBrownout = 'sys.brownout';
  /// 没电关机
  static const String sysLowbatt = 'sys.lowbatt';
  /// 太热降档
  static const String sysHot = 'sys.hot';
  /// 内存快没了
  static const String memLow = 'mem.low';
  /// 无线芯片没反应
  static const String c6Lost = 'c6.lost';
  /// 录音盘挂上
  static const String storeMount = 'store.mount';
  /// 录音盘读写出错
  static const String storeErr = 'store.err';
  /// 存盘快慢
  static const String storeSync = 'store.sync';
  /// 录音盘重新挂
  static const String storeRemount = 'store.remount';
  /// 抢救了一场录音
  static const String storeRecover = 'store.recover';
  /// 自动清理
  static const String storeClean = 'store.clean';
  /// 录音盘满了
  static const String storeFull = 'store.full';
  /// 当 U 盘用
  static const String storeUsb = 'store.usb';
  /// 放音断了
  static const String audioUnderrun = 'audio.underrun';
  /// 收音丢了一点
  static const String audioDrop = 'audio.drop';
  /// 断不了电
  static const String offStuck = 'off.stuck';
  /// 在手机上打字问
  static const String talkAsk = 'talk.ask';
  /// 查一次订单状态
  static const String ridePoll = 'ride.poll';
  /// 算一次路程
  static const String rideRoute = 'ride.route';
  /// 回复参加或不参加
  static const String joinReply = 'join.reply';
  /// 录音时的实时字幕
  static const String recCaption = 'rec.caption';
  /// 旁听和口述的转写、整理
  static const String callNote = 'call.note';
  /// 在「连接与授权」里试一次
  static const String svcTest = 'svc.test';
  /// 查新版本
  static const String otaCheck = 'ota.check';
  /// App 上次意外退出
  static const String appCrash = 'app.crash';
  /// App 有一块没启动起来
  static const String appPart = 'app.part';
  /// App 被系统冻住过
  static const String appFrozen = 'app.frozen';
}

/// 失败时填进 a 的原因码。标着 svc、clip 的步骤不用它：把 BrainError.code 填进 s。
abstract final class TraceWhy {
  /// 令牌超过 300 秒
  static const int bindTokenExpired = 1;
  /// 挑战数对不上或用过了
  static const int bindTokenReplay = 2;
  /// 签名验不过：签发方的钥匙和背夹里的公钥不是一对
  static const int bindSigBad = 3;
  /// 已经绑着别的手机
  static const int bindBusyBound = 4;
  /// 电量不到 10% 又没接电源
  static const int bindLowBatt = 5;
  /// 背夹上没有绑定
  static const int bindNotBound = 6;
  /// 背夹存不下绑定信息，查 nvs.open、flash.rw
  static const int bindStoreFail = 7;
  /// 有一边点了不同意
  static const int bindUserNo = 8;
  /// 30 秒没确认
  static const int bindPairTimeout = 9;
  /// 背夹没应答
  static const int bindNoReply = 10;
  /// 中途断开
  static const int bindLinkLost = 11;
  /// 手机蓝牙没开
  static const int bleOff = 1;
  /// 系统没给 App 蓝牙权限
  static const int bleDenied = 2;
  /// 时限内没连上或没应答
  static const int bleTimeout = 3;
  /// 背夹主动断开：不是绑定的手机，或在配对窗口外
  static const int bleRefused = 4;
  /// 中途断开
  static const int bleLost = 5;
  /// 一边还留着配对、另一边没有了
  static const int bleNoBond = 6;
  /// 连上了却没有我们的服务，多半是背夹程序没起全，或 iPhone 记着旧的服务表
  static const int bleNoService = 7;
  /// 配对被拒绝，或数字不一致
  static const int blePairFail = 8;
}

/// 这一步由谁打点。
enum TraceWho { fw, app, cloud }

class TraceStep {
  const TraceStep(this.n, this.ev, this.name, {required this.who, required this.layer, this.prev = 0, required this.ms, required this.timeoutMs, this.opt = false, this.end = false, required this.user, required this.eng, this.a = '', this.b = '', this.c = '', this.codes, this.see = const []});

  /// 第几步，从 1 起。不成链的单点是 0。
  final int n;
  final String ev;
  final String name;
  final TraceWho who;
  final ELayer layer;

  /// 上一步的编号；0 = 没有。
  final int prev;

  /// 正常要多久、最多等多久（从上一步算）。超时 0 = 不限，在等人。
  final int ms;
  final int timeoutMs;

  /// 没有也不算断。
  final bool opt;

  /// 走到这里就算正常结束（取消、忽略一类）。
  final bool end;
  final String user;
  final String eng;

  /// 数字字段的含义；空 = 不用。
  final String a;
  final String b;
  final String c;

  /// 失败的原因查 [kTraceCodes] 里的哪张表。
  final String? codes;

  /// 原因是名字，写在 s 里。否则是编号，写在 a 里。
  bool get whyInS => _whyInS.contains(codes);

  /// 断在这里时建议跑的自检项。
  final List<String> see;
}

class TraceChain {
  const TraceChain(this.id, this.name, this.about, this.steps);
  final String id;
  final String name;
  final String about;
  final List<TraceStep> steps;
}

class TraceCode {
  const TraceCode(this.name, this.eng, {this.layer, this.user = '', this.weak = false});
  final String name;
  final String eng;

  /// null = 用步骤自己的归因层。
  final ELayer? layer;

  /// 空 = 用步骤自己的话。
  final String user;

  /// 原因笼统：步骤自己的话更准（「先看看有没有订单，别急着再叫一次」），只有那一步是在等人时才用 [user]。
  final bool weak;
}

/// 原因码：哪张表 → 编号或名字 → 含义。
const Map<String, Map<String, TraceCode>> kTraceCodes = {
  'pn': {
    '-1': TraceCode('AGAIN', '忙或队列满'),
    '-2': TraceCode('ARG', '参数不对，是程序写错了', layer: ELayer.firmware),
    '-3': TraceCode('NOMEM', '内存不够，对照 mem.low', layer: ELayer.firmware, user: '背夹内存不够了，重启一下再试'),
    '-4': TraceCode('NOTFOUND', '要的东西不在'),
    '-5': TraceCode('EXIST', '已经有了'),
    '-6': TraceCode('IO', '读写外设或文件失败，跑这一步建议的自检', layer: ELayer.hardware, user: '背夹读写出错，重启再试；还不行就跑一次自检', weak: true),
    '-7': TraceCode('NOSPACE', '盘满了', layer: ELayer.user, user: '背夹存满了，清理一下旧录音再试'),
    '-8': TraceCode('TIMEOUT', '对方没在时限里回'),
    '-9': TraceCode('CRC', '校验不对'),
    '-10': TraceCode('SIG', '签名不对'),
    '-11': TraceCode('STATE', '现在这个状态不能做'),
    '-12': TraceCode('UNSUPPORTED', '没实现，或这台机器没有'),
    '-13': TraceCode('TOOBIG', '太大，放不下'),
    '-14': TraceCode('CANCELLED', '被用户取消', layer: ELayer.user, user: '已取消'),
    '-15': TraceCode('LINK', '线路断了', layer: ELayer.link, user: '和手机断开了，靠近一点再试'),
    '-99': TraceCode('INTERNAL', '不该发生，看日志', layer: ELayer.firmware),
  },
  'svc': {
    'notConfigured': TraceCode('notConfigured', '没填账号或密钥', layer: ELayer.config, user: '还没设置好这项服务，去「连接与授权」里补上'),
    'offline': TraceCode('offline', '手机没网', layer: ELayer.network, user: '手机没有网，连上网再试'),
    'timeout': TraceCode('timeout', '没在时限里回。也可能是网太慢：别的服务也超时，就是手机网络的事', layer: ELayer.cloud, user: '等了很久对方没有回应，过一会儿再试', weak: true),
    'auth': TraceCode('auth', '登录失效，要重新授权', layer: ELayer.config, user: '这项服务的登录过期了，去「连接与授权」重新登录'),
    'quota': TraceCode('quota', '额度或余额用完', layer: ELayer.config, user: '这项服务的额度用完了，去服务商那里充值'),
    'rateLimit': TraceCode('rateLimit', '被限流', layer: ELayer.cloud, user: '对方服务正忙，等一分钟再试'),
    'denied': TraceCode('denied', '没权限：手机系统没授权，或账号没开通', layer: ELayer.config, user: '没有权限，去手机设置或「连接与授权」里打开'),
    'badRequest': TraceCode('badRequest', '对方不认我们发的内容，多半是接口变了', layer: ELayer.app, user: 'App 和对方的服务对不上了，更新 App 再试'),
    'notFound': TraceCode('notFound', '对方说没有这一项'),
    'expired': TraceCode('expired', '报价、链接、订单过期', layer: ELayer.user, user: '等太久过期了，重新来一次'),
    'conflict': TraceCode('conflict', '和对方现有的状态冲突，例如已经有一单', user: '对方那边已经有一个在办了，先去手机上看看'),
    'toolMissing': TraceCode('toolMissing', '对方的工具改名或下线', layer: ELayer.cloud, user: '对方的服务变了，更新 App 再试'),
    'unsupported': TraceCode('unsupported', '这个账号、城市或机型不支持', layer: ELayer.cloud, user: '对方的服务在这里用不了'),
    'upstream': TraceCode('upstream', '对方服务器自己报错', layer: ELayer.cloud, user: '对方的服务出了问题，不是背夹的事，过一会儿再试', weak: true),
    'cancelled': TraceCode('cancelled', '被用户取消', layer: ELayer.user, user: '已取消'),
    'unknown': TraceCode('unknown', '没分类，看 App 日志'),
  },
  'clip': {
    'link_lost': TraceCode('link_lost', '线路断了', layer: ELayer.link, user: '和背夹断开了，靠近一点再试'),
    'no_clip': TraceCode('no_clip', '发之前就没连着', layer: ELayer.link, user: '背夹没连上，靠近手机再试'),
    'timeout': TraceCode('timeout', '重发两次都没有应答', layer: ELayer.link, user: '背夹没回应，靠近一点再试'),
    'no_session': TraceCode('no_session', '还没互认完就发了', layer: ELayer.link, user: '正在和背夹重新核对，等几秒再试'),
    'bad_hash': TraceCode('bad_hash', '校验不对，内容在路上坏了', layer: ELayer.link, user: '传过来的内容不完整，会自动重传'),
    'not_bound': TraceCode('not_bound', '背夹上没有绑定', layer: ELayer.config, user: '这台背夹已经不是绑定状态了，需要重新绑定'),
    'bad_sig': TraceCode('bad_sig', '互认的校验码不对：两边的密钥不一样', layer: ELayer.config, user: '手机和背夹对不上号了，需要重新绑定'),
    'bad_clip': TraceCode('bad_clip', '背夹的证明不对：不是绑定时的那一台', layer: ELayer.config, user: '这台背夹和绑定时的不是同一台，需要重新绑定'),
    'bad_reply': TraceCode('bad_reply', '看不懂背夹的回话，两边版本对不上', layer: ELayer.app, user: 'App 和背夹对不上了，把两边都更新到最新'),
    'bad_json': TraceCode('bad_json', '背夹说我们发的不是合法 JSON', layer: ELayer.app, user: 'App 和背夹对不上了，把两边都更新到最新'),
    'bad_op': TraceCode('bad_op', '背夹没有这个操作，多半是背夹版本旧', layer: ELayer.app, user: 'App 和背夹对不上了，把两边都更新到最新'),
    'bad_field': TraceCode('bad_field', '缺字段或字段不对，哪个字段看 App 日志', layer: ELayer.app, user: 'App 和背夹对不上了，把两边都更新到最新'),
    'too_big': TraceCode('too_big', '超过协议写的长度，App 发之前该截断', layer: ELayer.app, user: '内容太长，背夹放不下'),
    'denied': TraceCode('denied', '这条线路不许用这个操作', layer: ELayer.app, user: '背夹现在不允许这样做'),
    'busy': TraceCode('busy', '背夹正在忙别的', layer: ELayer.firmware, user: '背夹正在忙别的，等一下再试'),
    'not_supported': TraceCode('not_supported', '没实现，或这台机器没装这个零件', layer: ELayer.firmware, user: '这台背夹没有这个功能，升级到最新再看看'),
    'internal': TraceCode('internal', '背夹里不该发生的错，看背夹日志', layer: ELayer.firmware, user: '背夹自己出错了，重启再试'),
    'no_media': TraceCode('no_media', '录音盘没挂上', layer: ELayer.hardware, user: '背夹的录音盘用不了，跑一次存储自检'),
    'io': TraceCode('io', '背夹读写外设或文件失败', layer: ELayer.hardware, user: '背夹读写出错，重启再试；还不行就跑一次自检'),
    'no_space': TraceCode('no_space', '盘满了', layer: ELayer.user, user: '背夹存满了，清理一下旧录音再试'),
    'low_batt': TraceCode('low_batt', '电量太低', layer: ELayer.user, user: '背夹电量太低，接上电源再试'),
    'recording': TraceCode('recording', '正在录音', layer: ELayer.user, user: '背夹正在录音，录完再试'),
    'in_call': TraceCode('in_call', '正在通话', layer: ELayer.user, user: '正在通话，打完再试'),
    'need_screen': TraceCode('need_screen', '要在背夹上确认', layer: ELayer.user, user: '在背夹屏上点一下确认'),
    'expired': TraceCode('expired', '过期了', layer: ELayer.user, user: '过期了，重新来一次'),
    'cancelled': TraceCode('cancelled', '被用户取消', layer: ELayer.user, user: '已取消'),
    'not_found': TraceCode('not_found', '要的东西不在背夹上'),
  },
  'bind': {
    '1': TraceCode('token_expired', '令牌超过 300 秒', layer: ELayer.user, user: '这次添加超时了，再点一次「添加背夹」'),
    '2': TraceCode('token_replay', '挑战数对不上或用过了', layer: ELayer.app, user: '这次添加作废了，再点一次「添加背夹」'),
    '3': TraceCode('sig_bad', '签名验不过：签发方的钥匙和背夹里的公钥不是一对', layer: ELayer.app, user: '背夹不认这次绑定，更新 App 再试'),
    '4': TraceCode('busy_bound', '已经绑着别的手机', layer: ELayer.user, user: '这台背夹还绑着别的手机，先在那台手机上解绑'),
    '5': TraceCode('low_batt', '电量不到 10% 又没接电源', layer: ELayer.user, user: '背夹电量太低，接上电源再绑定'),
    '6': TraceCode('not_bound', '背夹上没有绑定', layer: ELayer.config, user: '这台背夹已经不是绑定状态了'),
    '7': TraceCode('store_fail', '背夹存不下绑定信息，查 nvs.open、flash.rw', layer: ELayer.firmware, user: '背夹没存住，重启背夹再来一次'),
    '8': TraceCode('user_no', '有一边点了不同意', layer: ELayer.user, user: '有一边点了取消，再来一次，两边都要同意'),
    '9': TraceCode('pair_timeout', '30 秒没确认', layer: ELayer.user, user: '超过 30 秒没确认，再来一次'),
    '10': TraceCode('no_reply', '背夹没应答', layer: ELayer.link, user: '背夹没回应，靠近一点再试'),
    '11': TraceCode('link_lost', '中途断开', layer: ELayer.link, user: '绑定到一半断开了，靠近一点再来一次'),
  },
  'ble': {
    '1': TraceCode('off', '手机蓝牙没开', layer: ELayer.user, user: '手机蓝牙没开，打开再试'),
    '2': TraceCode('denied', '系统没给 App 蓝牙权限', layer: ELayer.config, user: '没有蓝牙权限，去手机设置里给 App 打开'),
    '3': TraceCode('timeout', '时限内没连上或没应答', layer: ELayer.link),
    '4': TraceCode('refused', '背夹主动断开：不是绑定的手机，或在配对窗口外', layer: ELayer.config, user: '背夹不认这台手机，需要重新绑定'),
    '5': TraceCode('lost', '中途断开', layer: ELayer.link),
    '6': TraceCode('no_bond', '一边还留着配对、另一边没有了', layer: ELayer.config, user: '在手机的蓝牙设置里「忽略」PISEN，再回 App 重新连'),
    '7': TraceCode('no_service', '连上了却没有我们的服务，多半是背夹程序没起全，或 iPhone 记着旧的服务表', layer: ELayer.firmware, user: '关掉手机蓝牙再打开；还不行就重启背夹'),
    '8': TraceCode('pair_fail', '配对被拒绝，或数字不一致', layer: ELayer.user, user: '配对没成功，再来一次，两边数字一样才点「配对」'),
  },
  'wifi': {
    '1': TraceCode('psk', '密码不对', layer: ELayer.config, user: 'Wi-Fi 密码不对，在 App 里重填一次'),
    '2': TraceCode('nofound', '扫不到。无线芯片只支持 2.4 GHz', layer: ELayer.network, user: '附近找不到这个 Wi-Fi，背夹只能连 2.4 GHz 的'),
    '3': TraceCode('no_ip', '连上了但没分到 IP', layer: ELayer.network, user: '连上了路由器但没拿到网，重启一下路由器再试'),
    '4': TraceCode('lost', '用着用着断了', layer: ELayer.network, user: 'Wi-Fi 断开了，靠近路由器再试'),
    '5': TraceCode('c6', '无线芯片没回应，对照 c6.lost', layer: ELayer.firmware, user: '背夹的无线部分没反应，重启背夹再试'),
  },
};
const Set<String> _whyInS = {'svc', 'clip'};

const List<TraceChain> kTraceChains = [
  TraceChain('boot', '开机', '从通电到能用，全由背夹打。没连手机时先存着，连上后补给手机。无线芯片、小盘坏了也要能开机，所以是可选步。', [
    TraceStep(1, 'boot.start', '通电，程序开始跑', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '背夹正在启动', eng: 'app_main 最前面', a: '开机原因：0 按键 1 深睡醒来 2 软件重启 3 死机 4 看门狗 5 掉电 6 升级后', b: '第几次开机', see: ['chip.crash', 'chip.brownout']),
    TraceStep(2, 'boot.hold', '按够了时间', who: TraceWho.fw, layer: ELayer.user, prev: 1, ms: 2200, timeoutMs: 4000, opt: true, user: '按住左键满 2 秒再松手', eng: '只有按键开机才有这一步；没按满会直接断电，不会留下记录', a: '从通电算起多少毫秒'),
    TraceStep(3, 'boot.cfg', '读出设置', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 100, timeoutMs: 8000, user: '背夹读不出自己的设置，重启再试', eng: 'NVS 打不开或被擦', codes: 'pn', see: ['nvs.open', 'flash.rw']),
    TraceStep(4, 'boot.fs', '待办日程小盘挂上', who: TraceWho.fw, layer: ELayer.firmware, prev: 3, ms: 100, timeoutMs: 3000, opt: true, user: '背夹上存的日程和待办读不出来，连上手机会重新同步', eng: '片内闪存的 storage 分区挂不上，或格式化过', codes: 'pn', see: ['data.mount', 'flash.rw']),
    TraceStep(5, 'boot.c6', '无线芯片报到', who: TraceWho.fw, layer: ELayer.hardware, prev: 4, ms: 1500, timeoutMs: 8000, opt: true, user: '背夹的无线部分没起来，录音还能用，连不了手机', eng: 'C6 没回 BOOT，或版本不配套；进离线模式', a: '从通电算起多少毫秒', b: '复位了几次', codes: 'pn', see: ['c6.boot', 'c6.fw', 'c6.sdio.echo']),
    TraceStep(6, 'boot.ui', '界面起来', who: TraceWho.fw, layer: ELayer.firmware, prev: 3, ms: 800, timeoutMs: 5000, user: '背夹的界面没起来，重启再试', eng: '图形库或字体初始化失败；没有屏也要打这一步', a: '有没有屏：1 有 0 没有', see: ['mem.size', 'tp.id', 'fw.assets']),
    TraceStep(7, 'boot.check', '开机快检跑完', who: TraceWho.fw, layer: ELayer.hardware, prev: 6, ms: 1500, timeoutMs: 5000, opt: true, user: '背夹有零件没通过检查，去「自检」里看', eng: '跑完就算 ok，没过几项看 a；明细用 diag_last 取', a: '没过的项数', b: '用了多少毫秒'),
    TraceStep(8, 'boot.ready', '可以用了', who: TraceWho.fw, layer: ELayer.firmware, prev: 6, ms: 300, timeoutMs: 10000, user: '背夹启动到一半停住了，长按左键 7 秒强制关机再开', eng: '各模块 boot 没走完，看串口停在哪一行', a: '从通电算起多少毫秒', b: '片内内存还剩多少 KB', see: ['mem.heap']),
  ]),
  TraceChain('bind', '配对绑定', '从点「添加背夹」到绑好、第一次同步完。', [
    TraceStep(1, 'bind.open', '点了添加背夹', who: TraceWho.app, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '在 App 里点「添加背夹」', eng: '用户没开始'),
    TraceStep(2, 'bind.found', '找到背夹', who: TraceWho.app, layer: ELayer.link, prev: 1, ms: 3000, timeoutMs: 30000, user: '没找到背夹。确认它开着机、屏上有配对码，离手机一米以内', eng: '扫不到绑定服务的广播：背夹没在配对模式，或 C6 没起来', a: '信号 dBm', codes: 'ble', see: ['rf.ble', 'c6.boot']),
    TraceStep(3, 'bind.conn', '蓝牙连上', who: TraceWho.app, layer: ELayer.link, prev: 2, ms: 1500, timeoutMs: 15000, user: '找到了背夹但连不上，关掉手机蓝牙再打开试试', eng: '建链失败，看 a 的原因码', a: '试了几次', codes: 'ble', see: ['rf.ble']),
    TraceStep(4, 'bind.info', '读到设备信息', who: TraceWho.app, layer: ELayer.firmware, prev: 3, ms: 300, timeoutMs: 5000, user: '背夹还没准备好，等几秒再试', eng: 'dev_info 一直回 wait：P4 没把内容交给 C6', a: '读了几次', codes: 'ble', see: ['c6.sdio.echo', 'fac.id']),
    TraceStep(5, 'bind.issue', '云端签发', who: TraceWho.cloud, layer: ELayer.cloud, prev: 4, ms: 300, timeoutMs: 5000, opt: true, user: '服务器没同意这次绑定', eng: '云端核对设备证明并签令牌；没有云端时没有这一步', codes: 'bind'),
    TraceStep(6, 'bind.token', '拿到绑定许可', who: TraceWho.app, layer: ELayer.cloud, prev: 4, ms: 800, timeoutMs: 15000, user: '没拿到绑定许可，检查手机网络后再试', eng: '云端没签出令牌，或本机签发方没建好', a: '谁签的：1 云端 2 这台手机', codes: 'svc'),
    TraceStep(7, 'bind.num', '屏上显示配对码', who: TraceWho.fw, layer: ELayer.firmware, prev: 6, ms: 800, timeoutMs: 10000, opt: true, user: '背夹上没显示配对码，重启背夹再来一次', eng: '没收到 NUMCMP，或界面没切到配对页'),
    TraceStep(8, 'bind.pair', '两边都点了配对', who: TraceWho.app, layer: ELayer.user, prev: 6, ms: 8000, timeoutMs: 35000, user: '配对没完成。30 秒内，手机和背夹上都要确认', eng: '加密没建立，或没经过数字比对', codes: 'ble'),
    TraceStep(9, 'bind.verify', '背夹验过许可', who: TraceWho.fw, layer: ELayer.firmware, prev: 8, ms: 300, timeoutMs: 5000, opt: true, user: '背夹没接受这次绑定，再来一次', eng: 'docs/02 §5.4 的六步检查，哪一步没过看原因码', codes: 'bind'),
    TraceStep(10, 'bind.ok', '收到背夹的证明', who: TraceWho.app, layer: ELayer.firmware, prev: 8, ms: 600, timeoutMs: 12000, user: '背夹没接受这次绑定，再来一次', eng: '没等到 bind_evt OK，或证明验不过', codes: 'bind'),
    TraceStep(11, 'bind.commit', '两边都记下了', who: TraceWho.app, layer: ELayer.link, prev: 10, ms: 800, timeoutMs: 15000, user: '差最后一步没记下，靠近一点再来一次', eng: 'commit 没回；背夹 10 分钟后会自己作废这次绑定', codes: 'bind', see: ['nvs.open']),
    TraceStep(12, 'bind.done', '第一次同步完', who: TraceWho.app, layer: ELayer.app, prev: 11, ms: 3000, timeoutMs: 30000, user: '绑好了，但还没同步上，把 App 留在前台等几秒', eng: '绑定后的会话没走完，接着看 session 链', a: '从点添加算起多少毫秒', codes: 'clip'),
  ]),
  TraceChain('session', '连上到能用', '每次连上背夹都走一遍：认人、对时、补齐。', [
    TraceStep(1, 'sess.conn', '线路连上', who: TraceWho.app, layer: ELayer.link, ms: 0, timeoutMs: 0, user: '还没连上背夹', eng: '没有连接', a: '哪种线路：1 蓝牙 2 局域网 3 USB 4 模拟器', codes: 'ble'),
    TraceStep(2, 'sess.info', '读到设备信息', who: TraceWho.app, layer: ELayer.firmware, prev: 1, ms: 300, timeoutMs: 5000, user: '背夹还没准备好，等几秒会自动重试', eng: 'dev_info 一直回 wait：P4 没起来或没把内容交给 C6', a: '读了几次', codes: 'ble', see: ['c6.sdio.echo', 'c6.fw']),
    TraceStep(3, 'sess.enc', '加密好了', who: TraceWho.app, layer: ELayer.link, prev: 2, ms: 600, timeoutMs: 15000, user: '蓝牙配对信息对不上了。在手机蓝牙设置里「忽略」PISEN，再回 App 重新连', eng: '加密失败，多半是一边删过配对', a: '一帧多少字节', codes: 'ble'),
    TraceStep(4, 'sess.hello', '背夹应了', who: TraceWho.app, layer: ELayer.firmware, prev: 3, ms: 300, timeoutMs: 10000, user: '背夹没回应，重启背夹再试', eng: 'hello 没应答：订阅没成功，或核心线程卡住', codes: 'clip'),
    TraceStep(5, 'sess.auth', '互相认出来', who: TraceWho.app, layer: ELayer.config, prev: 4, ms: 300, timeoutMs: 10000, user: '手机和背夹对不上号了，需要重新绑定', eng: 'bind_key 不一致：App 重装过丢了钥匙，或背夹清过', codes: 'clip', see: ['conn.session']),
    TraceStep(6, 'sess.time', '对好时间', who: TraceWho.app, layer: ELayer.firmware, prev: 5, ms: 100, timeoutMs: 10000, user: '没给背夹对上时间，到点提醒可能不准', eng: 'time_set 没应答', codes: 'clip', see: ['conn.time', 'clk.src']),
    TraceStep(7, 'sess.state', '收到背夹状态', who: TraceWho.app, layer: ELayer.firmware, prev: 6, ms: 500, timeoutMs: 10000, user: '背夹没报状态，重启背夹再试', eng: 'state 没推上来，后面不知道要补哪些', codes: 'clip'),
    TraceStep(8, 'sess.sync', '日程待办补齐', who: TraceWho.app, layer: ELayer.link, prev: 7, ms: 2000, timeoutMs: 60000, user: '连上了，但日程和待办还没同步完，靠近一点', eng: '按 revs 补发没发完，看信号和丢包', a: '补了几批', b: '多少字节', codes: 'clip', see: ['conn.rssi', 'conn.tput']),
    TraceStep(9, 'sess.outbox', '背夹攒的都发完', who: TraceWho.fw, layer: ELayer.link, prev: 8, ms: 1000, timeoutMs: 30000, opt: true, user: '背夹上攒的改动还没传完', eng: '发件箱没倒空，手机没回确认', a: '补发了几条'),
    TraceStep(10, 'sess.ready', '可以用了', who: TraceWho.app, layer: ELayer.app, prev: 8, ms: 100, timeoutMs: 5000, user: '连上了但没准备好，把 App 切到前台', eng: 'App 自己的收尾没走完，多半被系统冻住', a: '从连上算起多少毫秒'),
  ]),
  TraceChain('relink', '断线重连', '从断开到重新连上。连上以后的认人和同步看「连上到能用」。', [
    TraceStep(1, 'relink.lost', '断开了', who: TraceWho.app, layer: ELayer.link, ms: 0, timeoutMs: 0, user: '背夹断开了', eng: '起点', a: '系统给的断开原因', b: '断开前的信号 dBm'),
    TraceStep(2, 'relink.adv', '背夹开始等手机', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 200, timeoutMs: 3000, opt: true, user: '背夹没在等手机，重启背夹', eng: '断开后广播没重新开', a: '断开原因（HCI 码）', see: ['c6.boot']),
    TraceStep(3, 'relink.seen', '又找到背夹', who: TraceWho.app, layer: ELayer.link, prev: 1, ms: 5000, timeoutMs: 0, user: '背夹不在附近或关着机，靠近会自动连上', eng: '系统后台还没回调；也可能被用户在蓝牙设置里忽略过', a: '信号 dBm'),
    TraceStep(4, 'relink.ok', '重新连上', who: TraceWho.app, layer: ELayer.link, prev: 3, ms: 1500, timeoutMs: 30000, user: '看到背夹了但连不上，关掉手机蓝牙再打开', eng: '建链或加密失败，看原因码', a: '断了多少秒', b: '试了几次', codes: 'ble', see: ['rf.ble']),
  ]),
  TraceChain('ptt', '按住说话', '从按下 AI 键到屏上出结果。按下就开麦，开头不丢。录音时按住说的备注也走这条：它不用大模型，`ptt.think` 直接打成功，不然会被说成断在「想」；没连手机时说的，连上后用 `mark_put` 写回，也算 `ptt.reply`。', [
    TraceStep(1, 'ptt.down', '按下 AI 键', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '按住 AI 键说话', eng: '起点', a: '手机连着没有：1 连着 0 没连', see: ['key.ai']),
    TraceStep(2, 'ptt.mic', '麦开了', who: TraceWho.fw, layer: ELayer.hardware, prev: 1, ms: 100, timeoutMs: 2000, user: '背夹的麦克风没打开，重启背夹再试', eng: '采集没起来，或四路全是 0', codes: 'pn', see: ['mic.alive', 'mic.ch1.noise']),
    TraceStep(3, 'ptt.short', '说得太短', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 500, timeoutMs: 2000, opt: true, end: true, user: '按得太短没听清，按住说完再松手', eng: '短于 1.2 秒，没往手机送', a: '按了多少毫秒'),
    TraceStep(4, 'ptt.save', '没连手机，先记下', who: TraceWho.fw, layer: ELayer.link, prev: 2, ms: 5000, timeoutMs: 65000, opt: true, end: true, user: '手机没连着，这句话先记下了，连上后会问你要不要办', eng: '存进片内闪存，最多 3 条；连上后出一张 resume 卡', a: '现在存着几条', codes: 'pn'),
    TraceStep(5, 'ptt.begin', '开始往手机送', who: TraceWho.fw, layer: ELayer.link, prev: 2, ms: 500, timeoutMs: 3000, user: '声音没送出去，靠近手机再说一次', eng: 'ai_begin 没发出去：没会话，或发送队列满', codes: 'pn', see: ['conn.phone', 'conn.session']),
    TraceStep(6, 'ptt.end', '松手，送完了', who: TraceWho.fw, layer: ELayer.link, prev: 5, ms: 4000, timeoutMs: 65000, opt: true, user: '声音还没送完', eng: '最后一包没送完，看 b 和信号', a: '说了多少毫秒', b: '丢了几包'),
    TraceStep(7, 'ptt.recv', '手机收齐声音', who: TraceWho.app, layer: ELayer.link, prev: 5, ms: 4500, timeoutMs: 70000, user: '声音没传到手机，靠近一点再说一次', eng: '没收到 ai_end 或中间断开', a: '多少毫秒', b: '缺了几包', codes: 'clip', see: ['conn.rssi', 'conn.tput']),
    TraceStep(8, 'ptt.stt', '听懂了', who: TraceWho.app, layer: ELayer.cloud, prev: 7, ms: 1500, timeoutMs: 15000, user: '没听清，或语音识别没回应，再说一次', eng: '语音识别没返回；b = 0 是有声音没识别出字，先看缺包和麦', a: '用了多少毫秒', b: '识别出多少个字', codes: 'svc'),
    TraceStep(9, 'ptt.think', '想好了', who: TraceWho.app, layer: ELayer.cloud, prev: 8, ms: 2500, timeoutMs: 20000, user: 'AI 没想出来，过一会儿再试', eng: '大模型没返回，或返回看不懂', a: '用了多少毫秒', b: '用了几个工具', codes: 'svc'),
    TraceStep(10, 'ptt.reply', '结果送回背夹', who: TraceWho.app, layer: ELayer.link, prev: 9, ms: 200, timeoutMs: 10000, user: '结果没送到背夹，在手机上能看到', eng: 'ai_put 没应答', codes: 'clip'),
    TraceStep(11, 'ptt.show', '屏上显示结果', who: TraceWho.fw, layer: ELayer.firmware, prev: 10, ms: 200, timeoutMs: 3000, user: '结果在手机上能看到，背夹上没显示出来', eng: '收到 ai_put 却没出弹层：用户已经走开，或页面主人没接', a: '从松手算起多少毫秒'),
  ]),
  TraceChain('say', '朗读回复', 'AI 说话从合成到背夹喇叭放完。安静、录音中不朗读，不算断。', [
    TraceStep(1, 'say.ask', '要读出来', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: '没有要读的内容', eng: '起点', a: '多少个字'),
    TraceStep(2, 'say.tts', '合成好声音', who: TraceWho.app, layer: ELayer.cloud, prev: 1, ms: 1500, timeoutMs: 10000, user: '语音合成没回应，文字在屏上能看', eng: '合成接口没返回第一包', a: '用了多少毫秒', b: '多少毫秒的声音', codes: 'svc'),
    TraceStep(3, 'say.begin', '开始往背夹送', who: TraceWho.app, layer: ELayer.link, prev: 2, ms: 200, timeoutMs: 10000, user: '声音没送到背夹，靠近一点', eng: 'play_begin 没应答，或背夹说现在不能出声', codes: 'clip'),
    TraceStep(4, 'say.play', '喇叭响了', who: TraceWho.fw, layer: ELayer.hardware, prev: 3, ms: 300, timeoutMs: 5000, user: '背夹的喇叭没响，跑一次声音自检', eng: '解码或功放没起来', a: '收到第一包后多少毫秒出声', codes: 'pn', see: ['spk.loop', 'spk.hear']),
    TraceStep(5, 'say.done', '放完了', who: TraceWho.fw, layer: ELayer.link, prev: 4, ms: 5000, timeoutMs: 120000, user: '读到一半停了，靠近手机再听一次', eng: '后面的声音没送到，或被打断', a: '放了多少毫秒', b: '中间断了几次', codes: 'pn'),
  ]),
  TraceChain('card', '推送卡', '从手机生成一张卡，到用户在背夹上拍板。时间没到、正在录音、勿扰时卡会等着，不算断。', [
    TraceStep(1, 'card.make', '生成一张卡', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: '还没有要提醒的事', eng: '起点，s = 卡编号', a: '卡的种类，见协议 card_kind'),
    TraceStep(2, 'card.put', '送到背夹', who: TraceWho.app, layer: ELayer.link, prev: 1, ms: 300, timeoutMs: 10000, user: '提醒没送到背夹，靠近一点会自动重试', eng: 'card_put 没应答，或背夹说存不下', codes: 'clip'),
    TraceStep(3, 'card.recv', '背夹存下', who: TraceWho.fw, layer: ELayer.firmware, prev: 2, ms: 100, timeoutMs: 2000, opt: true, user: '背夹没存住这张卡', eng: '卡满了或写小盘失败', a: '现在排着几张', codes: 'pn', see: ['data.rw']),
    TraceStep(4, 'card.show', '弹出来提醒', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 1000, timeoutMs: 0, user: '还没到提醒的时候，或背夹正在录音、勿扰', eng: 'show_at 没到、pn_quiet 为真，或没对过时', a: '怎么提醒的：0 只更新主页 1 亮屏 2 弹出', b: '因为安静晚了多少秒', see: ['conn.time']),
    TraceStep(5, 'card.skip', '不办或先放着', who: TraceWho.app, layer: ELayer.user, prev: 4, ms: 5000, timeoutMs: 0, opt: true, end: true, user: '你选了先不办', eng: 'card_ack 的 no、later、expire', a: '1 不办 2 先放着 3 过期了'),
    TraceStep(6, 'card.yes', '按了「办」', who: TraceWho.app, layer: ELayer.user, prev: 4, ms: 5000, timeoutMs: 0, user: '卡在背夹上，等你按一下', eng: 'card_ack(yes) 还没到；断线时会留着补发', a: '怎么按的，见协议 via'),
    TraceStep(7, 'card.done', '办完了', who: TraceWho.app, layer: ELayer.app, prev: 6, ms: 3000, timeoutMs: 20000, user: '你按了「办」，但手机没办成，去手机上看看', eng: '动作没有结果。入会、打车、比价各有自己的链，接着看那一条', codes: 'svc'),
  ]),
  TraceChain('join', '一键入会', '从按「入会」到手机上打开会议软件。背夹只说「已在手机上打开」，人有没有进去要另外查。', [
    TraceStep(1, 'join.do', '按了「入会」', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '在背夹上按「入会」', eng: '起点，推 act_do'),
    TraceStep(2, 'join.recv', '手机收到', who: TraceWho.app, layer: ELayer.link, prev: 1, ms: 200, timeoutMs: 10000, user: '手机没收到，看看背夹还连着没有', eng: 'act_do 没到，或 App 被系统冻住', see: ['conn.phone', 'conn.rtt']),
    TraceStep(3, 'join.open', '打开会议软件', who: TraceWho.app, layer: ELayer.config, prev: 2, ms: 1500, timeoutMs: 10000, user: '会议没打开。看手机上有没有通知，点它进会；没装钉钉要先装', eng: '跳转失败：没装，或 iPhone 上 App 在后台打不开别的软件，只能发通知', a: '哪个软件：1 钉钉 2 其他', codes: 'svc'),
    TraceStep(4, 'join.put', '告诉背夹进展', who: TraceWho.app, layer: ELayer.link, prev: 3, ms: 100, timeoutMs: 10000, user: '手机上已经打开了，背夹没收到消息', eng: 'act_put 没应答', codes: 'clip'),
    TraceStep(5, 'join.in', '确认人已进会', who: TraceWho.app, layer: ELayer.cloud, prev: 4, ms: 10000, timeoutMs: 60000, opt: true, user: '不确定有没有进会，去手机上看看', eng: '查参会名单，不是每种账号都查得到', a: '用了多少毫秒', b: '查到没有：1 在会里 0 不在', codes: 'svc'),
    TraceStep(6, 'join.show', '背夹显示已打开', who: TraceWho.fw, layer: ELayer.firmware, prev: 4, ms: 200, timeoutMs: 3000, user: '手机上已经打开了，背夹上没显示', eng: '收到 act_put 没更新弹层'),
  ]),
  TraceChain('ride', '打车', '从开始叫车到行程结束。下单只发一次，没回音先查单，绝不自动重来。', [
    TraceStep(1, 'ride.ask', '开始叫车', who: TraceWho.app, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '还没开始叫车', eng: '起点', a: '从哪来：1 推送卡 2 说话 3 手机上'),
    TraceStep(2, 'ride.from', '拿到上车点', who: TraceWho.app, layer: ELayer.config, prev: 1, ms: 2000, timeoutMs: 15000, user: '拿不到你的位置，去手机设置里允许 App 用定位', eng: '没授权、在室内定不到，或反查地点失败', a: '用了多少毫秒', b: '定位误差多少米', codes: 'svc'),
    TraceStep(3, 'ride.quote', '估价回来', who: TraceWho.app, layer: ELayer.cloud, prev: 2, ms: 2000, timeoutMs: 12000, user: '打车平台没报价，过一会儿再试', eng: '估价接口没返回，或这个城市没开通', a: '用了多少毫秒', b: '有几种车', codes: 'svc'),
    TraceStep(4, 'ride.put', '送到背夹', who: TraceWho.app, layer: ELayer.link, prev: 3, ms: 200, timeoutMs: 10000, user: '报价没送到背夹，在手机上能看到', eng: 'ride_put 没应答', codes: 'clip'),
    TraceStep(5, 'ride.yes', '你按了确认', who: TraceWho.app, layer: ELayer.user, prev: 4, ms: 8000, timeoutMs: 0, user: '等你在背夹上确认叫车', eng: 'act_do(confirmed) 还没到'),
    TraceStep(6, 'ride.order', '下单', who: TraceWho.app, layer: ELayer.cloud, prev: 5, ms: 3000, timeoutMs: 15000, user: '叫车没有回音。先去手机上看看有没有订单，别急着再叫一次', eng: '下单接口没返回，结果不明；不许重发，走查单', a: '用了多少毫秒', codes: 'svc'),
    TraceStep(7, 'ride.check', '查有没有订单', who: TraceWho.app, layer: ELayer.cloud, prev: 6, ms: 1000, timeoutMs: 10000, opt: true, user: '没查清有没有订单，去手机上看看', eng: '不带订单号查未完成的单。查到了就补打一次 ride.order 成功', a: '用了多少毫秒', b: '查到几单', codes: 'svc'),
    TraceStep(8, 'ride.match', '有司机接单', who: TraceWho.app, layer: ELayer.cloud, prev: 6, ms: 30000, timeoutMs: 0, user: '还在找车', eng: '有司机接单才打成功；连着几次查不到才打失败。平时查一次用 ride.poll', a: '还有几分钟到', codes: 'svc'),
    TraceStep(9, 'ride.cancel', '取消了', who: TraceWho.app, layer: ELayer.user, prev: 6, ms: 3000, timeoutMs: 0, opt: true, end: true, user: '这一单取消了', eng: 'b 看谁取消的', a: '用了多少毫秒', b: '谁取消的：1 你 2 司机 3 平台', codes: 'svc'),
    TraceStep(10, 'ride.arrive', '车到了', who: TraceWho.app, layer: ELayer.cloud, prev: 8, ms: 300000, timeoutMs: 0, user: '车还在路上', eng: '同 ride.match', codes: 'svc'),
    TraceStep(11, 'ride.done', '行程结束', who: TraceWho.app, layer: ELayer.cloud, prev: 10, ms: 1200000, timeoutMs: 0, user: '还在行程中', eng: '完成或待付款才打；别的同 ride.match', codes: 'svc'),
  ]),
  TraceChain('price', '比价', '从问价到在手机上打开选中的那一家。只比价和跳转，不代付款。', [
    TraceStep(1, 'price.ask', '开始比价', who: TraceWho.app, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '还没开始比价', eng: '起点', a: '要问几家'),
    TraceStep(2, 'price.relay', '云端代查', who: TraceWho.cloud, layer: ELayer.cloud, prev: 1, ms: 3000, timeoutMs: 12000, opt: true, user: '有一家没查到', eng: '飞猪、同程要经云端中转；没有云端时没有这一步', a: '用了多少毫秒', b: '第几家', c: '几条结果', codes: 'svc'),
    TraceStep(3, 'price.one', '有一家回来了', who: TraceWho.app, layer: ELayer.cloud, prev: 1, ms: 3000, timeoutMs: 12000, opt: true, user: '有一家没查到', eng: '一家一条，几家同时查', a: '用了多少毫秒', b: '第几家', c: '几条结果', codes: 'svc'),
    TraceStep(4, 'price.query', '各家都回来了', who: TraceWho.app, layer: ELayer.cloud, prev: 1, ms: 4000, timeoutMs: 20000, user: '几家都没查到，过一会儿再试', eng: '有一家成功就算 ok，没回的家数看 b。每一家单独的结果看 price.one', a: '几家有结果', b: '几家没回', codes: 'svc'),
    TraceStep(5, 'price.put', '送到背夹', who: TraceWho.app, layer: ELayer.link, prev: 4, ms: 200, timeoutMs: 10000, user: '结果没送到背夹，在手机上能看到', eng: 'price_put 没应答', codes: 'clip'),
    TraceStep(6, 'price.show', '屏上显示', who: TraceWho.fw, layer: ELayer.firmware, prev: 5, ms: 200, timeoutMs: 3000, user: '结果在手机上能看到，背夹上没显示出来', eng: '收到 price_put 没出弹层'),
    TraceStep(7, 'price.pick', '你选了一个', who: TraceWho.app, layer: ELayer.user, prev: 6, ms: 8000, timeoutMs: 0, user: '等你在背夹上选一个', eng: 'act_do 还没到', a: '第几个'),
    TraceStep(8, 'price.open', '在手机上打开', who: TraceWho.app, layer: ELayer.config, prev: 7, ms: 1500, timeoutMs: 10000, user: '手机上没打开，看看有没有通知；没装这家的软件会用网页打开', eng: '跳转失败，或 App 在后台', codes: 'svc'),
  ]),
  TraceChain('rec', '听记', '从开麦到待办：开麦 → 编码 → 落盘 → 封段 → 传到手机 → 转文字 → 整理 → 待办。录音时手机不在也能录，所以「取到一段」「转好一段」是可选的；停了以后必须全部收齐。', [
    TraceStep(1, 'rec.start', '开始录', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '录音没开始：电量太低、存满了，或正在通话', eng: 'pn_rec_start 没放行，看原因码', a: '怎么开始的：1 左键 2 屏上 3 手机', codes: 'pn', see: ['sd.mount', 'sd.free', 'pwr.vbat']),
    TraceStep(2, 'rec.mic', '开麦', who: TraceWho.fw, layer: ELayer.hardware, prev: 1, ms: 200, timeoutMs: 3000, user: '背夹的麦克风没打开，重启背夹再试', eng: '采集没起来，或四路全是 0', a: '几路有声音', codes: 'pn', see: ['mic.alive', 'mic.pair12', 'mic.pair34']),
    TraceStep(3, 'rec.enc', '编码出第一包', who: TraceWho.fw, layer: ELayer.firmware, prev: 2, ms: 200, timeoutMs: 3000, user: '背夹录音出错了，重启背夹再试', eng: 'Opus 编码器没建起来或跑不过来', codes: 'pn', see: ['mem.heap', 'mic.drop']),
    TraceStep(4, 'rec.disk', '第一次落盘', who: TraceWho.fw, layer: ELayer.hardware, prev: 3, ms: 2500, timeoutMs: 8000, user: '录音存不进去，停下来再录一次；还不行就跑一次存储自检', eng: '录音盘没上电、没挂上，或写失败', a: '写和同步用了多少毫秒', codes: 'pn', see: ['sd.mount', 'sd.rw', 'sd.sync']),
    TraceStep(5, 'rec.seal', '封好一段', who: TraceWho.fw, layer: ELayer.firmware, prev: 4, ms: 60000, timeoutMs: 0, user: '录音存盘出了问题，停下来再录一次', eng: '段没封口：写盘线程卡住，或改名失败', a: '第几段', b: '多少字节', codes: 'pn', see: ['sd.rw', 'sd.fs']),
    TraceStep(6, 'rec.fetch', '手机取到一段', who: TraceWho.app, layer: ELayer.link, prev: 5, ms: 5000, timeoutMs: 60000, opt: true, user: '有一段还没传到手机，会自动重试', eng: 'file_open 或校验失败；细节看 xfer 链', a: '第几段', b: '速度 KB/s', c: '试了几次', codes: 'clip', see: ['conn.tput']),
    TraceStep(7, 'rec.stt', '转好一段', who: TraceWho.app, layer: ELayer.cloud, prev: 6, ms: 8000, timeoutMs: 120000, opt: true, user: '有一段没转成文字，会自动重试', eng: '转写接口失败；这一段会重排', a: '用了多少毫秒', b: '第几段', c: '多少个字', codes: 'svc'),
    TraceStep(8, 'rec.cancel', '不要了', who: TraceWho.fw, layer: ELayer.user, prev: 1, ms: 1000, timeoutMs: 0, opt: true, end: true, user: '这段录音你没有保留', eng: 'rec_ctl(cancel) 或太短'),
    TraceStep(9, 'rec.stop', '停下并存好', who: TraceWho.fw, layer: ELayer.user, prev: 1, ms: 0, timeoutMs: 0, user: '还在录音', eng: '最后一段封口、元数据写完、5 秒撤销期过了才打', a: '一共多少秒', b: '一共几段', codes: 'pn', see: ['sd.rw']),
    TraceStep(10, 'rec.got', '声音全部到手机', who: TraceWho.app, layer: ELayer.link, prev: 9, ms: 10000, timeoutMs: 180000, user: '录音还在背夹里，没传完。让背夹靠近手机，会自动接着传', eng: '对着 rec_get 看缺哪几段；连着却不动，看 xfer 链', a: '几段', b: '多少 KB', codes: 'clip', see: ['conn.phone', 'conn.tput', 'sd.fs']),
    TraceStep(11, 'rec.text', '全部转成文字', who: TraceWho.app, layer: ELayer.cloud, prev: 10, ms: 10000, timeoutMs: 300000, user: '语音转文字没回应，过一会儿会自动重试', eng: '每一段单独的结果看 rec.stt；字数是 0 先听原声，再看麦', a: '多少个字', b: '几段没转成', codes: 'svc'),
    TraceStep(12, 'rec.sum', '整理好了', who: TraceWho.app, layer: ELayer.cloud, prev: 11, ms: 15000, timeoutMs: 120000, user: '整理没做完，文字稿在手机上能看，可以点「重新整理」', eng: '大模型没返回，或返回看不懂', a: '用了多少毫秒', b: '几句要点', codes: 'svc'),
    TraceStep(13, 'rec.todo', '待办提出来', who: TraceWho.app, layer: ELayer.app, prev: 12, ms: 500, timeoutMs: 20000, user: '整理好了，待办没提出来，可以自己加', eng: '写进待办主库失败', a: '几条待办'),
    TraceStep(14, 'rec.show', '纪要到背夹', who: TraceWho.app, layer: ELayer.link, prev: 13, ms: 1000, timeoutMs: 60000, user: '纪要在手机上能看，背夹连上后会自动更新', eng: 'minutes_put 没应答，或背夹说存不下', codes: 'clip', see: ['conn.phone', 'data.rw']),
  ]),
  TraceChain('todo', '待办同步', '在背夹上改一条待办，到手机合并、再送回来。手机上改的走「连上到能用」里的补齐。', [
    TraceStep(1, 'todo.edit', '改了一条', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '没有改动', eng: '起点', a: '改了什么：1 完成 2 推迟 3 新建 4 删除 5 改时间'),
    TraceStep(2, 'todo.save', '背夹存下', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 50, timeoutMs: 3000, user: '背夹没存住这次改动，再点一次', eng: '写小盘或发件箱失败', codes: 'pn', see: ['data.rw', 'nvs.open']),
    TraceStep(3, 'todo.recv', '手机收到', who: TraceWho.app, layer: ELayer.link, prev: 2, ms: 500, timeoutMs: 30000, user: '改动先存在背夹上，连上手机会自动同步', eng: 'todo_op 没到，看背夹连着没有', see: ['conn.phone', 'conn.rtt']),
    TraceStep(4, 'todo.merge', '合并好了', who: TraceWho.app, layer: ELayer.app, prev: 3, ms: 100, timeoutMs: 5000, user: '手机没合并好，打开 App 看一下', eng: '合并规则或写库失败，样本见 fixtures/todo_merge.json', a: '几处两边都改过'),
    TraceStep(5, 'todo.cloud', '写回外部待办', who: TraceWho.app, layer: ELayer.cloud, prev: 4, ms: 1000, timeoutMs: 20000, opt: true, user: '钉钉里的待办没更新，过一会儿会再试', eng: '外部待办接口失败，排队重试', a: '用了多少毫秒', codes: 'svc'),
    TraceStep(6, 'todo.back', '结果送回背夹', who: TraceWho.app, layer: ELayer.link, prev: 4, ms: 300, timeoutMs: 10000, user: '背夹上的待办还是旧的，靠近一点会自动更新', eng: 'todo_sync 没应答', a: '第几版', codes: 'clip'),
  ]),
  TraceChain('cal', '日程同步', '从拉日程到背夹存好、排好提醒。到点有没有响看单点 `alarm.fire`。', [
    TraceStep(1, 'cal.pull', '开始拉日程', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: '还没开始同步日程', eng: '起点', a: '几个来源'),
    TraceStep(2, 'cal.one', '拉到一个来源', who: TraceWho.app, layer: ELayer.cloud, prev: 1, ms: 2000, timeoutMs: 22000, opt: true, user: '有一个日历没拉到，检查网络和日历授权', eng: '一个来源一条', a: '用了多少毫秒', b: '第几个来源：1 钉钉 2 手机日历', c: '几条', codes: 'svc'),
    TraceStep(3, 'cal.got', '日程拉到了', who: TraceWho.app, layer: ELayer.cloud, prev: 1, ms: 2000, timeoutMs: 22000, user: '日程没拉到，检查网络和日历授权', eng: '有一个来源拉到就算 ok。每个来源单独的结果看 cal.one', a: '几条', b: '几个来源没拉到', codes: 'svc'),
    TraceStep(4, 'cal.send', '发给背夹', who: TraceWho.app, layer: ELayer.link, prev: 3, ms: 500, timeoutMs: 20000, user: '日程没送到背夹，靠近一点会自动重试', eng: 'cal_sync 没应答，或一批太大被拒', a: '几批', codes: 'clip'),
    TraceStep(5, 'cal.store', '背夹存好、排好提醒', who: TraceWho.fw, layer: ELayer.firmware, prev: 4, ms: 200, timeoutMs: 5000, user: '背夹没存住日程，重启背夹再同步一次', eng: '写小盘失败，或没对过时排不了提醒', a: '几条', b: '离下一次提醒多少秒', codes: 'pn', see: ['data.rw', 'conn.time']),
  ]),
  TraceChain('xfer', '传文件', '手机从背夹取一个文件（录音、日志、死机转储）。升级包反方向走，看「升级」。同时传两个时，背夹打的点分不清是哪一个，以手机的点和 `a` 里的传输编号为准。', [
    TraceStep(1, 'xfer.open', '要一个文件', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: '没有在传文件', eng: '起点', a: '来源，见协议 xfer_src', b: '从第几 KB 开始'),
    TraceStep(2, 'xfer.start', '背夹打开文件', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 300, timeoutMs: 10000, user: '背夹打不开这个文件，可能已经清理掉了', eng: '文件不在、盘没挂上，或两个传输都占着', a: '传输编号', b: '多少 KB', codes: 'pn', see: ['sd.mount', 'sd.fs']),
    TraceStep(3, 'xfer.first', '第一块到了', who: TraceWho.app, layer: ELayer.link, prev: 2, ms: 300, timeoutMs: 10000, user: '文件没传过来，靠近一点会自动重试', eng: '背夹打开了却没发出来：发送额度为 0，或大数据通道没订阅', a: '传输编号', codes: 'clip', see: ['c6.drop', 'conn.rssi']),
    TraceStep(4, 'xfer.half', '断过，接着传', who: TraceWho.app, layer: ELayer.link, prev: 3, ms: 5000, timeoutMs: 60000, opt: true, user: '传到一半断了，正在接着传', eng: '重新 file_open 带 off', a: '传输编号', b: '从第几 KB 接'),
    TraceStep(5, 'xfer.last', '最后一块到了', who: TraceWho.app, layer: ELayer.link, prev: 3, ms: 10000, timeoutMs: 600000, user: '传得太慢或停住了，让背夹靠近手机', eng: '窗口不再前进：看 xfer_ack 和 c6.drop', a: '传输编号', b: '速度 KB/s', c: '断过几次', codes: 'clip', see: ['conn.tput', 'conn.rssi']),
    TraceStep(6, 'xfer.crc', '校验对上', who: TraceWho.app, layer: ELayer.link, prev: 5, ms: 100, timeoutMs: 10000, user: '传过来的内容不完整，会自动重传', eng: 'CRC-32 对不上，从上一个对得上的位置重来', a: '传输编号', codes: 'clip', see: ['sd.rw', 'c6.sdio.echo']),
  ]),
  TraceChain('ring', '来电提醒', '从背夹知道有来电到来电结束。背夹一点反应都没有时这条链是空的：iPhone 查 `conn.ancs`，安卓查单点 `ring.sent`。', [
    TraceStep(1, 'ring.in', '知道有来电', who: TraceWho.fw, layer: ELayer.config, ms: 0, timeoutMs: 0, user: '没有来电', eng: '起点', a: '从哪来：1 iPhone 通知 2 手机 App 3 模拟', see: ['conn.ancs', 'conn.phone']),
    TraceStep(2, 'ring.show', '来电屏出来', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 300, timeoutMs: 3000, user: '来电没显示出来，重启背夹再试', eng: '没切到通话页，或屏没亮', a: '从知道算起多少毫秒', see: ['tp.id', 'disp.bars']),
    TraceStep(3, 'ring.name', '来电人补上', who: TraceWho.fw, layer: ELayer.link, prev: 2, ms: 1000, timeoutMs: 5000, opt: true, user: '没拿到来电人是谁', eng: 'ANCS 控制点没回属性，或安卓没读通讯录的权限', codes: 'pn'),
    TraceStep(4, 'ring.buzz', '振动', who: TraceWho.fw, layer: ELayer.hardware, prev: 3, ms: 100, timeoutMs: 2000, opt: true, user: '来电没振动', eng: '勿扰、夜间只亮屏不振，属正常', codes: 'pn', see: ['motor.run']),
    TraceStep(5, 'ring.key', '你按了键', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 5000, timeoutMs: 0, opt: true, user: '等你按键', eng: '可以不按', a: '1 接听 2 拒接 3 转给 AI 4 静音'),
    TraceStep(6, 'ring.act', '手机照办了', who: TraceWho.fw, layer: ELayer.link, prev: 5, ms: 500, timeoutMs: 10000, opt: true, user: '手机没照办，直接在手机上接', eng: 'iPhone 回 ANCS 动作失败，或 App 没回 call_put', codes: 'pn', see: ['conn.ancs', 'conn.rtt']),
    TraceStep(7, 'ring.end', '来电结束', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 20000, timeoutMs: 65000, user: '来电早该结束了，背夹没收到消息', eng: '没收到通知移除，60 秒兜底也没走', a: '1 接了 2 拒了 3 对方挂了 4 转给 AI 5 没等到结果', b: '响了多少秒'),
  ]),
  TraceChain('call', '模拟来电对话', 'AI 代接的完整演示：只有电话是假的，听、想、说都是真的。对话里「听到 → 听懂 → 想好 → 说出来」每轮重复打；从第二轮起只有报了失败才判得出断点，光是不回话判不出来。', [
    TraceStep(1, 'call.start', '开始演示', who: TraceWho.app, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '还没开始演示', eng: '起点，s = 通话编号'),
    TraceStep(2, 'call.ring', '背夹响了', who: TraceWho.fw, layer: ELayer.link, prev: 1, ms: 500, timeoutMs: 10000, user: '背夹没响，看看背夹还连着没有', eng: 'call_put 没到', see: ['conn.phone', 'conn.session']),
    TraceStep(3, 'call.take', '转给 AI 或自己接', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 6000, timeoutMs: 20000, user: '没人接，也没转给 AI', eng: '倒计时没走完，或条件不满足', a: '1 你点了转给 AI 2 倒计时到了 3 你自己接'),
    TraceStep(4, 'call.greet', 'AI 说开场白', who: TraceWho.app, layer: ELayer.cloud, prev: 3, ms: 1500, timeoutMs: 10000, user: 'AI 没开口，检查网络和语音服务', eng: '开场白合成没返回', a: '用了多少毫秒', codes: 'svc'),
    TraceStep(5, 'call.hear', '听到对方说话', who: TraceWho.app, layer: ELayer.user, prev: 4, ms: 3000, timeoutMs: 0, user: '等对方说话', eng: '没收到有人声的声音；一直没有就查麦和上行', a: '第几轮', b: '多少毫秒', codes: 'clip', see: ['mic.alive', 'conn.tput']),
    TraceStep(6, 'call.asr', '听懂了', who: TraceWho.app, layer: ELayer.cloud, prev: 5, ms: 1000, timeoutMs: 10000, user: '没听懂，语音识别没回应', eng: '语音识别没返回', a: '用了多少毫秒', b: '第几轮', codes: 'svc'),
    TraceStep(7, 'call.llm', '想好怎么回', who: TraceWho.app, layer: ELayer.cloud, prev: 6, ms: 1500, timeoutMs: 10000, user: 'AI 没想好，过一会儿再试', eng: '大模型没返回', a: '用了多少毫秒', b: '第几轮', codes: 'svc'),
    TraceStep(8, 'call.tts', '说出来', who: TraceWho.app, layer: ELayer.cloud, prev: 7, ms: 1000, timeoutMs: 10000, user: 'AI 没说出来，语音合成没回应', eng: '合成没返回', a: '用了多少毫秒', b: '第几轮', codes: 'svc'),
    TraceStep(9, 'call.play', '喇叭放出来', who: TraceWho.fw, layer: ELayer.hardware, prev: 8, ms: 300, timeoutMs: 5000, opt: true, user: '背夹的喇叭没响，跑一次声音自检', eng: '没选在背夹上听时没有这一步', codes: 'pn', see: ['spk.loop', 'spk.hear']),
    TraceStep(10, 'call.end', '挂断', who: TraceWho.app, layer: ELayer.user, prev: 8, ms: 30000, timeoutMs: 0, user: '还在通话', eng: '看最后一轮停在哪个服务', a: '1 对方挂 2 你挂 3 AI 挂 4 断了', b: '多少秒', c: '几轮'),
    TraceStep(11, 'call.sum', '通话小结好了', who: TraceWho.app, layer: ELayer.cloud, prev: 10, ms: 4000, timeoutMs: 60000, user: '通话小结没整理出来，对话记录在手机上能看', eng: '大模型没返回，会给一条「回电」兜底', a: '用了多少毫秒', b: '几条待办', codes: 'svc'),
    TraceStep(12, 'call.show', '小结到背夹', who: TraceWho.fw, layer: ELayer.link, prev: 11, ms: 500, timeoutMs: 15000, user: '小结在手机上能看，背夹上没显示', eng: 'call_summary 没到或没切到摘要页'),
  ]),
  TraceChain('badge', '名片 NFC', '打开名片，对方手机一碰就打开网页。背夹只知道「有手机靠近」，有没有真的打开要看云端。', [
    TraceStep(1, 'badge.open', '打开名片', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '还没打开名片', eng: '起点', a: '第几张'),
    TraceStep(2, 'badge.tag', '名片写进标签', who: TraceWho.fw, layer: ELayer.hardware, prev: 1, ms: 150, timeoutMs: 3000, user: '碰一碰用不了，让对方扫屏上的二维码', eng: 'NFC 芯片不应答或写不进', a: '多少字节', codes: 'pn', see: ['nfc.tag', 'nfc.rw', 'nfc.format']),
    TraceStep(3, 'badge.near', '有手机靠近', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 5000, timeoutMs: 0, opt: true, user: '让对方把手机贴到背夹背面', eng: 'NFC 的场检测脚没动静', a: '第几次', see: ['nfc.field']),
    TraceStep(4, 'badge.page', '对方打开了网页', who: TraceWho.cloud, layer: ELayer.cloud, prev: 3, ms: 3000, timeoutMs: 60000, opt: true, user: '对方还没打开名片网页', eng: '云端收到页面打开；没有云端时没有这一步', a: '第几次打开'),
    TraceStep(5, 'badge.close', '收起名片', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 30000, timeoutMs: 0, user: '名片正亮着', eng: '在等用户收起', a: '亮了多少秒', b: '碰了几次'),
  ]),
  TraceChain('wifi', '背夹连 Wi-Fi', '从 App 里选好 Wi-Fi 到背夹连上。不配也能用，只是传录音慢。', [
    TraceStep(1, 'wifi.set', '发给背夹', who: TraceWho.app, layer: ELayer.link, ms: 0, timeoutMs: 0, user: '还没给背夹设置 Wi-Fi', eng: '起点，wifi_set 已应答', codes: 'clip'),
    TraceStep(2, 'wifi.save', '背夹存下', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 100, timeoutMs: 5000, user: '背夹没存住，再设置一次', eng: '写设置区失败', a: '存了几个', codes: 'pn', see: ['nvs.open']),
    TraceStep(3, 'wifi.join', '连上路由器', who: TraceWho.fw, layer: ELayer.network, prev: 2, ms: 3000, timeoutMs: 25000, user: '背夹连不上这个 Wi-Fi，靠近路由器再试', eng: '看原因码；背夹只支持 2.4 GHz', a: '信号 dBm', b: '频道', codes: 'wifi', see: ['rf.wifi', 'conn.wifi']),
    TraceStep(4, 'wifi.ip', '路由器给了地址', who: TraceWho.fw, layer: ELayer.network, prev: 3, ms: 1000, timeoutMs: 20000, user: '连上了路由器但没拿到网，重启一下路由器再试', eng: 'DHCP 没回；公共 Wi-Fi 要网页登录的用不了', codes: 'wifi', see: ['conn.gw']),
    TraceStep(5, 'wifi.ok', '手机看到连上了', who: TraceWho.app, layer: ELayer.link, prev: 4, ms: 300, timeoutMs: 10000, user: '背夹连上 Wi-Fi 了，手机还没收到消息', eng: 'wifi_evt 没到', a: '信号 dBm'),
  ]),
  TraceChain('lan', '局域网直传', '手机和背夹在同一个 Wi-Fi 下，大文件走这条快的。走不通会自动改走蓝牙，录音不会丢。', [
    TraceStep(1, 'lan.open', '想走直传', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: '没有在直传', eng: '起点，发 lan_open', a: '要传多少 KB'),
    TraceStep(2, 'lan.listen', '背夹准备好', who: TraceWho.fw, layer: ELayer.network, prev: 1, ms: 2000, timeoutMs: 25000, user: '背夹没连上 Wi-Fi，改走蓝牙，会慢一些', eng: 'Wi-Fi 没起来，或端口开不了', codes: 'pn', see: ['conn.wifi', 'c6.heap']),
    TraceStep(3, 'lan.conn', '手机连上背夹', who: TraceWho.app, layer: ELayer.network, prev: 2, ms: 300, timeoutMs: 12000, user: '手机和背夹不在同一个 Wi-Fi，或路由器不让它们互通；会改走蓝牙', eng: 'TCP 连不上：不同网段、AP 隔离，或 iPhone 没给「本地网络」权限', codes: 'clip', see: ['conn.lan', 'conn.gw']),
    TraceStep(4, 'lan.auth', '认出是绑定的手机', who: TraceWho.fw, layer: ELayer.config, prev: 3, ms: 100, timeoutMs: 5000, user: '没认出这台手机，改走蓝牙', eng: '第一条记录解不开：两边算的钥匙不一样', codes: 'pn'),
    TraceStep(5, 'lan.move', '传完一个文件', who: TraceWho.app, layer: ELayer.network, prev: 4, ms: 5000, timeoutMs: 120000, opt: true, user: '直传断了，会改走蓝牙接着传', eng: '看信号和 b', a: '多少 KB', b: '速度 KB/s', codes: 'clip'),
    TraceStep(6, 'lan.close', '关掉了', who: TraceWho.fw, layer: ELayer.user, prev: 4, ms: 30000, timeoutMs: 0, user: '正在直传', eng: '还没关', a: '1 传完 2 没人用 3 断了 4 蓝牙断开满 30 秒', b: '一共多少 KB'),
  ]),
  TraceChain('ota', '升级', '从点「升级」到新版本转正。主控、无线芯片、字库三块各发一次，`a` 里是第几块；哪一块没过就整套不换。', [
    TraceStep(1, 'ota.start', '点了升级', who: TraceWho.app, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '还没开始升级', eng: '起点；查有没有新版本是单点 ota.check'),
    TraceStep(2, 'ota.get', '手机下载好', who: TraceWho.app, layer: ELayer.network, prev: 1, ms: 20000, timeoutMs: 600000, user: '升级包没下载完，换个网络再试', eng: '下载中断，或哈希对不上', a: '用了多少毫秒', b: '多少 KB', codes: 'svc'),
    TraceStep(3, 'ota.begin', '背夹同意升级', who: TraceWho.fw, layer: ELayer.user, prev: 2, ms: 500, timeoutMs: 12000, user: '背夹现在不能升级：要接着电源或电量 30% 以上，而且没在录音', eng: 'ota_begin 被拒，看原因码', a: '哪一块：0 主控 1 无线芯片 2 字库', codes: 'pn', see: ['pwr.vbat', 'pwr.ext']),
    TraceStep(4, 'ota.data', '背夹收齐', who: TraceWho.fw, layer: ELayer.link, prev: 3, ms: 240000, timeoutMs: 1800000, user: '升级包没传完，让背夹靠近手机，会接着传', eng: '窗口不再前进；断线续传看 off', a: '哪一块', b: '多少秒', codes: 'pn', see: ['conn.tput']),
    TraceStep(5, 'ota.verify', '验过没问题', who: TraceWho.fw, layer: ELayer.firmware, prev: 4, ms: 3000, timeoutMs: 30000, user: '升级包不完整，重新升级一次。现在的版本不受影响', eng: 'SHA-256 或签名不对', a: '哪一块', codes: 'pn', see: ['flash.rw']),
    TraceStep(6, 'ota.apply', '装好，重启', who: TraceWho.fw, layer: ELayer.firmware, prev: 5, ms: 30000, timeoutMs: 180000, user: '没装上，重新升级一次。现在的版本不受影响', eng: '换槽失败，或给无线芯片烧录失败', a: '从哪个版本，数字写成 主×10000 + 次×100 + 修', codes: 'pn', see: ['c6.dl', 'c6.boot', 'flash.rw']),
    TraceStep(7, 'ota.trial', '新版本跑起来', who: TraceWho.fw, layer: ELayer.firmware, prev: 6, ms: 8000, timeoutMs: 120000, user: '新版本没启动成功，已经退回原来的版本，照常能用', eng: '快检没过或死机，启动程序退回旧槽', a: '没过的快检项数', b: '新版本，写法同上一步', codes: 'pn', see: ['fw.trial', 'c6.fw', 'chip.crash']),
    TraceStep(8, 'ota.done', '两边版本对上', who: TraceWho.app, layer: ELayer.app, prev: 7, ms: 8000, timeoutMs: 180000, user: '升级完了，手机还没连回背夹，靠近一点', eng: '重连后读到的版本不是新的：退回去了，或还没连上', a: '从点升级算起多少秒', codes: 'clip'),
  ]),
  TraceChain('off', '关机', '从要关机到断电。最后一个点先写进闪存再断电。断不了电时，下次开机补报单点 `off.stuck`。', [
    TraceStep(1, 'off.ask', '要关机', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '没有要关机', eng: '起点', a: '谁要关：1 两键 2 屏上 3 手机 4 电量低 5 太热'),
    TraceStep(2, 'off.no', '没关', who: TraceWho.fw, layer: ELayer.user, prev: 1, ms: 3000, timeoutMs: 0, opt: true, end: true, user: '你取消了关机', eng: '确认框里选了不关，或超时收起'),
    TraceStep(3, 'off.yes', '确认关机', who: TraceWho.fw, layer: ELayer.user, prev: 1, ms: 3000, timeoutMs: 0, user: '等你确认关机', eng: '电量低、太热时不问，直接打这一步'),
    TraceStep(4, 'off.save', '都存好了', who: TraceWho.fw, layer: ELayer.firmware, prev: 3, ms: 500, timeoutMs: 9000, user: '关机前没存完，最近几秒的录音可能丢了', eng: '8 秒到了还有人没放手，看 pn_settling 的名字', a: '等了多少毫秒', b: '有几个模块没等到', codes: 'pn', see: ['sd.sync', 'data.rw']),
    TraceStep(5, 'off.cut', '断电', who: TraceWho.fw, layer: ELayer.firmware, prev: 4, ms: 1500, timeoutMs: 5000, user: '背夹没关掉，长按左键 7 秒强制关机', eng: '写完这一条才拉高 GPIO8', a: '从确认算起多少毫秒', see: ['pwr.kill']),
  ]),
  TraceChain('sleep', '睡眠和唤醒', '从打算睡到醒来能用。睡着时是正常等待。录音、传输、升级、连着电脑、自检时不睡。', [
    TraceStep(1, 'sleep.ask', '打算睡', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '背夹正醒着', eng: '起点', a: '睡多深：1 轻睡 2 深睡', b: '最多睡多少秒'),
    TraceStep(2, 'sleep.hold', '有人不让睡', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 100, timeoutMs: 2000, opt: true, end: true, user: '背夹正忙，先不睡', eng: '一直是同一个人拦着就是它忘了放手，会费电', a: '谁拦着（睡眠许可的位）'),
    TraceStep(3, 'sleep.in', '睡着了', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 200, timeoutMs: 5000, user: '背夹没能睡着，会比平时费电', eng: 'C6 没回 SLEEP_ACK，或有脚把它立刻弄醒', codes: 'pn', see: ['c6.wake_p4', 'key.stuck']),
    TraceStep(4, 'sleep.wake', '醒了', who: TraceWho.fw, layer: ELayer.user, prev: 3, ms: 60000, timeoutMs: 0, user: '背夹睡着了，按一下键会醒', eng: '等唤醒', a: '谁叫醒的：1 按键 2 无线芯片 3 定时 4 触摸 5 接上电源', b: '睡了多少秒'),
    TraceStep(5, 'sleep.c6', '和无线芯片说上话', who: TraceWho.fw, layer: ELayer.hardware, prev: 4, ms: 100, timeoutMs: 5000, user: '醒来后无线部分没反应，重启背夹', eng: 'GPIO34 叫不醒 C6，或 SDIO 要重新枚举', a: '多少毫秒', codes: 'pn', see: ['c6.wake_c6', 'c6.boot', 'c6.sdio.echo']),
    TraceStep(6, 'sleep.ready', '能用了', who: TraceWho.fw, layer: ELayer.firmware, prev: 5, ms: 1200, timeoutMs: 5000, user: '醒得太慢，重启背夹', eng: '外设恢复慢，对照目标值', a: '从醒来算起多少毫秒'),
  ]),
  TraceChain('unbind', '解绑', '在手机上解绑。背夹回了证明才开始清；背夹清完就不认这台手机了，所以「清到哪一步」手机看不到，要在背夹屏上看。', [
    TraceStep(1, 'unbind.ask', '点了解绑', who: TraceWho.app, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '还没点解绑', eng: '起点'),
    TraceStep(2, 'unbind.sign', '云端签发', who: TraceWho.cloud, layer: ELayer.cloud, prev: 1, ms: 300, timeoutMs: 5000, opt: true, user: '服务器没同意这次解绑', eng: '云端核对账号后签解绑命令；没有云端时没有这一步', codes: 'bind'),
    TraceStep(3, 'unbind.grant', '拿到解绑许可', who: TraceWho.app, layer: ELayer.cloud, prev: 1, ms: 800, timeoutMs: 15000, user: '没拿到解绑许可，检查手机网络后再试', eng: '签不出 typ 2 命令', a: '谁签的：1 云端 2 这台手机', codes: 'svc'),
    TraceStep(4, 'unbind.send', '背夹同意了', who: TraceWho.app, layer: ELayer.link, prev: 3, ms: 800, timeoutMs: 12000, user: '背夹没回应，靠近一点再点一次', eng: '没等到 bind_evt(unbind) 或证明验不过', codes: 'bind'),
    TraceStep(5, 'unbind.wipe', '背夹开始清', who: TraceWho.fw, layer: ELayer.firmware, prev: 4, ms: 500, timeoutMs: 10000, opt: true, user: '背夹没清干净，在背夹上再做一次恢复出厂', eng: '只有从 USB 才看得到；清的过程接着看 reset 链', codes: 'pn'),
    TraceStep(6, 'unbind.gone', '手机这边也删了', who: TraceWho.app, layer: ELayer.app, prev: 4, ms: 500, timeoutMs: 15000, user: '背夹已经解绑，手机上的记录没删干净，重开 App 再看', eng: '本机钥匙、缓存、云端绑定记录没删完', codes: 'svc'),
  ]),
  TraceChain('reset', '恢复出厂', '从确认到回配对页，中途断电会接着清。`reset.wipe` 之前的点会随旧数据一起清掉，看不到属正常。解绑以后背夹上清数据也走这条。', [
    TraceStep(1, 'reset.hold', '确认清空', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '没有要恢复出厂', eng: '起点', a: '为什么：1 解绑 2 恢复出厂'),
    TraceStep(2, 'reset.tell', '告诉手机', who: TraceWho.fw, layer: ELayer.link, prev: 1, ms: 200, timeoutMs: 2000, opt: true, user: '手机不在身边，下次打开 App 会知道', eng: 'reset_notify 没回，靠结束证明补报', codes: 'pn'),
    TraceStep(3, 'reset.stop', '录音和传输都停了', who: TraceWho.fw, layer: ELayer.firmware, prev: 1, ms: 500, timeoutMs: 10000, user: '背夹停不下手上的事，重启后会接着清', eng: 'pn_settled 没等齐', a: '有几个模块没等到', codes: 'pn'),
    TraceStep(4, 'reset.wipe', '数据清完', who: TraceWho.fw, layer: ELayer.hardware, prev: 3, ms: 10000, timeoutMs: 120000, user: '没清干净，别急着给别人用，再做一次恢复出厂', eng: '删录音盘或擦设置区失败', a: '删了多少个文件', b: '断电续清过几次', codes: 'pn', see: ['sd.rw', 'data.rw', 'nvs.open']),
    TraceStep(5, 'reset.radio', '换了新的蓝牙身份', who: TraceWho.fw, layer: ELayer.firmware, prev: 4, ms: 1500, timeoutMs: 10000, user: '蓝牙没换成新的，重启背夹再看', eng: 'C6 没删掉配对或没换随机地址', codes: 'pn', see: ['c6.boot']),
    TraceStep(6, 'reset.done', '回到配对页', who: TraceWho.fw, layer: ELayer.firmware, prev: 5, ms: 500, timeoutMs: 5000, user: '清好了但没回到配对页，重启背夹', eng: '页面没切过去', a: '一共多少秒'),
  ]),
];

/// 不成链的单点：随时可能出现，出现就值得看一眼。
const List<TraceStep> kTracePoints = [
  TraceStep(0, 'link.bad_frame', '收到坏数据', who: TraceWho.fw, layer: ELayer.link, ms: 0, timeoutMs: 0, user: '蓝牙信号不好，靠近一点', eng: '缺首片、长度对不上。一直涨就是某一端分帧写错', a: '哪个通道', b: '这次连接累计几次', see: ['c6.sdio.echo', 'conn.rssi']),
  TraceStep(0, 'link.auth_fail', '认人连续 3 次不对', who: TraceWho.fw, layer: ELayer.config, ms: 0, timeoutMs: 0, user: '有手机用错的钥匙来连。是你自己的手机，就重新绑定一次', eng: 'bind_key 不一致，或有人在试', a: '哪条线路'),
  TraceStep(0, 'link.reject', '拦下陌生手机', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '有别的手机想连你的背夹，已经拦下了', eng: '60 秒内多次只算一次', a: '累计几次'),
  TraceStep(0, 'ring.sent', '安卓手机报来电', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: '手机没把来电告诉背夹，看看 App 的电话权限', eng: 'call_put 已应答才算 ok。有它没有 ring.in 就查背夹', codes: 'clip'),
  TraceStep(0, 'alarm.fire', '到点提醒响了', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '提醒响过了', eng: '晚很多：睡着时没按时醒，查 C6 的闹钟', a: '晚了多少毫秒', b: '1 日程 2 待办', see: ['clk.src', 'clk.drift', 'c6.wake_p4']),
  TraceStep(0, 'time.set', '对了一次时', who: TraceWho.fw, layer: ELayer.link, ms: 0, timeoutMs: 0, user: '背夹对过时间了', eng: 'a ÷ b 就是走时误差，大于 100 ppm 查晶振', a: '改了多少毫秒', b: '离上次多少秒', see: ['clk.freq']),
  TraceStep(0, 'time.lost', '时间丢了', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '背夹断过电，连一下手机就会重新对时', eng: 'C6 掉过电，或慢时钟没起振', a: '为什么：1 断过电 2 无线芯片重启', see: ['clk.src']),
  TraceStep(0, 'sys.panic', '上次死机了', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '背夹上次自己重启过，已经恢复', eng: '用 crash_get 取摘要，file_open(src=crash) 取转储', a: '复位原因：3 死机 4 看门狗', b: '转储多少 KB', see: ['chip.crash']),
  TraceStep(0, 'sys.brownout', '上次掉电了', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '背夹上次突然断电，电量低就充一会儿', eng: 'SYS 过载或电池内阻大，看 b 是哪几样叠在一起', a: '掉电前的电池电压 mV', b: '当时开着什么（位：1 屏 2 喇叭 4 Wi-Fi 8 马达）', see: ['chip.brownout', 'pwr.vbat']),
  TraceStep(0, 'sys.lowbatt', '没电关机', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '没电了，背夹自己关了机，充一会儿再开', eng: '按电压判的，不是故障', a: '电池电压 mV', see: ['pwr.vbat']),
  TraceStep(0, 'sys.hot', '太热降档', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '背夹有点烫，已经自动降下来，放一会儿再用', eng: '一边充一边满负荷常见；没负载还热就查短路', a: '温度，0.1 ℃', b: '停了什么：1 降亮度 2 停 Wi-Fi 3 停录音', see: ['chip.temp', 'c6.temp']),
  TraceStep(0, 'mem.low', '内存快没了', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '背夹内存紧张，重启一下会好', eng: '看是不是一直往下掉', a: '片内还剩多少 KB', b: '最大连续块 KB', see: ['mem.heap', 'age.leak']),
  TraceStep(0, 'c6.lost', '无线芯片没反应', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '背夹的无线部分重启了一次，手机会断一下再连上', eng: 'C6 死机或 SDIO 卡住，核心会复位它', a: '第几次', b: '多少毫秒没回', see: ['c6.boot', 'c6.crash', 'c6.sdio.echo']),
  TraceStep(0, 'store.mount', '录音盘挂上', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '录音盘用不了，跑一次存储自检', eng: '每次开机只记第一次', a: '上电到能用多少毫秒', b: '挂载多少毫秒', codes: 'pn', see: ['sd.mount', 'sd.cycle']),
  TraceStep(0, 'store.err', '录音盘读写出错', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '录音盘读写出错，跑一次存储自检', eng: '同一步连着错只记第一条', b: '哪一步：1 打开 2 读 3 写 4 同步 5 改名 6 删除', codes: 'pn', see: ['sd.rw', 'sd.fs']),
  TraceStep(0, 'store.sync', '存盘快慢', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '录音盘的存盘速度', eng: '每场录音一条。b 超过 1000 会丢声音', a: '最慢的 1% 多少毫秒', b: '最慢一次多少毫秒', see: ['sd.sync', 'sd.speed_w']),
  TraceStep(0, 'store.remount', '录音盘重新挂', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '录音盘断了一下，已经接上', eng: '卸载断电后重来；常出现就查供电', a: '第几次', codes: 'pn', see: ['sd.cycle', 'sd.rw']),
  TraceStep(0, 'store.recover', '抢救了一场录音', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '上次录音中断了，前面的部分保住了', eng: 'b 正常不超过 3000（docs/01 D10）', a: '保住多少秒', b: '丢了多少毫秒', codes: 'pn', see: ['sd.fs']),
  TraceStep(0, 'store.clean', '自动清理', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '背夹自动清了一些已经传到手机的录音', eng: '只清 rec_ack 过的', a: '清了多少 MB', b: '还剩多少 MB', see: ['sd.free']),
  TraceStep(0, 'store.full', '录音盘满了', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '背夹存满了，清理一下旧录音', eng: '没有能自动清的：录音都还没传到手机', a: '还剩多少 MB', see: ['sd.free']),
  TraceStep(0, 'store.usb', '当 U 盘用', who: TraceWho.fw, layer: ELayer.user, ms: 0, timeoutMs: 0, user: '录音盘正在给电脑用，拔掉线就收回来', eng: '期间不能录音', a: '1 接上电脑 0 收回来', b: '用了多少秒', see: ['usb.enum']),
  TraceStep(0, 'audio.underrun', '放音断了', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '声音有点卡，靠近手机会好一些', eng: '每次放音一条。边写盘边放会抢 SDIO', a: '断了几次', b: '一共多少毫秒', see: ['conn.tput', 'sd.sync']),
  TraceStep(0, 'audio.drop', '收音丢了一点', who: TraceWho.fw, layer: ELayer.firmware, ms: 0, timeoutMs: 0, user: '录音里有很短的空缺', eng: '每场录音一条，0 也要打。采集任务被挤掉了', a: '丢了几帧', b: '这一场多少秒', see: ['mic.drop']),
  TraceStep(0, 'off.stuck', '断不了电', who: TraceWho.fw, layer: ELayer.hardware, ms: 0, timeoutMs: 0, user: '背夹上次没关掉，长按左键 7 秒可以强制关', eng: '下次开机补报。D11、Q6 坏，或工装夹着 PWR_EN', a: '拉高 GPIO8 后还跑了多少毫秒', see: ['pwr.kill']),
  TraceStep(0, 'talk.ask', '在手机上打字问', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: 'AI 没回答，过一会儿再试', eng: '不经过背夹，所以不打 ptt.*，免得和按住说话混在一起', a: '用了多少毫秒', codes: 'svc'),
  TraceStep(0, 'ride.poll', '查一次订单状态', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: '没查到订单的进展，去手机上看看', eng: '只说明查没查通。司机接没接单看 ride.match', a: '用了多少毫秒', codes: 'svc'),
  TraceStep(0, 'ride.route', '算一次路程', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: '算不出要多久，先按提前 45 分钟提醒', eng: '决定什么时候推叫车卡', a: '用了多少毫秒', codes: 'svc'),
  TraceStep(0, 'join.reply', '回复参加或不参加', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: '没回复成功，去手机上看看', eng: '结果不明时先查再说，不许直接重发', a: '用了多少毫秒', codes: 'svc'),
  TraceStep(0, 'rec.caption', '录音时的实时字幕', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: '字幕断了，录音不受影响', eng: '只显示不保存；停了以后的全文是 rec.text', a: '用了多少毫秒', codes: 'svc'),
  TraceStep(0, 'call.note', '旁听和口述的转写、整理', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: '通话记录没整理出来，过一会儿再试', eng: '真电话用这个；模拟来电用 call 链', a: '用了多少毫秒', codes: 'svc'),
  TraceStep(0, 'svc.test', '在「连接与授权」里试一次', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: '这项服务没连上，照提示检查', eng: '用户点「测试」时打', a: '用了多少毫秒', codes: 'svc'),
  TraceStep(0, 'ota.check', '查新版本', who: TraceWho.app, layer: ELayer.cloud, ms: 0, timeoutMs: 0, user: '没查到有没有新版本，过一会儿再试', eng: '升级清单没拿到', a: '用了多少毫秒', b: '有没有新的：1 有 0 没有', codes: 'svc'),
  TraceStep(0, 'app.crash', 'App 上次意外退出', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: 'App 上次意外退出了，已经恢复', eng: '看手机系统的崩溃报告', a: '离现在多少秒'),
  TraceStep(0, 'app.part', 'App 有一块没启动起来', who: TraceWho.app, layer: ELayer.app, ms: 0, timeoutMs: 0, user: 'App 有一部分没启动起来，关掉重开一次；还不行就导出诊断报告发给我们', eng: 's = 哪个模块。多半是它存的数据读坏了，看随后的日志'),
  TraceStep(0, 'app.frozen', 'App 被系统冻住过', who: TraceWho.app, layer: ELayer.config, ms: 0, timeoutMs: 0, user: '手机把 App 放到后台停住了。在手机设置里允许它后台运行', eng: '醒来时发现钟跳了一大截；背夹发来的都会晚到', a: '冻了多少秒', see: ['conn.rtt']),
];

const String _bootEv = 'boot.start';

final Map<String, TraceStep> _stepByEv = {
  for (final c in kTraceChains)
    for (final s in c.steps) s.ev: s,
  for (final p in kTracePoints) p.ev: p,
};

/// 按名字查一步或一个单点。
TraceStep? traceStep(String ev) => _stepByEv[ev];

/* ==================== 断在哪一步 ==================== */

enum TraceState {
  /// 没有记录：这件事没发生过，或者记录还没拿到。
  none,

  /// 正在进行，或者在等人。
  running,

  /// 走完了，包括用户自己取消这类正常结束。
  done,

  /// 断了。
  broken,

  /// 下一步该背夹打点，而背夹那边的记录还没拿到，现在判不了。
  unknown,
}

class TraceVerdict {
  const TraceVerdict(this.chain, this.state, {this.step, this.last, this.layer = ELayer.none, this.user = '', this.eng = '', this.startMs = 0, this.hits = const {}, this.missed = const [], this.fails = const []});
  final TraceChain chain;
  final TraceState state;

  /// broken：断在这一步。running、unknown：在等这一步。done：结束在这一步。
  final TraceStep? step;

  /// 最后成功走到的一步。一步都没成功时为 null。
  final TraceStep? last;

  /// 算谁的。只有 broken 时有意义。
  final ELayer layer;

  /// 给用户看的、给工程师看的。
  final String user;
  final String eng;

  /// 这一次从什么时候开始，Unix 毫秒。
  final int startMs;

  /// 步骤编号 → 这一步最后一次的记录。
  final Map<int, TraceHit> hits;

  /// 后面的都到了、自己却没有记录的必经步。业务没断，是漏打了点。
  final List<TraceStep> missed;

  /// 这一次里出过的全部失败，包括后来好了的和可选步的。
  final List<TraceHit> fails;
}

/// 一条记录，认出了是哪一步、什么时候。
class TraceHit {
  const TraceHit(this.at, this.step, this.evt);

  /// Unix 毫秒。背夹没对过时的也换算好了（整次开机都没对过时的，是开机后的毫秒）。
  final int at;
  final TraceStep step;
  final TraceEvt evt;
  bool get ok => evt.ok != false;

  /// 失败的原因。没写、不认识都是 null。
  TraceCode? get why => ok ? null : kTraceCodes[step.codes]?[step.whyInS ? evt.s : '${evt.a}'];
}

/// 两边的钟最多差这么多：背夹的时间是连上时手机给的，之后各走各的。
const int _skewMs = 2000;

/// 看最近一次 [chainId] 断在哪一步。
///
/// [evts] 手机和背夹的记录混在一起传进来；背夹的那些要保持原来的先后，没对过时的（t = 0）会按开机后的毫秒换算。
/// [now] 现在，Unix 毫秒。
/// [fwUpTo] 背夹的记录拿到了哪个时刻；不传 = 刚拿过。背夹没连着时一定要传，不然「还不知道」会被说成「断了」。
TraceVerdict diagnoseChain(String chainId, List<TraceEvt> evts, {required int now, int? fwUpTo}) {
  final c = kTraceChains.firstWhere((x) => x.id == chainId);
  final all = _hits(c, evts);
  final run = _onlyMine(all, _lastRun(all));
  if (run.isEmpty) return TraceVerdict(c, TraceState.none);

  final hit = {for (final h in run) h.step.n: h};
  var reached = 0;
  for (final h in hit.values) {
    if (h.ok && h.step.n > reached) reached = h.step.n;
  }
  final last = reached == 0 ? null : c.steps[reached - 1];
  final seenTo = fwUpTo ?? now;
  TraceVerdict out(TraceState st, TraceStep? step, {ELayer layer = ELayer.none, String user = '', String eng = ''}) => TraceVerdict(
        c, st,
        step: step, last: last, layer: layer, user: user, eng: eng, startMs: run.first.at,
        hits: hit,
        missed: [
          for (final s in c.steps)
            if (!s.opt && s.n < reached && !hit.containsKey(s.n) && !(s.who == TraceWho.fw && seenTo < hit[reached]!.at)) s,
        ],
        fails: [for (final h in run) if (!h.ok) h],
      );

  // 必经步最后一次是失败的就断在那里。后面又走到头也不算过：背夹会把「没办成」也显示出来
  for (final s in c.steps) {
    final h = hit[s.n];
    if (s.opt || h == null || h.ok) continue;
    final why = h.why, own = h.evt.layer;
    return out(
      TraceState.broken, s,
      // 码表分得最细，先听它的；原因不认识才听打点的人说的那一层
      layer: why?.layer ?? (own == null || own == ELayer.none ? s.layer : own),
      user: why == null || why.user.isEmpty || (why.weak && s.layer != ELayer.user) ? s.user : why.user,
      eng: '${s.eng}（报了失败${_whyText(h)}）',
    );
  }
  for (final s in c.steps) {
    if (!s.end && s.n != c.steps.length) continue;
    if (hit[s.n]?.ok ?? false) return out(TraceState.done, s, user: s.end ? s.user : '', eng: s.end ? s.eng : '');
  }

  // 没有失败，看下一个必经步等了多久
  final next = c.steps.firstWhere((s) => !s.opt && s.n > reached);
  final base = (hit[next.prev] ?? hit[reached] ?? run.last).at;
  final due = base + next.timeoutMs;
  if (next.timeoutMs == 0 || now <= due) return out(TraceState.running, next, user: next.timeoutMs == 0 ? next.user : '');
  if (next.who == TraceWho.fw && seenTo < due) return out(TraceState.unknown, next);
  return out(
    TraceState.broken, next,
    layer: next.layer, user: next.user,
    eng: '${next.eng}（「${last?.name ?? '开始'}」之后等了 ${((now - base) / 1000).round()} 秒没有下文，正常 ${next.ms} 毫秒）',
  );
}

String _whyText(TraceHit h) {
  if (h.step.codes == null) return '';
  final why = h.why;
  if (why != null) return '，原因 ${h.step.whyInS ? '' : '${h.evt.a} '}${why.name}：${why.eng}';
  final raw = [if (h.evt.a != null) 'a = ${h.evt.a}', if (h.evt.s != null) 's = ${h.evt.s}'].join('，');
  return raw.isEmpty ? '，没写原因' : '，原因没认出来：$raw';
}

/// 挑出这条链的记录，换算成同一个时间基准，按先后排好。
List<TraceHit> _hits(TraceChain c, List<TraceEvt> evts) {
  final at = List<int>.filled(evts.length, 0);
  // 背夹每次开机是一段；段里只要有一条对过时的，整段都能换算
  var seg = <int>[];
  var up = 0;
  void close() {
    final i = seg.indexWhere((i) => evts[i].t > 0);
    final off = i < 0 ? 0 : evts[seg[i]].t - evts[seg[i]].up;
    for (final k in seg) {
      at[k] = evts[k].t > 0 ? evts[k].t : evts[k].up + off;
    }
    seg = [];
  }

  for (var i = 0; i < evts.length; i++) {
    final e = evts[i];
    if (_stepByEv[e.n]?.who != TraceWho.fw) {
      at[i] = e.t;
      continue;
    }
    if (e.n == _bootEv || e.up < up) close();
    up = e.up;
    seg.add(i);
  }
  close();
  final mine = {for (final s in c.steps) s.ev: s};
  final out = <TraceHit>[
    for (var i = 0; i < evts.length; i++)
      if (mine[evts[i].n] != null) TraceHit(at[i], mine[evts[i].n]!, evts[i]),
  ];
  out.sort((x, y) => x.at != y.at ? x.at.compareTo(y.at) : x.step.n.compareTo(y.step.n));
  return out;
}

/// 每出现一次第 1 步就是新的一次。只要最后一次。
List<TraceHit> _lastRun(List<TraceHit> all) {
  var prev = <TraceHit>[], run = <TraceHit>[];
  for (final h in all) {
    if (h.step.n != 1) {
      run.add(h);
      continue;
    }
    prev = run;
    run = [h];
    // 钟有偏差时，对方的第 2 步可能记得比第 1 步还早。上一次已经有过同一步、又紧挨着这次开头的，归这一次
    while (prev.isNotEmpty) {
      final x = prev.last;
      final dup = prev.any((y) => !identical(x, y) && y.step.n == x.step.n) || !prev.any((y) => y.step.n == 1);
      if (x.step.who == h.step.who || h.at - x.at > _skewMs || !dup) break;
      run.add(prev.removeLast());
    }
  }
  return run;
}

/// 几个对象常常同时在走：一次推三张卡；第二场开录了，第一场还在转写。只留这一次的。
/// 第 1 步带编号就认它；背夹打的第 1 步没有编号，就认以前没露过面的编号里最晚的那个。
/// 失败时 s 可能写的是原因，所以编号只认成功的记录里出现过的；认不出的失败算这一次的，宁可多报也不藏起来。
List<TraceHit> _onlyMine(List<TraceHit> all, List<TraceHit> run) {
  if (run.isEmpty) return run;
  final ids = {for (final h in all) if (h.ok && h.evt.s != null) h.evt.s};
  String? idOf(TraceHit h) => ids.contains(h.evt.s) ? h.evt.s : null;
  var mine = idOf(run.first);
  if (mine == null) {
    final seen = {for (final h in all.toSet().difference(run.toSet())) idOf(h)};
    for (final h in run) {
      final id = idOf(h);
      if (id != null && seen.add(id)) mine = id;
    }
  }
  final out = <TraceHit>[];
  for (final h in run) {
    final id = idOf(h);
    if (id == null || id == mine) {
      out.add(h);
    } else if (h.ok) {
      // 别的对象在这一步成功了：前面那条认不出编号的失败是它的
      out.removeWhere((x) => !x.ok && idOf(x) == null && x.step.n == h.step.n);
    }
  }
  return out;
}
