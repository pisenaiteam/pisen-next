#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""在官方仿真器 esp-emu 里跑主工程的开机判定和点亮工程的菜单，看该出现的话有没有出现。

用法：emu.py [--main <主工程构建目录>] [--test <点亮工程构建目录>] [场景名…]
      两个目录都要先编好；不写就用 docs/交接/bsp.md 里那两个。要先 . <IDF>/export.sh（用里面的 esptool 和 nvs 工具）。

仿真器里电池恒为 3.14 V、没接东西的脚都读成高，所以用 gdb 在函数入口顶掉返回值，装成别的电压和按键。
它的 P4 没有 LP 定时器：轻睡、深睡醒不过来；也不认强制下载位。速度、时序、供电都不算数，那些要上板看。
"""
import argparse
import glob
import os
import re
import select
import socket
import subprocess
import sys
import tempfile
import time

OUT = os.path.expanduser("~/esp/pisen-next-build")
EMU = os.environ.get("PN_EMU", OUT + "/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu")
NVS_AT, NVS_SIZE = 0x11000, 0xC000                  # partitions.csv 的 nvs

# 断点一到就顶掉返回值。%s 是返回值的写法
HOOK = "break %s\ncommands\nsilent\n%s\ncontinue\nend\n"
BATT_OK = HOOK % ("bsp_batt_pin_mv", "return 1300")                     # 脚上 1.3 V = 电池 3.9 V
HELD = HOOK % ("bsp_keys_raw", "return (unsigned char)1")               # 左键一直按着
TAP = "set $k = 0\n" + HOOK % (                                         # 按 0.5 秒松开
    "bsp_keys_raw", "set $k = $k + 1\nif $k < 100\nreturn (unsigned char)1\nelse\nreturn (unsigned char)0\nend")
EACH_KEY = "set $me = 0\nset $k = 0\n" + HOOK % ("one_key", "set $me = 1 << $a0\nset $k = 0") + HOOK % (
    "bsp_keys_raw", "set $k = $k + 1\nif $k > 5 && $k < 66\nreturn (unsigned char)$me\nelse\nreturn (unsigned char)0\nend")
TAG = ["--i2c-dev", "0:0x55,fill=0,reg=0x00=0x04,reg=0x0c=0xE1,reg=0x0d=0x10,reg=0x0e=0x6D"]

BOOTED = r"main: 电池 3900 mV"
KILLED = r"拉高 GPIO8 后 500 ms 还没断电"           # 仿真器断不了电，看到这句就是走到了关机
# 名字, 哪个镜像, 出过厂吗, gdb, 仿真器参数, 控制台, 按键, 该出现的, 不该出现的, 最多几秒
CASES = [
    ("没出过厂_直接开机", "main", False, BATT_OK, [], "uart0", "", [BOOTED], [r"等长按", KILLED], 20),
    ("出过厂_没按着_断电", "main", True, BATT_OK, [], "uart0", "", [r"等长按满 2200 ms", KILLED], [BOOTED], 20),
    ("出过厂_按半秒_断电", "main", True, BATT_OK + TAP, [], "uart0", "", [r"等长按满 2200 ms", KILLED], [BOOTED], 90),
    ("出过厂_按满_开机", "main", True, BATT_OK + HELD, [], "uart0", "", [r"等长按满 2200 ms", BOOTED], [KILLED], 180),
    ("电太低_断电", "main", False, "", [], "uart0", "", [KILLED], [BOOTED], 20),
    ("点亮_自动项", "test", False, BATT_OK, TAG, "usb-cdc", "a",
     [r"\[过\]\s+chip.rev", r"\[过\]\s+flash.qe", r"\[过\]\s+mem.rw", r"\[过\]\s+pwr.vbat", r"\[过\]\s+nfc.tag",
      r"\[过\]\s+nfc.rw", r"自动的跑完了"], [], 60),
    ("点亮_灯和马达", "test", False, BATT_OK, [], "usb-cdc", "lyyymyp", [r"\[过\]\s+录音灯", r"对方有急事", r"54  I2S_WS"], [], 120),
    ("点亮_三颗键", "test", False, BATT_OK + EACH_KEY, [], "uart0", "kp",
     [r"\[过\]\s+key.left", r"\[过\]\s+key.right", r"\[过\]\s+key.ai", r"54  I2S_WS"], [], 200),
    ("点亮_出厂标志和重启", "test", False, BATT_OK, [], "uart0", "fyryp",
     [r"这次启动：软件重启；上次结束：重启", r"出厂标志 有", r"54  I2S_WS"], [r"等长按"], 90),
    ("点亮_关机", "test", False, BATT_OK, [], "uart0", "qy", [r"bsp.off: 关机，原因 3", KILLED], [], 60),
]
PROMPT = re.compile(r"(^|\n)> $|y / n：$|按 y：$")


def tool(pattern):
    found = sorted(glob.glob(os.path.expanduser(pattern)))
    if not found:
        sys.exit("找不到 " + pattern)
    return found[-1]


GDB = tool("~/esp/tools-mosaico-v6.1/tools/riscv32-esp-elf-gdb/*/riscv32-esp-elf-gdb/bin/riscv32-esp-elf-gdb-no-python")


def image(build, shipped, tmp):
    """合成 16 MB 整片镜像；要「出过厂」的话再写一个只有出厂标志的 nvs。"""
    path = os.path.join(tmp, "flash.bin")
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32p4", "merge-bin", "--pad-to-size", "16MB", "-o", path, "@flash_args"],
                   cwd=build, check=True, stdout=subprocess.DEVNULL)
    if shipped:
        csv, nvs = os.path.join(tmp, "nvs.csv"), os.path.join(tmp, "nvs.bin")
        with open(csv, "w") as f:
            f.write("key,type,encoding,value\npn_fac,namespace,,\nshipped,data,u8,1\n")
        gen = os.environ["IDF_PATH"] + "/components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py"
        subprocess.run([sys.executable, gen, "generate", csv, nvs, hex(NVS_SIZE)], check=True, stdout=subprocess.DEVNULL)
        with open(path, "r+b") as f, open(nvs, "rb") as n:
            f.seek(NVS_AT)
            f.write(n.read())
    return path


def listening(port):
    # 不能去连一下试试：一连上它就从暂停里跑起来了
    return subprocess.run(["lsof", "-nP", "-iTCP:%d" % port, "-sTCP:LISTEN"], stdout=subprocess.DEVNULL).returncode == 0


def run(case, builds, tmp):
    name, which, shipped, hooks, args, console, keys, want, never, sec = case
    build = builds[which]
    elf = os.path.join(build, {"main": "pisen_next_p4.elf", "test": "bsp_test.elf"}[which])
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    emu = subprocess.Popen([EMU, "--chip", "esp32p4", "--firmware", image(build, shipped, tmp), "--elf", elf, "--psram-size", "16M",
                            "--log-color", "never", "--console", console, "--gdb", str(port), "--gdb-halt"] + args,
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    while not listening(port):
        if emu.poll() is not None:
            return "仿真器没起来", ""
    script = os.path.join(tmp, "hook.gdb")
    with open(script, "w") as f:
        f.write("set confirm off\nset pagination off\ntarget remote :%d\n%scontinue\n" % (port, hooks))
    gdb = subprocess.Popen([GDB, "-batch", "-x", script, elf], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    text, seen, todo, end = "", 0, list(keys), time.time() + sec
    while time.time() < end:
        if select.select([emu.stdout], [], [], 0.2)[0]:
            b = os.read(emu.stdout.fileno(), 65536)
            if not b:
                break
            text += b.decode("utf-8", "replace").replace("\r", "")
        if todo and PROMPT.search(text[seen:]):
            seen = len(text)
            emu.stdin.write(todo.pop(0).encode())
            emu.stdin.flush()
        if not todo and all(re.search(p, text) for p in want):
            end = min(end, time.time() + 1.5)       # 再等一会儿，看有没有不该出现的
    emu.kill()
    gdb.kill()
    missing = [p for p in want if not re.search(p, text)]
    extra = [p for p in never + [r"Guru Meditation", r"abort\(\)"] if re.search(p, text)]
    why = "；".join(["没出现 " + p for p in missing] + ["不该出现 " + p for p in extra])
    return why, text


def main():
    a = argparse.ArgumentParser(description="见文件开头")
    a.add_argument("--main", default=OUT + "/fw-p4-bsp")
    a.add_argument("--test", default=OUT + "/bsp-testapp")
    a.add_argument("names", nargs="*")
    o = a.parse_args()
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        for c in CASES:
            if o.names and c[0] not in o.names:
                continue
            t = time.time()
            why, text = run(c, {"main": o.main, "test": o.test}, tmp)
            print("%s %s  %.0f 秒%s" % ("没过" if why else "通过", c[0], time.time() - t, "  " + why if why else ""), flush=True)
            if why:
                bad += 1
                print("    " + "\n    ".join(text.split("\n")[-25:]))
    print("没过 %d 个" % bad)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
