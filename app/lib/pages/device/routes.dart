import 'package:flutter/widgets.dart';

import '../../app/page_spec.dart';
import 'device.dart';

/// 绑定、换手机、解绑的每一步各占一页：中途断了能从当前步骤接着走，通知也能直接点进来。
/// 文案和去向见调研 02 §1.2、§1.6、§1.7，出错文案见 §1.8。
const List<PageSpec> devicePages = [
  PageSpec('/device', '设备', back: '', build: _device),
  PageSpec(
    '/device/add',
    '添加设备',
    back: '设备',
    outline: ['找附近的背夹，按信号排序', '提示和屏幕、包装盒上的设备 ID 对尾号', '扫背夹上的码', '没找到：两颗键一起按 2 秒开机；已绑定的不会进配对模式'],
  ),
  PageSpec('/device/code', '扫背夹上的码', back: '添加设备', outline: ['相机取景', '不给相机权限时，退回列表里选']),
  PageSpec('/device/check', '核对这台设备', back: '设备', outline: ['是正品 PISEN 背夹', '没有绑在别的账号上', '准备配对，5 分钟内有效']),
  PageSpec('/device/taken', '没法添加', back: '设备', outline: ['这台背夹绑在别的账号上', '申请人工释放']),
  PageSpec('/device/locked', '还不能添加', back: '设备', outline: ['刚恢复出厂，还登记在原来的账号下']),
  PageSpec('/device/pair', '配对', back: '设备', outline: ['在背夹上确认六位配对码', '30 秒没人确认就超时']),
  PageSpec('/device/binding', '正在绑定', back: '设备', outline: ['安全连接', '背夹核对你的账号', '绑到你的账号']),
  PageSpec('/device/done', '绑好了', back: '设备', outline: ['用到时再问：钉钉日历、位置、滴滴、机票比价']),
  PageSpec('/device/swap', '换到这台手机', back: '设备', outline: ['这个账号绑着一台背夹', '背夹要在身边', '核对账号、通知背夹、删除旧手机的配对']),
  PageSpec('/device/unbinding', '正在解绑', back: '设备', outline: ['核对是你的账号', '通知背夹解绑', '背夹清除配对、账号、设置、本机录音']),
  PageSpec('/device/forget', '还差一步', back: '设备', outline: ['在手机的蓝牙设置里忽略这台设备，图文三步', '去设置', '我已经忽略了']),
  PageSpec('/device/pending', '已标记解绑', back: '设备', outline: ['等背夹下次连上手机时自己清掉', '在它确认之前，别的账号绑不了']),
  PageSpec('/device/reclaim', '是你恢复的出厂吗', back: '设备', outline: ['是我，重新绑定', '释放给别人', '不是我操作的，保持锁定']),
  PageSpec('/device/settings', '背夹设置', back: '设备', outline: ['亮度、音量', '勿扰和时段', '自动熄屏、熄屏常显', '振动、指示灯']),
  PageSpec('/device/wifi', '背夹的 Wi-Fi', back: '设备', outline: ['背夹看到的网络', '在手机上输密码', '已保存的网络、删除']),
  PageSpec('/device/storage', '存储与文件', back: '设备', outline: ['录音列表、传到手机的进度', '已用和剩余空间', '下载到手机、删除']),
  PageSpec('/device/firmware', '固件升级', back: '设备', outline: ['现在的版本、新版本说明', '下载和写入进度', '失败自动退回旧版']),
  PageSpec('/device/selftest', '硬件自检', back: '设备', outline: ['一键自检', '每一项：通过、不通过、没装、跳过、要人看', '结果发给客服']),
  PageSpec(
    '/device/factory',
    '产线自检',
    back: '设备',
    outline: ['只给 macOS 版：USB 串口连背夹', '写设备编号和公钥，跑产线套件，存结果', '锁定，锁了不能再改'],
  ),
];

Widget _device(BuildContext c, Map<String, String> a) => const DevicePage();
