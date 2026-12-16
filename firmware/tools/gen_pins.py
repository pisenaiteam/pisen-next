#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从 v3_pins.json 生成 P4 和 C6 的引脚头文件，并检查这份数据自己有没有矛盾。

用法：
  gen_pins.py              重新生成两份头文件
                             P4：firmware/p4/components/bsp/include/bsp_pins_gen.h（进仓库）
                             C6：firmware/tools/out/bsp_pins_c6_gen.h（不进仓库，out/ 被 .gitignore 排除）
  gen_pins.py --c6 路径    只写 C6 那份到指定路径。C6 的 CMake 配置时调这一句，就不用把生成物放进仓库
  gen_pins.py --check      不写文件：数据自洽 + 仓库里的 P4 头文件是最新的。有问题返回 1

引脚只在 v3_pins.json 里改。它来自 V3 网表（2026-12-10），由硬件调研的脚本生成，来历写在它的 meta 里。
只用标准库；头文件不写生成时间，同一份数据生成两次逐字节相同。
"""
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
PINS_JSON = os.path.join(HERE, "v3_pins.json")
P4_HEADER = os.path.join(FW, "p4", "components", "bsp", "include", "bsp_pins_gen.h")
C6_HEADER = os.path.join(HERE, "out", "bsp_pins_c6_gen.h")

P4_GPIO_N = 55
# 1.8 V 域：P4 数据手册 v0.7 表 2-1 的 VDD_IO_0（GPIO16–23）和 VDD_IO_6（GPIO49–54），V3 上都接 1V8_AON
P4_1V8 = set(range(16, 24)) | set(range(49, 55))
# 上拉接到哪条轨、那条轨多少伏。出现表里没有的轨名就报错，逼着人来确认
RAIL_MV = {"3V25": 3250, "VCC_SD": 3250, "TP_IOVCC": 1800, "1V8_AON": 1800, "1V8_DISP": 1800}
# 会断电的轨：接到这些轨上的脚不许打开内部上拉，否则断电时倒灌
SWITCHED_RAILS = {"VCC_SD", "TP_IOVCC", "1V8_DISP", "3V0_DISP"}
# 两颗芯片之间的线：(固件名, P4 允许的方向, C6 允许的方向)
CHIP_LINKS = [
    ("C6_WAKE_HOST", {"in"}, {"out"}),
    ("C6_BOOT_WAKE", {"od_out"}, {"in"}),
    ("C6_U0RXD", {"out"}, {"in"}),
    ("C6_U0TXD", {"in"}, {"out"}),
    ("SDIO_CLK", {"out"}, {"in"}),
    ("SDIO_CMD", {"io"}, {"io"}),
    ("SDIO_D0", {"io"}, {"io"}), ("SDIO_D1", {"io"}, {"io"}),
    ("SDIO_D2", {"io"}, {"io"}), ("SDIO_D3", {"io"}, {"io"}),
]


def ident(name):
    return re.sub(r"[^A-Za-z0-9]", "_", name).upper()


def load(path=PINS_JSON):
    with open(path, "rb") as f:
        raw = f.read()
    return json.loads(raw.decode("utf-8")), hashlib.sha256(raw).hexdigest()


def c6_name(pin, alias):
    return alias.get(pin["net"], pin["net"])


def p4_by_name(pm):
    return {g["fw_name"]: g["gpio"] for g in pm["p4"]["gpios"]}


def no_reset_pins(pm):
    return sorted(g["gpio"] for g in pm["p4"]["gpios"] if g["no_gpio_reset_pin"])


def check_data(pm):
    """返回问题清单，空 = 没问题。"""
    bad = []
    alias = pm["line_alias"]
    p4 = pm["p4"]["gpios"]

    def dup(what, values):
        seen = set()
        for v in values:
            if v in seen:
                bad.append("%s 重复：%s" % (what, v))
            seen.add(v)

    dup("P4 GPIO 号", [g["gpio"] for g in p4])
    dup("P4 封装脚号", [g["pkg_pin"] for g in p4])
    dup("P4 宏名", [ident(g["fw_name"]) for g in p4])
    missing = set(range(P4_GPIO_N)) - {g["gpio"] for g in p4}
    if missing:
        bad.append("P4 少了 GPIO：%s" % sorted(missing))

    for g in p4:
        tag = "GPIO%d %s" % (g["gpio"], g["fw_name"])
        if alias.get(g["net"], g["net"]) != g["fw_name"]:
            bad.append("%s：fw_name 和 line_alias 对不上（网名 %s）" % (tag, g["net"]))
        want = 1800 if g["gpio"] in P4_1V8 else 3250
        if round(g["ds"]["vdd"] * 1000) != want:
            bad.append("%s：电压域应是 %d mV，数据写 %s V" % (tag, want, g["ds"]["vdd"]))
        for p in g["ext_pull"]:
            if p["kind"] != "上拉" or not p["effective"] or g["dir"] == "ain":
                continue
            rail = p["to"]
            if rail not in RAIL_MV:
                bad.append("%s：上拉接到没登记过的轨 %s" % (tag, rail))
            elif RAIL_MV[rail] > want:
                bad.append("%s：%s 上拉到 %s，高过这只脚的电压域 %d mV" % (tag, p["ref"], rail, want))
        # 「不许 gpio_reset_pin」：标记和说明要成对；能从接线推出来该禁的必须在清单里
        if g["no_gpio_reset_pin"] != bool(g["gpio_reset_pin_effect"]):
            bad.append("%s：no_gpio_reset_pin 和 gpio_reset_pin_effect 不成对" % tag)
        why = None
        if any(p["kind"] == "上拉" and p["to"] in SWITCHED_RAILS for p in g["ext_pull"]):
            why = "外部上拉接在会断电的轨上"
        elif g["dir"] == "out" and g["active"].startswith("高="):
            why = "高电平就会动作的使能脚"
        if why and not g["no_gpio_reset_pin"]:
            bad.append("%s：%s，却没列进「不许 gpio_reset_pin」清单" % (tag, why))
        if g["kind"] == "spare" and (g["peers"] or g["ext_pull"]):
            bad.append("%s：标成空脚，却有外部连接" % tag)

    c6 = pm["c6"]["pins"]
    c6_io = [p for p in c6 if p["gpio"] is not None]
    dup("C6 封装脚号", [p["pin"] for p in c6])
    dup("C6 GPIO 号", [p["gpio"] for p in c6_io])
    dup("C6 宏名", [ident(c6_name(p, alias)) for p in c6_io])

    p4n = {g["fw_name"]: g for g in p4}
    c6n = {c6_name(p, alias): p for p in c6_io}
    for name, pd, cd in CHIP_LINKS:
        if name not in p4n or name not in c6n:
            bad.append("两芯片之间的线 %s 只有一头" % name)
            continue
        if p4n[name]["dir"] not in pd or c6n[name]["dir"] not in cd:
            bad.append("%s 方向不配对：P4 %s，C6 %s" % (name, p4n[name]["dir"], c6n[name]["dir"]))
    return bad


def _mask(pins):
    return "0x%014XULL" % sum(1 << n for n in pins)


def _head(chip, digest, pm):
    return [
        "/* 由 firmware/tools/gen_pins.py 从 firmware/tools/v3_pins.json 生成，不要手改。",
        " * 数据：%s，%s。 */" % (pm["meta"]["version"], pm["meta"]["generated"]),
        "#pragma once",
        "",
        "#define BSP_%s_PINMAP_SHA256 \"%s\"" % (chip, digest),
        "",
    ]


def _oneline(s):
    return s.replace("\n", " ").replace("*/", "* /").strip()


def build_p4(pm, digest):
    gpios = sorted(pm["p4"]["gpios"], key=lambda g: g["gpio"])
    out = _head("P4", digest, pm)
    out.append("/* 名字 = 网名去掉 _P4 后缀。带「1.8 V」的脚高电平门限 1.35 V，别接 3.3 V 的东西；其余是 3.25 V 域。 */")
    for g in gpios:
        note = "%s；%s" % (_oneline(g["use"]), _oneline(g["active"])) if g["active"] != "—" else _oneline(g["use"])
        if g["gpio"] in P4_1V8:
            note += "；1.8 V"
        if g["no_gpio_reset_pin"]:
            note += "；禁 gpio_reset_pin"
        out.append("#define BSP_P4_%-14s %2d  /* %s */" % (ident(g["fw_name"]), g["gpio"], note))
    nr = no_reset_pins(pm)
    out += [
        "",
        "/* 不许对这 %d 只脚调 gpio_reset_pin()：IDF 6.1 的实现会打开内部 45 kΩ 上拉" % len(nr),
        " * （esp_driver_gpio/src/gpio.c L496–515）。GPIO8 被拉上去就整机关机。逐脚后果见调研 08 §2.3。 */",
        "#define BSP_P4_NO_RESET_MASK   %s" % _mask(nr),
        "#define BSP_P4_1V8_MASK        %s" % _mask(P4_1V8),
        "",
        "/* 空脚：启动早期一律输出低，免得悬空输入耗电 */",
        "#define BSP_P4_SPARE_MASK      %s" % _mask(g["gpio"] for g in gpios if g["kind"] == "spare"),
        "",
        "/* 全部 %d 只脚：X(GPIO 号, 名字, 方向)。点亮和自检时打印用 */" % len(gpios),
        "#define BSP_P4_PIN_TABLE(X) \\",
    ]
    out.append(" \\\n".join('    X(%d, "%s", "%s")' % (g["gpio"], g["fw_name"], g["dir"]) for g in gpios))
    out.append("")
    return "\n".join(out)


def build_c6(pm, digest):
    alias = pm["line_alias"]
    pins = sorted((p for p in pm["c6"]["pins"] if p["gpio"] is not None), key=lambda p: p["gpio"])
    out = _head("C6", digest, pm)
    out.append("/* 名字 = 网名去掉 _C6 后缀，和 P4 那份同名的就是同一根线。全部 3.25 V。 */")
    for p in pins:
        note = _oneline(p["use"])
        if p["active"] != "—":
            note += "；" + _oneline(p["active"])
        out.append("#define BSP_C6_%-14s %2d  /* %s */" % (ident(c6_name(p, alias)), p["gpio"], note))
    out += [
        "",
        "/* 空脚：启动早期一律输出低。GPIO13 复位后默认带 USB 上拉，要先经 gpio_config() 关掉 */",
        "#define BSP_C6_SPARE_MASK      %s" % _mask(p["gpio"] for p in pins if p["kind"] == "spare"),
        "",
    ]
    return "\n".join(out)


def write(path, text):
    d = os.path.dirname(os.path.abspath(path))
    os.makedirs(d, exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def main(argv):
    pm, digest = load()
    bad = check_data(pm)
    for b in bad:
        print("引脚数据有问题：" + b)
    if bad:
        return 1
    if argv[:1] == ["--c6"]:
        if len(argv) != 2:
            print(__doc__)
            return 2
        write(argv[1], build_c6(pm, digest))
        return 0
    p4 = build_p4(pm, digest)
    if argv == ["--check"]:
        old = open(P4_HEADER, encoding="utf-8").read() if os.path.exists(P4_HEADER) else ""
        if old != p4:
            print("bsp_pins_gen.h 不是最新的，跑一次 firmware/tools/gen_pins.py")
            return 1
        print("引脚：P4 %d 只、C6 %d 只，数据自洽，头文件是最新的（%s）" % (
            len(pm["p4"]["gpios"]), sum(p["gpio"] is not None for p in pm["c6"]["pins"]), digest[:12]))
        return 0
    if argv:
        print(__doc__)
        return 2
    write(P4_HEADER, p4)
    write(C6_HEADER, build_c6(pm, digest))
    print("写好了：\n  %s\n  %s" % (P4_HEADER, C6_HEADER))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
