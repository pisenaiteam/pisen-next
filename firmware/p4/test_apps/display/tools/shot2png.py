#!/usr/bin/env python3
"""把测试工程从串口倒出来的画面（SHOT … SHOT END）转成 PNG。用法：shot2png.py 串口日志 输出.png
日志里有几张就转最后一张。"""
import re, struct, sys, zlib

lines = [l.strip() for l in open(sys.argv[1], encoding="utf-8", errors="replace")]
start = max(i for i, l in enumerate(lines) if re.match(r"SHOT \d+ \d+$", l))
w, h = map(int, lines[start].split()[1:])
rows, crc = [], 0
for l in lines[start + 1:]:
    if l.startswith("SHOT END"):
        _, _, ret, want = l.split()
        break
    if l == "=":
        rows.append(rows[-1])
    elif re.fullmatch(r"([0-9A-F]{6})+", l):
        rows.append(b"".join(bytes.fromhex(l[i + 4:i + 6] + l[i + 2:i + 4]) * (int(l[i:i + 2], 16) + 1) for i in range(0, len(l), 6)))
    else:
        continue        # 中间夹进来的日志行
    crc = zlib.crc32(rows[-1], crc)
else:
    sys.exit("画面没倒完")
if int(ret) or len(rows) != h or any(len(r) != w * 2 for r in rows) or crc != int(want, 16):
    sys.exit("画面不完整：返回 %s，%d 行，校验 %08X / %s" % (ret, len(rows), crc, want))

def rgb(row):
    out = bytearray(b"\0")
    for (p,) in struct.iter_unpack("<H", row):
        r, g, b = p >> 11, p >> 5 & 63, p & 31
        out += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))
    return bytes(out)

def chunk(t, d):
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))

png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
png += chunk(b"IDAT", zlib.compress(b"".join(map(rgb, rows)), 9)) + chunk(b"IEND", b"")
open(sys.argv[2], "wb").write(png)
print("%s  %d×%d" % (sys.argv[2], w, h))
