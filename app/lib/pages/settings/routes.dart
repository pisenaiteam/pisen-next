import 'package:flutter/widgets.dart';

import '../../app/page_spec.dart';
import 'about.dart';
import 'background.dart';
import 'permissions.dart';

const List<PageSpec> settingsPages = [
  PageSpec('/account', '账号', back: '设备', outline: ['手机号登录、退出', '名下的设备', '注销账号：会删掉什么、多久生效']),
  PageSpec('/login', '登录', back: '账号', outline: ['手机号和验证码', '用户协议、隐私政策']),
  PageSpec(
    '/services',
    '连接与授权',
    back: '设备',
    outline: ['百炼（必填）：识别、对话、朗读', '钉钉、高德、滴滴、途牛、比价中转', '每一行的状态、后 4 位、今天用了几次', '测试、断开并删除', '从文件导入'],
  ),
  PageSpec(
    '/services/edit',
    '填写 key',
    back: '连接与授权',
    outline: ['粘贴 key，默认不显示明文', '只读测试，每一步的结果', '出错时说明白下一步'],
  ),
  PageSpec(
    '/services/import',
    '从文件导入',
    back: '连接与授权',
    outline: ['格式 pisen-next.provision/1，空字符串表示不改', '导入成功后提示删掉原文件'],
  ),
  PageSpec('/call', '来电助理', back: '设备', outline: ['来电弹屏、接听、拒接', '未接转待办、挂断后口述纪要', '免提旁听出字幕和纪要', '这台手机做得到哪些']),
  PageSpec('/call/demo', '模拟来电', back: '来电助理', outline: ['完整走一遍对话，电话是假的', '全程写着「演示」']),
  PageSpec('/call/listen', '免提旁听', back: '来电助理', outline: ['手机开免提，背夹在旁边听', '边说边出字幕，结束后出纪要', '要对方知道在记录']),
  PageSpec('/card', '我的名片', back: '设备', outline: ['姓名、公司、职位', '电话、邮箱（选填）', '样式、停用', '在背夹上看效果']),
  PageSpec('/card/received', '收到的名片', back: '我的名片', outline: ['对方回递的名片', '存到通讯录、删除']),
  PageSpec('/push', '提醒偏好', back: '设备', outline: ['每类提醒的开关、提前量', '免打扰时段']),
  PageSpec('/places', '常用地点', back: '提醒偏好', outline: ['家、公司、所在城市', '地图选点或搜索']),
  PageSpec('/permissions', '手机权限', back: '设备', build: _permissions),
  PageSpec('/background', '后台运行', back: '设备', build: _background),
  PageSpec('/privacy', '隐私', back: '设备', outline: ['录音送去识别要单独同意', '每个服务用到哪些数据', '导出、删除我的数据']),
  // 四份文本在 assets/legal/，规矩见 docs/12。
  PageSpec('/privacy/policy', '隐私政策', back: '隐私', outline: ['assets/legal/privacy.md']),
  PageSpec('/privacy/terms', '用户协议', back: '隐私', outline: ['assets/legal/terms.md']),
  PageSpec('/privacy/collected', '收集了哪些信息', back: '隐私', outline: ['assets/legal/collected.md']),
  PageSpec('/privacy/shared', '共享给谁', back: '隐私', outline: ['assets/legal/shared.md']),
  PageSpec('/privacy/data', '导出和清空', back: '隐私', outline: ['导出我的全部数据', '清空：会删掉什么、能不能找回']),
  PageSpec('/diagnose', '诊断', back: '设备', outline: ['最近的每件事走到哪一步、断在哪一层', '导出日志（不含内容、号码和密钥）', '发给客服']),
  PageSpec(
    '/welcome',
    '第一次打开',
    back: '今天',
    outline: ['隐私政策和用户协议点得开；只有「同意并继续」「先看看」两个出口', '没同意之前不起大脑、不碰任何手机能力', '同意后去添加设备，绑好再问要不要先接上语音服务'],
  ),
  PageSpec(
    '/help',
    '帮助与反馈',
    back: '设备',
    outline: ['按键和灯怎么看、强制关机、换手机', '常见问题一步一步查，直接跳到要去的那一页', '反馈问题：先看到要发出去的全文，点了才发；没装邮件就复制', '写明几个工作日内答复'],
  ),
  PageSpec('/help/report', '举报这条', back: '帮助与反馈', outline: ['从 AI 写的内容旁边进来，带着那段话和它是哪来的', '先看全文，能改、能不发，点了才发']),
  PageSpec('/about', '关于', back: '设备', build: _about),
  PageSpec('/about/licenses', '开源许可', back: '关于', build: _licenses),
];

Widget _permissions(BuildContext c, Map<String, String> a) => const PermissionsPage();
Widget _background(BuildContext c, Map<String, String> a) => const BackgroundPage();
Widget _about(BuildContext c, Map<String, String> a) => const AboutPage();
Widget _licenses(BuildContext c, Map<String, String> a) => const LicensesPage();
