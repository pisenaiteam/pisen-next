/*
 * SPDX-FileCopyrightText: 2026 <公司全称，由用户确认>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "call_addr.h"

#include <string.h>

#include "ca_text.h"

/* 「楼」单独不算：楼下货架、楼道口说的是放哪，不是在哪 */
static const char *const k_marks[] = {
    "一楼", "二楼", "三楼", "四楼", "五楼", "六楼", "七楼", "八楼", "九楼", "十楼", "号楼", "栋楼", "层", "号", "室",
    "栋", "幢", "单元", "门牌", "小区", "社区", "路", "街", "巷", "村", "大厦", "大楼", "广场", "公寓", "花园", "家园", "苑",
    "科技园", "产业园", "工业园", "园区", "写字楼", "万达", "商场", "商城", "超市", "便利店", "酒店", "宾馆", "医院", "学校",
    "大学", "中学", "小学", "幼儿园", "地铁", "公交站", "保安亭", "门岗", "岗亭", "传达室", "老地方", "对面", "隔壁", "旁边",
    "附近", "进门", "右转", "左转", "右拐", "左拐", "直走", "门禁", "地址", "电梯", "东门", "西门", "南门", "北门", NULL};

/* 带着上面的字、但说的不是地方 */
static const char *const k_not[] = {"路上", "路过", "顺路", "走路", "让路", "号码", "信号", "型号", "账号", "几号", "单号",
                                    "室友", "室内", "室外", "层塑料", "层袋子", NULL};

static const char *const k_lane_num[] = {"一", "二", "三", "四", "五", "六", "七", "八", "九", "十", NULL};

bool call_addr_has(const char *text)
{
    const char *e = text ? text + strlen(text) : NULL;
    for (const char *p = text; p && p < e;) {
        uint32_t cp;
        int n = ca_u8(p, &cp);
        if ((cp >= '0' && cp <= '9') || (cp >= 0xFF10 && cp <= 0xFF19)) {
            return true;
        }
        size_t l = ca_at(p, e, k_not);
        if (l) {
            p += l;
            continue;
        }
        if (ca_at(p, e, k_marks)) {
            return true;
        }
        /* 「弄」多半是动词（弄好、别弄坏），前面是数字才算门牌 */
        l = ca_at(p, e, k_lane_num);
        if (l && !strncmp(p + l, "弄", 3)) {
            return true;
        }
        p += n;
    }
    return false;
}
