#!/usr/bin/env python3
"""把仿真器日志里的画面一张张转成 PNG，再和 Mac 上截的比。用法：shots.py 日志 输出目录 [Mac 的截图目录]
两边的 FreeType 版本不同，字的边缘会差一点，所以报的是「差得明显的点」占多少；动画里的画面差多少没有意义。"""
import os, re, subprocess, sys

log, out, mac = sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None
conv = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../../p4/test_apps/display/tools/shot2png.py")
names, cur = [], None
for line in open(log, encoding="utf-8", errors="replace"):
    if line.startswith("SCENE "):
        names.append(line.split()[1])
        cur = open(os.path.join(out, names[-1] + ".txt"), "w")
    elif cur:
        cur.write(line)
        if line.startswith("SHOT END"):
            cur.close()
            cur = None
if cur:
    cur.close()
for n in names[:]:
    t = os.path.join(out, n + ".txt")
    if subprocess.run([sys.executable, conv, t, os.path.join(out, n + ".png")], stdout=subprocess.DEVNULL).returncode:
        print("  %s 没收全" % n)
        names.remove(n)
    os.remove(t)
print("%d 张画面 → %s" % (len(names), os.path.abspath(out)))
if mac:
    import numpy as np
    from PIL import Image
    for n in names:
        m = os.path.join(mac, n + ".png")
        if not os.path.exists(m):
            continue
        a, b = (np.asarray(Image.open(p).convert("RGB")).astype(int) for p in (os.path.join(out, n + ".png"), m))
        d = np.abs(a - b).max(axis=2)
        print("  %-22s 差得明显的点 %5.2f%%，最大差 %d" % (n, (d > 48).mean() * 100, d.max()))
