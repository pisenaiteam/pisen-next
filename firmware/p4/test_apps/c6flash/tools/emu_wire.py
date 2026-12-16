#!/usr/bin/env python3
"""emu.sh 用的接线。仿真器的启动方式在进程启动时就定死，一颗 C6 没法先进下载模式、再跑固件，所以拿两颗扮一颗：
  「烧」那颗一直在下载模式，接 P4 的串口 1；「跑」那颗接 P4 的 SDIO，一开始是空片。

这里补上两样仿真器里没有的：
  · 复位线。P4 每次重新进下载模式，头一句一定是 SYNC，看到它就先把「烧」那颗复位，丢掉上一回的 stub 和波特率。
  · 同一块闪存。P4 说烧好了，就把「烧」那颗的闪存整个搬给「跑」那颗，再复位。反过来，「跑」那颗每次启动好，
    就把它的 nvs 和 otadata 搬回「烧」那颗：C6 的引导程序头一次启动会往 otadata 记一条，真板子上下一次烧就会碰到。
配对密钥那一段（C6 的 nvs）事先放了记号，第一次搬的时候核对还在不在。
最后一个参数是要不要捣乱：线差 = 只要提速就再也不通；断电 = 应用写到一半时 P4 突然重启一次；
不通 = C6 的固件是好的，可 SDIO 一直连不上（按住「跑」那颗的复位），等 P4 看出「问题不在固件」才放开。
"""
import socket, sys, time

uart_p4, uart_c6, ctl_burn, ctl_run, ctl_p4 = (int(x) for x in sys.argv[1:6])
log, work, trick = sys.argv[6:9]
END, SYNC, DATA, BAUD = 0xC0, 0x08, 0x03, 0x0F
MARK = bytes((i * 7 + 1) & 0xFF for i in range(0x6000))


def say(s): print(f'{time.time() - T0:7.2f}  {s}', flush=True)


def dial(port):
    for _ in range(600):
        try:
            s = socket.create_connection(('127.0.0.1', port))
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            return s
        except OSError: time.sleep(0.1)
    sys.exit(f'{port} 连不上')


def ctl(port, *cmds):
    s = dial(port)
    s.sendall(''.join(c + '\n' for c in cmds).encode()); s.shutdown(socket.SHUT_WR)
    out = b''
    while b := s.recv(4096): out += b
    lines = out.decode().split('\n')[:len(cmds)]
    if any(x.split()[:1] != ['ok'] for x in lines): sys.exit(f'控制口 {cmds} 回了 {lines}')


def drain(s, until, sec):
    """读到出现这一句为止。ROM 的开场白不转给 P4：真板子上那时 P4 还没松开启动脚，收到的都丢掉了。"""
    got, end = b'', time.time() + sec
    while until not in got and time.time() < end:
        s.settimeout(0.5)
        try: got += s.recv(4096)
        except TimeoutError: pass
    if until not in got: sys.exit(f'ROM 没有进下载模式：{got[-200:]}')


T0 = time.time()
open(work + '/mark.bin', 'wb').write(MARK)
ctl(ctl_burn, f'write-region 0x9000 {work}/mark.bin')
if trick == '不通': ctl(ctl_run, 'en low')
c6, p4 = dial(uart_c6), dial(uart_p4)
tail = open(log, 'rb')
frame, last, sessions, cmds, up, down, moved = bytearray(), None, 0, {}, 0, 0, 0
text, deaf, cut, kept = b'', False, trick == '断电', None
if trick == '不通': ctl(ctl_burn, f'read-region 0 0x400000 {work}/was.bin')
while True:
    busy = False
    for s in (p4, c6):
        s.settimeout(0.002)
        try: b = s.recv(65536)
        except TimeoutError: continue
        if not b: sys.exit(0)
        busy = True
        if s is c6:
            down += len(b)
            if not deaf: p4.sendall(b)
            continue
        up += len(b)
        for x in b:                             # 只为了认命令：帧头第 2 个字节。转发的还是原样
            if x != END: frame.append(x); continue
            if len(frame) >= 8 and frame[0] == 0:
                cmd = frame[1]
                if cmd == SYNC != last:
                    sessions += 1
                    deaf = False
                    ctl(ctl_burn, 'reset')
                    drain(c6, b'uart0 download', 10)
                    say(f'第 {sessions} 次进下载模式')
                cmds[cmd] = cmds.get(cmd, 0) + 1
                last = cmd
                if cmd == BAUD and trick == '线差': deaf = True; say('提速以后不通了')
                if cut and cmds.get(DATA, 0) == 200: cut = False; ctl(ctl_p4, 'reset'); say('P4 断电重启')
            frame.clear()
        c6.sendall(b)
    b = tail.read()
    if b:
        text += b
        while b'\n' in text:
            line, text = text.split(b'\n', 1)
            if 'radio: C6 报到'.encode() in line:
                ctl(ctl_run, f'read-region 0x9000 0x8000 {work}/small.bin')
                ctl(ctl_burn, f'write-region 0x9000 {work}/small.bin')
            if '问题不在固件。'.encode() in line and kept is None:
                ctl(ctl_burn, f'read-region 0 0x400000 {work}/flash.bin')
                kept = open(work + '/flash.bin', 'rb').read() == open(work + '/was.bin', 'rb').read()
                if not kept: sys.exit('好好的 C6 被改过了')
                n = ' '.join(f'{k:02X}×{v}' for k, v in sorted(cmds.items()))
                say(f'P4 看出固件没坏，4 MB 闪存一个字节都没动；P4 发 {up} 字节，收 {down} 字节；命令 {n}')
                cmds, up, down, moved = {}, 0, 0, 1
                ctl(ctl_run, 'en high')
            if 'C6 固件'.encode() in line and '烧好了'.encode() in line:
                n = ' '.join(f'{k:02X}×{v}' for k, v in sorted(cmds.items()))
                say(f'烧好一遍：P4 发 {up} 字节，收 {down} 字节；命令 {n}')
                cmds, up, down = {}, 0, 0
                if moved: continue
                moved = 1
                ctl(ctl_burn, f'read-region 0 0x400000 {work}/flash.bin')
                f = open(work + '/flash.bin', 'rb').read()
                if f[0x9000:0xF000] != MARK: sys.exit('配对密钥那一段被动过了')
                ctl(ctl_run, f'write-region 0 {work}/flash.bin', 'reset')
                say('配对密钥那一段原样；闪存交给跑固件的那颗')
    elif not busy: time.sleep(0.001)
