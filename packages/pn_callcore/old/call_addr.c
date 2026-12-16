/*
 * 常备指令地址部分的判断与剥离，说明见 call_addr.h。
 */
#include "call_addr.h"

#include <string.h>

/* 「楼」单独不算（楼下货架、楼道口是放哪的偏好）；楼层由数字或下面的「X楼」认出 */
static const char *const k_marks[] = {"一楼", "二楼", "三楼", "四楼", "五楼", "六楼", "七楼", "八楼", "九楼", "十楼",
                                      "号楼", "栋楼", "层", "号", "室", "栋", "幢", "单元", "门牌", "小区", "路", "街", "巷", "弄",
                                      "村", "大厦", "广场", "公寓", "对面", "隔壁", "旁边", "附近", "进门", "右转",
                                      "左转", "直走", "门禁", "地址", "电梯", "东门", "西门", "南门", "北门", NULL};

static bool clause_has(const char *a, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (a[i] >= '0' && a[i] <= '9') {
            return true;
        }
    }
    for (int i = 0; k_marks[i]; i++) {
        size_t l = strlen(k_marks[i]);
        for (size_t j = 0; j + l <= n; j++) {
            if (!memcmp(a + j, k_marks[i], l)) {
                return true;
            }
        }
    }
    /* 全角数字０-９（EF BC 90–99） */
    for (size_t j = 0; j + 3 <= n; j++) {
        if ((unsigned char)a[j] == 0xEF && (unsigned char)a[j + 1] == 0xBC && (unsigned char)a[j + 2] >= 0x90 &&
            (unsigned char)a[j + 2] <= 0x99) {
            return true;
        }
    }
    return false;
}

bool call_addr_has(const char *text)
{
    return text && clause_has(text, strlen(text));
}
