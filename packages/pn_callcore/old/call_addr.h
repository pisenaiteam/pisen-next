/*
 * 电话助手：判断一段文字里有没有地址 / 楼层 / 门牌 / 地标（纯 C，只依赖 string.h；call_scene 与 ca_dialog 共用，宿主可测）。
 * 第 2 轮 N5 起只用来给旧数据（只有 instruction、没有 preference / address 分字段）标 has_address，
 * 不再按小句剥地址；偏好与地址由抽取 / App 分字段存（call_scene 的 preference / address）。
 * 规则：出现阿拉伯 / 全角数字，或 X楼（一楼…十楼、号楼、栋楼）/ 层 / 号 / 室 / 栋 / 幢 / 单元 / 门牌 / 小区 / 路 / 街 / 巷 / 弄 /
 * 村 / 大厦 / 广场 / 公寓 / 对面 / 隔壁 / 旁边 / 附近 / 进门 / 右转 / 左转 / 直走 / 门禁 / 地址 / 电梯 / 东西南北门。
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 这段文字里有没有地址部分 */
bool call_addr_has(const char *text);

#ifdef __cplusplus
}
#endif
