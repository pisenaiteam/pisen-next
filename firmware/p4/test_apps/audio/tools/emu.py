#!/usr/bin/env python3
"""在 esp-emu 里跑测试工程，再在电脑上核对声音。只用标准库 + Homebrew 的 libopus。

  emu.py mic   造一段四路单音喂给 I2S0，把固件打印出来的 Opus 包用 libopus 解开，看声音对不对
  emu.py spk   把固件送给功放的声音录成 WAV，量频率、音量、左右一致、有没有「咔」声

仿真器一次只能接一路 I2S，所以分两次跑。先编好：产物默认在 ~/esp/pisen-next-build/plat_audio-test。
esp-emu 1.5.0 不管开了几个 PDM 槽，都当成 (16000 Hz, 1 声道, 16 位) 来收，四声道的 WAV 它拒收。所以这里把四路
交错好写成单声道：内容和真硬件一样是「槽 0、1、2、3、0…」，只是来得慢四倍。"""
import base64, ctypes, math, os, random, struct, subprocess, sys, wave

BUILD = os.environ.get("BUILD", os.path.expanduser("~/esp/pisen-next-build/plat_audio-test"))
EMU = os.environ.get("ESP_EMU", os.path.expanduser("~/esp/pisen-next-build/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu"))
OUT = os.environ.get("OUT", os.path.expanduser("~/esp/pisen-next-build/plat_audio-emu"))
HZ = [700, 1100, 1700, 2300]        # DMA 的槽 0–3 各放一个单音，好认出哪个槽到了哪颗麦


def run(extra, log):
    os.makedirs(OUT, exist_ok=True)
    flash = os.path.join(OUT, "flash.bin")
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32p4", "merge-bin", "--pad-to-size", "16MB", "-o", flash, "@flash_args"],
                   cwd=BUILD, check=True, stdout=subprocess.DEVNULL)
    cmd = [EMU, "--chip", "esp32p4", "--firmware", flash, "--elf", os.path.join(BUILD, "audio_test.elf"), "--psram-size", "16M",
           "--timeout", os.environ.get("SEC", "600") + "s", "--exit-on", "AUDIO-TEST-DONE"] + extra
    with open(log, "wb") as f:
        code = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT).returncode
    text = open(log, encoding="utf-8", errors="replace").read()
    print("\n".join(l for l in text.splitlines() if not l.startswith("OPUS ")))
    print("仿真器退出码", code)
    return text


def tone(x, hz, fs):
    c = s = 0.0
    w = 2 * math.pi * hz / fs
    for i, v in enumerate(x):
        c += v * math.cos(w * i)
        s += v * math.sin(w * i)
    return 2 * math.hypot(c, s) / len(x) / 32768


def db(a):
    return 20 * math.log10(a + 1e-12)


def mic():
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, "in.wav")
    random.seed(1)
    with wave.open(path, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(16000)
        b = bytearray()
        for i in range(16000 * 15):                     # 慢四倍，够用一分钟
            b += struct.pack("<4h", *[int(1500 * math.sin(2 * math.pi * hz * i / 16000) + random.gauss(0, 3)) for hz in HZ])
        w.writeframes(bytes(b))
    text = run(["--i2s-wav-in", path, "--i2s-instance", "0"], os.path.join(OUT, "mic.log"))
    op = ctypes.CDLL("/opt/homebrew/lib/libopus.dylib")
    op.opus_decoder_create.restype = ctypes.c_void_p
    op.opus_decode.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int, ctypes.POINTER(ctypes.c_int16), ctypes.c_int, ctypes.c_int]
    dec = op.opus_decoder_create(16000, 1, ctypes.byref(ctypes.c_int()))
    buf, pcm, sizes = (ctypes.c_int16 * 5760)(), [], []
    for l in text.splitlines():
        if l.startswith("OPUS "):
            p = base64.b64decode(l.split()[2])
            n = op.opus_decode(dec, p, len(p), buf, 5760, 0)
            assert n == 960, "libopus 解不开固件编的包：%d" % n
            pcm += buf[:n]
            sizes.append(len(p))
    if not pcm:
        sys.exit("没有 OPUS 行")
    with wave.open(os.path.join(OUT, "mic_decoded.wav"), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(16000)
        w.writeframes(struct.pack("<%dh" % len(pcm), *pcm))
    x = pcm[16000:32000]
    print("libopus 解开 %d 包，平均 %.0f 字节、最大 %d" % (len(sizes), sum(sizes) / len(sizes), max(sizes)))
    print("第 2 秒里各单音：" + "，".join("%d Hz %.1f dBFS" % (hz, db(tone(x, hz, 16000))) for hz in HZ))


def spk():
    path = os.path.join(OUT, "out.wav")
    run(["--i2s-wav", path, "--i2s-instance", "1"], os.path.join(OUT, "spk.log"))
    with wave.open(path, "rb") as w:
        ch, fs, n = w.getnchannels(), w.getframerate(), w.getnframes()
        print("录到 %d 声道 %d Hz %d 位，%.2f s" % (ch, fs, w.getsampwidth() * 8, n / fs))
        raw = struct.unpack("<%dh" % (n * ch), w.readframes(n))
    left, right = raw[0::ch], raw[1::ch]
    # 按静音 ≥ 50 ms 切段
    seg, start, quiet = [], None, 0
    for i, (a, b) in enumerate(zip(left, right)):
        if a or b:
            if start is None:
                start = i
            quiet = 0
        elif start is not None:
            quiet += 1
            if quiet >= fs // 20:
                seg.append((start, i - quiet + 1))
                start, quiet = None, 0
    for a, b in seg:
        x = left[a:b]
        mid = x[len(x) // 3: 2 * len(x) // 3]
        diff = sum(1 for k in range(a, b) if left[k] != right[k])
        jump = max((abs(x[k] - x[k - 1]) for k in range(1, len(x))), default=0)
        best = max((tone(mid[:4800], hz, fs), hz) for hz in (1000, 1500, 2000)) if len(mid) else (0, 0)
        print("%7.3f s 起 %6.0f ms：峰值 %.1f dBFS，%d Hz 有 %.1f dBFS，左右不同 %d 点，开头 %d 结尾 %d，相邻最大跳变 %d"
              % (a / fs, (b - a) * 1000 / fs, db(max(abs(v) for v in x) / 32768), best[1], db(best[0]), diff, x[0], x[-1], jump))


if __name__ == "__main__":
    {"mic": mic, "spk": spk}[sys.argv[1] if len(sys.argv) > 1 else "spk"]()
