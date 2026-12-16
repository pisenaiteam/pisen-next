#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""扫 firmware/ 的源码，拦住编得过、但会让 V3 板关机、倒灌或断掉无线的写法。

用法：
  check_fw.py              扫一遍，有问题返回 1
  check_fw.py --selftest   先确认现在是干净的，再逐条改坏一处（只在内存里改），每一处都必须被抓到

规矩（出处：调研 08 §2.1、§2.3、§3.9、§3.20、§8.3）：
  R1 gpio_reset_pin() 会打开内部上拉：21 只脚不许调；看不出是哪只脚的也不许调
  R2 不许调 sdmmc_host_deinit()：它把两个槽一起关掉，C6 那条 SDIO 跟着断。用 sdmmc_host_deinit_slot()
  R3 不许写死引脚号，一律用 bsp_pins_gen.h / bsp_pins_c6_gen.h 里的名字。真有道理的那一行写注释「pins-ok: 理由」
  R4 PWR_KILL 高 = 关机：只有 bsp 能碰，只有 bsp_kill() 能拉高
  R5 BOOT_N 只许「输入 + 上拉」和读，不许输出、不许下拉
  R6 启动次序：app_main 第一句是 bsp_early_run()，它里面的步骤按 §2.1 排；会动作的脚一只不漏
  R7 锁脚只许 bsp 做；锁过的脚在解锁前都已经配好；C6 的复位和启动绑带绝不锁
  R8 重启只许走 bsp_reboot()：侧边键按着时直接 esp_restart() 会掉进 ROM 下载模式
  R9 sdkconfig.defaults：esp_hosted 的脚和 v3_pins.json 一致，几个会自作主张的选项必须关着
只用标准库，只读。
"""
import functools
import os
import re
import sys

sys.dont_write_bytecode = True
import gen_pins  # noqa: E402

FW = gen_pins.FW
SKIP_DIRS = {"managed_components", "third_party", "host_tests", "host_common", "build", "out"}
BSP = "p4/components/bsp/"
EARLY, OFF, INT = BSP + "src/bsp_early.c", BSP + "src/bsp_off.c", BSP + "src/bsp_int.h"
MAIN, APP = "p4/main/app_main.c", "p4/test_apps/bsp/main/app_main.c"
CFG = "p4/sdkconfig.defaults"

# bsp_pins_safe() 必须照顾到的脚
SAFE_LOW = ["ELV_CTRL", "MOTOR_EN", "DISP_EN", "DISP_VCI_EN", "LCD_RESX", "TP_RST", "AMP_SD", "PDM_CLK"]
SAFE_HIGH = ["LED_L_N", "LED_R_N", "LED_REC_N"]

# bsp_early_run() 里的步骤，次序不能换
ORDER = [
    ("GPIO24–27 从 USB 手里拿回来", r"bsp_pins_in\(BIT64\(BSP_P4_SD_PWR_EN_N\)[^;]*BSP_P4_NFC_SCL[^;]*BSP_P4_NFC_SDA[^;]*BSP_P4_LED_R_N[^;]*, 0, 0\);"),
    ("SD 断电", r"high\(BSP_P4_SD_PWR_EN_N\);"),
    ("关机脚输出低", r"low\(BSP_P4_PWR_KILL\);"),
    ("空脚输出低", r"each\(BSP_P4_SPARE_MASK, low\);"),
    ("会动作的脚回到断", r"bsp_pins_safe\(\);"),
    ("功放的三只脚", r"bsp_pins_in\(BIT64\(BSP_P4_I2S_DOUT\)[^;]*BSP_P4_I2S_BCLK[^;]*BSP_P4_I2S_WS[^;]*, 0, 0\);"),
    ("解锁", r"each\(BSP_LOCK_MASK, unlock\);"),
    ("启动绑带上拉", r"bsp_pins_in\(BIT64\(BSP_P4_BOOT_N\), 1, 0\);"),
    ("三颗键、C6 唤醒、外电", r"bsp_pins_in\(BIT64\(BSP_P4_KEY_L_N\)[^;]*BSP_P4_KEY_R_N[^;]*BSP_P4_KEY_AI_N[^;]*BSP_P4_C6_WAKE_HOST[^;]*BSP_P4_CHG_PGOOD_N[^;]*, 0, 0\);"),
    ("量电池", r"bsp_power_start\(\)"),
    ("电太低就断电", r"if \(bl_lowbat_stop\([^;]*\)\) \{\s*bsp_kill\(\);"),
]

HOSTED = "CONFIG_ESP_HOSTED_HOST_"
CFG_PINS = {
    HOSTED + "SDIO_PIN_CLK": "SDIO_CLK", HOSTED + "SDIO_PIN_CMD": "SDIO_CMD",
    HOSTED + "SDIO_PIN_D0": "SDIO_D0", HOSTED + "SDIO_PIN_D1": "SDIO_D1",
    HOSTED + "SDIO_PIN_D2": "SDIO_D2", HOSTED + "SDIO_PIN_D3": "SDIO_D3",
    HOSTED + "RESET_GPIO": "C6_CHIP_PU", HOSTED + "FEAT_POWER_SAVE_WAKEUP_GPIO": "C6_WAKE_HOST",
}
CFG_MUST = {
    HOSTED + "TRANSPORT_RESTART_ON_FAILURE": ("n", "C6 不应答时会自己重启整机"),
    HOSTED + "FEAT_POWER_SAVE_AUTO_INIT": ("n", "平时就装上 GPIO7 的中断，C6 一重启 P4 跟着 abort()"),
    HOSTED + "FEAT_PEER_DATA_AUTO_INIT": ("n", "每条消息多抄一份，会挤满系统事件队列"),
    "CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN": ("n", "开机判定还没过就去碰 C6"),
    "CONFIG_ESP_SLEEP_GPIO_ENABLE_INTERNAL_RESISTORS": ("n", "睡着时会自己给唤醒脚加上下拉"),
}


@functools.lru_cache(maxsize=None)         # 自测要把整棵树查二十几遍，每遍只改一个文件
def strip(src):
    """去掉注释和字符串内容，换行照留，行号不变。"""
    out, i, n = [], 0, len(src)
    while i < n:
        if src.startswith("/*", i):
            j = src.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", src[i:j]))
        elif src.startswith("//", i):
            j = src.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
        elif src[i] in "\"'":
            j = i + 1
            while j < n and src[j] != src[i] and src[j] != "\n":
                j += 2 if src[j] == "\\" else 1
            j = min(j + 1, n)
            # #include 的文件名要留着，R3 靠它认出碰硬件的文件
            line = src[src.rfind("\n", 0, i) + 1:i]
            out.append(src[i:j] if line.lstrip().startswith("#include") else re.sub(r"[^\n]", " ", src[i:j]))
        else:
            j = i + 1
            out.append(src[i])
        i = j
    return "".join(out)


def body(code, name):
    """函数体在 code 里的（起点, 终点）；没有返回 None。"""
    m = re.search(r"\b%s\s*\([^;{}]*\)\s*\{" % re.escape(name), code)
    if not m:
        return None
    i, depth = m.end(), 1
    while i < len(code) and depth:
        depth += {"{": 1, "}": -1}.get(code[i], 0)
        i += 1
    return m.end(), i - 1


def call_args(code, at):
    """code[at] 是左括号：返回括号里的文字。"""
    depth, i = 0, at
    while i < len(code):
        depth += {"(": 1, ")": -1}.get(code[i], 0)
        if depth == 0:
            return code[at + 1:i]
        i += 1
    return code[at + 1:]


def read_all():
    files = {}
    for root, dirs, names in os.walk(FW):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        for n in sorted(names):
            if n.endswith((".c", ".h", ".cpp", ".hpp")) and n != "bsp_pins_gen.h" or n.startswith("sdkconfig.defaults"):
                p = os.path.join(root, n)
                with open(p, encoding="utf-8", errors="replace") as f:
                    files[os.path.relpath(p, FW)] = f.read()
    return files


# ---------- 各条规矩。每条收（文件表, 去注释后的文件表, 引脚数据），吐（文件, 行号, 说明） ----------

def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def r1_reset_pin(files, code, pm):
    bad = {n: "BSP_P4_" + gen_pins.ident(k) for k, n in gen_pins.p4_by_name(pm).items() if n in gen_pins.no_reset_pins(pm)}
    good = {"BSP_P4_" + gen_pins.ident(k) for k in gen_pins.p4_by_name(pm)} - set(bad.values())
    for f, c in code.items():
        if not f.startswith("p4/"):
            continue
        for m in re.finditer(r"\bgpio_reset_pin\s*(\()", c):
            arg = call_args(c, m.start(1)).strip()
            if arg not in good:
                yield f, line_of(c, m.start()), "gpio_reset_pin(%s)：%s" % (
                    arg, "会打开内部上拉，这只脚不许" if arg in bad.values() else "看不出是哪只脚，改用 gpio_config()")


def r2_sdmmc(files, code, pm):
    for f, c in code.items():
        for m in re.finditer(r"\bsdmmc_host_deinit\s*\(", c):
            yield f, line_of(c, m.start()), "会连 C6 那个槽一起关掉，用 sdmmc_host_deinit_slot()"


PIN_FIELD = r"\w*(?:io_num|gpio_num|gpio|_io|pin_num|_pin)|clk|cmd|d[0-7]|cd|wp|mclk|bclk|ws|dout|din"
HARD_PINS = [
    r"\bGPIO_NUM_\d+",
    r"\bADC_CHANNEL_\d+",
    r"\b(?!gpio_install_isr_service)(?:rtc_)?gpio_\w+\s*\(\s*\d+",
    r"\bBIT64\s*\(\s*\d+\s*\)",
    r"\.\s*(?:%s)\s*=\s*\d+" % PIN_FIELD,
    r"\bpin_bit_mask\s*=\s*\(*(?:0x[0-9A-Fa-f]+|\d+)U?L*\b(?!\s*<<)",
    r"\b1ULL\s*<<\s*\(?\d+",
    r"#define\s+(?:(?:PIN|GPIO)_\w+|\w+_(?:PIN|GPIO|IO))\s+\(?\d+\)?[ \t]*$",
]


def r3_hard_pins(files, code, pm):
    for f, c in code.items():
        if not f.startswith(("p4/", "c6/")) or not re.search(r"#include\s*[\"<](?:driver/|esp_adc/|hal/gpio|soc/gpio|bsp)", c):
            continue
        raw = files[f].split("\n")
        for pat in HARD_PINS:
            for m in re.finditer(pat, c, re.M):
                n = line_of(c, m.start())
                if "pins-ok:" not in raw[n - 1]:
                    yield f, n, "写死的引脚号：%s" % re.sub(r"\s+", " ", m.group(0))


def r4_kill(files, code, pm):
    inside = body(code[OFF], "bsp_kill")
    raised = 0
    for f, c in code.items():
        for m in re.finditer(r"\bBSP_P4_PWR_KILL\b", c):
            if not f.startswith(BSP + "src/"):
                yield f, line_of(c, m.start()), "关机脚只许 bsp 碰，要关机调 bsp_power_off()"
        for m in re.finditer(r"\b(?:gpio_set_level|bsp_pin_out)\s*\(\s*BSP_P4_PWR_KILL\s*,\s*([^)]*)\)|\bhigh\s*\(\s*BSP_P4_PWR_KILL\s*\)", c):
            if (m.group(1) or "1").strip() == "0":
                continue
            if f == OFF and inside and inside[0] <= m.start() < inside[1]:
                raised += 1
            else:
                yield f, line_of(c, m.start()), "高 = 关机，只许在 bsp_kill() 里拉高"
    if raised != 1:
        yield OFF, 1, "bsp_kill() 里应当正好有一处把 PWR_KILL 拉高，现在 %d 处" % raised


def r5_boot(files, code, pm):
    ok = re.compile(r"bsp_pins_in\(BIT64\(BSP_P4_BOOT_N\), 1, 0\)|gpio_get_level\(BSP_P4_BOOT_N\)")
    for f, c in code.items():
        for m in re.finditer(r"\bBSP_P4_BOOT_N\b", ok.sub(lambda k: " " * len(k.group(0)), c)):
            yield f, line_of(c, m.start()), "启动绑带只许「输入 + 上拉」和读"


def names_in(text):
    return set(re.findall(r"\bBSP_P4_(\w+)", text))


def r6_early(files, code, pm):
    for f in (MAIN, APP):
        if f not in code:
            yield f, 1, "没有这个文件"
            continue
        b = body(code[f], "app_main")
        first = re.search(r"\b(\w+)\s*\(", code[f][b[0]:b[1]]) if b else None
        if not first or first.group(1) != "bsp_early_run":
            yield f, line_of(code[f], b[0]) if b else 1, "app_main 的第一句必须是 bsp_early_run()"
    c = code[EARLY]
    b = body(c, "bsp_early_run")
    at = b[0]
    for what, pat in ORDER:
        m = re.compile(pat).search(c, at, b[1])
        if not m:
            yield EARLY, line_of(c, at), "bsp_early_run()：「%s」没了，或者次序不对" % what
            return
        if what == ORDER[0][0] and re.search(r"\w\s*\(", c[b[0]:m.start()]):
            yield EARLY, line_of(c, b[0]), "bsp_early_run()：第一步之前不许有别的调用"
        at = m.end()
    s = body(c, "bsp_pins_safe")
    for names, fn in ((SAFE_LOW, "low"), (SAFE_HIGH, "high")):
        got = set()
        for m in re.finditer(r"each\(([^;]*), %s\);" % fn, c[s[0]:s[1]]):
            got |= names_in(m.group(1))
        for n in sorted(set(names) - got):
            yield EARLY, line_of(c, s[0]), "bsp_pins_safe()：%s 没有置成%s" % (n, "低" if fn == "low" else "高")


def r7_hold(files, code, pm):
    for f, c in code.items():
        if f.startswith("p4/") and not f.startswith(BSP + "src/"):
            for m in re.finditer(r"\b(?:rtc_)?gpio_(?:force_)?hold_\w+\s*\(|\bgpio_deep_sleep_hold_\w+\s*\(", c):
                yield f, line_of(c, m.start()), "锁脚只许 bsp 做：锁能跨过复位，别处锁了启动时解不开"
    m = re.search(r"#define BSP_LOCK_MASK((?:.*\\\n)*.*)", code[INT])
    locked = names_in(m.group(1)) - {"SPARE_MASK"}
    for n in sorted(locked & {"C6_CHIP_PU", "C6_BOOT_WAKE"}):
        yield INT, line_of(code[INT], m.start()), "%s 不许锁：锁成低 C6 就停了，或醒来掉进下载模式" % n
    c = code[EARLY]
    b = body(c, "bsp_early_run")
    before = c[b[0]:c.find("each(BSP_LOCK_MASK, unlock)", b[0])]
    for n in sorted(locked - names_in(before) - set(SAFE_LOW) - set(SAFE_HIGH)):
        yield EARLY, line_of(c, b[0]), "%s 会被锁，但解锁前没配好，解开时会有毛刺" % n


def r8_restart(files, code, pm):
    for f, c in code.items():
        if not f.startswith("p4/") or f == OFF or f.startswith("p4/test_apps/") and f != APP:
            continue
        for m in re.finditer(r"\besp_restart(?:_noos)?\s*\(", c):
            yield f, line_of(c, m.start()), "改成 bsp_reboot()，或走核心的 pn_sys_port_t.reboot"


def r9_config(files, code, pm):
    pins = gen_pins.p4_by_name(pm)
    for f in sorted(files):
        if not f.startswith("p4/") or not os.path.basename(f).startswith("sdkconfig.defaults"):
            continue
        got = {}
        for n, line in enumerate(files[f].split("\n"), 1):
            m = re.match(r"\s*(?:(CONFIG_\w+)=(.*)|# (CONFIG_\w+) is not set)\s*$", line)
            if m:
                got[m.group(1) or m.group(3)] = (n, (m.group(2) or "n").strip())
        for k, name in CFG_PINS.items():
            if k in got and got[k][1] != str(pins[name]):
                yield f, got[k][0], "%s=%s，但 %s 是 GPIO%d" % (k, got[k][1], name, pins[name])
            if k not in got and f == CFG:
                yield f, 1, "缺 %s=%d" % (k, pins[name])
        for k, (want, why) in CFG_MUST.items():
            if k in got and got[k][1] != want or k not in got and f == CFG:
                yield f, got.get(k, (1,))[0], "%s 必须写成 %s：%s" % (k, want, why)


RULES = [("R1", r1_reset_pin), ("R2", r2_sdmmc), ("R3", r3_hard_pins), ("R4", r4_kill), ("R5", r5_boot),
         ("R6", r6_early), ("R7", r7_hold), ("R8", r8_restart), ("R9", r9_config)]


def check(files, pm):
    code = {f: strip(t) for f, t in files.items() if not os.path.basename(f).startswith("sdkconfig")}
    return [(rid, f, n, why) for rid, fn in RULES for f, n, why in fn(files, code, pm)]


# ---------- 反例：（该被哪条抓到, 文件, 原文, 改成） ----------

BAD = [
    ("R1", EARLY, "    low(BSP_P4_PWR_KILL);", "    low(BSP_P4_PWR_KILL); gpio_reset_pin(BSP_P4_PWR_KILL);"),
    ("R1", OFF, "    quiet(BSP_QUIET_SCREEN);", "    quiet(BSP_QUIET_SCREEN); gpio_reset_pin(what);"),
    ("R2", OFF, "    quiet(BSP_QUIET_SD);", "    quiet(BSP_QUIET_SD); sdmmc_host_deinit();"),
    ("R3", OFF, "gpio_hold_en(BSP_P4_ELV_CTRL);", "gpio_hold_en(6);"),
    ("R3", OFF, "gpio_hold_en(BSP_P4_ELV_CTRL);", "gpio_hold_en(GPIO_NUM_6);"),
    ("R3", BSP + "src/bsp_nfc.c", ".sda_io_num = BSP_P4_NFC_SDA", ".sda_io_num = 26"),
    ("R3", EARLY, ".pin_bit_mask = BIT64(gpio)", ".pin_bit_mask = 1ULL << 8"),
    ("R3", EARLY, ".pin_bit_mask = BIT64(gpio)", ".pin_bit_mask = 0x100"),
    ("R4", EARLY, "low(BSP_P4_PWR_KILL);", "high(BSP_P4_PWR_KILL);"),
    ("R4", OFF, "gpio_set_level(BSP_P4_PWR_KILL, 1);", "gpio_set_level(BSP_P4_PWR_KILL, 0);"),
    ("R4", MAIN, "    nvs_start();", "    nvs_start(); gpio_set_level(BSP_P4_PWR_KILL, 1);"),
    ("R5", EARLY, "bsp_pins_in(BIT64(BSP_P4_BOOT_N), 1, 0);", "bsp_pin_out(BSP_P4_BOOT_N, 1);"),
    ("R5", EARLY, "bsp_pins_in(BIT64(BSP_P4_BOOT_N), 1, 0);", "bsp_pins_in(BIT64(BSP_P4_BOOT_N), 0, 1);"),
    ("R6", MAIN, "const bsp_boot_t *b = bsp_early_run();", "nvs_start(); const bsp_boot_t *b = bsp_early_run();"),
    ("R6", EARLY, "    high(BSP_P4_SD_PWR_EN_N);\n", ""),
    ("R6", EARLY, "BIT64(BSP_P4_ELV_CTRL) | BIT64(BSP_P4_MOTOR_EN)", "BIT64(BSP_P4_ELV_CTRL)"),
    ("R6", EARLY, "bsp_kill();\n    }\n    /* 11", "}\n    /* 11"),
    ("R7", INT, "#define BSP_LOCK_MASK (", "#define BSP_LOCK_MASK (BIT64(BSP_P4_C6_CHIP_PU) | "),
    ("R7", INT, "#define BSP_LOCK_MASK (", "#define BSP_LOCK_MASK (BIT64(BSP_P4_TP_SDA) | "),
    ("R7", MAIN, "    nvs_start();", "    nvs_start(); gpio_hold_en(BSP_P4_AMP_SD);"),
    ("R8", MAIN, "    nvs_start();", "    nvs_start(); esp_restart();"),
    ("R9", CFG, HOSTED + "SDIO_PIN_CLK=28", HOSTED + "SDIO_PIN_CLK=18"),
    ("R9", CFG, HOSTED + "TRANSPORT_RESTART_ON_FAILURE=n", HOSTED + "TRANSPORT_RESTART_ON_FAILURE=y"),
]


def selftest(files, pm):
    missed = 0
    for rid, f, old, new in BAD:
        assert files[f].count(old) >= 1, "反例过时了：%s 里找不到 %r" % (f, old)
        broken = dict(files)
        broken[f] = files[f].replace(old, new, 1)
        if rid not in {r for r, _, _, _ in check(broken, pm)}:
            missed += 1
            print("漏了 %s：%s 里把 %r 改成 %r" % (rid, f, old, new))
    print("反例 %d 个，漏 %d 个" % (len(BAD), missed))
    return 1 if missed else 0


def main():
    pm, _ = gen_pins.load()
    files = read_all()
    found = check(files, pm)
    for rid, f, n, why in found:
        print("%s firmware/%s:%d %s" % (rid, f, n, why))
    print("扫了 %d 个文件，%d 处问题" % (len(files), len(found)))
    if found or sys.argv[1:] != ["--selftest"]:
        return 1 if found else 0
    return selftest(files, pm)


if __name__ == "__main__":
    sys.exit(main())
