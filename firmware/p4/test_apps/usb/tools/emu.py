#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""不用板子：官方仿真器 esp-emu 跑这个工程，这个脚本自己当电脑 —— 枚举、打开两个串口、按扇区读录音盘。
串口那头说话用的就是 tools/pn_usb.py 的代码。

  emu.py build   编（排队走 tools/heavy.sh，跳过开机判定）再跑
  emu.py         只跑，约一分钟

仿真器把芯片的 USB 口接到一个 TCP 口上，一次传输一条消息，格式见 espressif/esp-emulator 仓库的
proto/esp_cosim.proto 和 docs/guides/HOST-INTERFACES.md。它不仿真包、挂起和总线复位，所以拔线、电脑睡着测不了；
速度和时序也不算数。只用标准库；合并镜像要 ESP-IDF 环境里的 esptool。
"""
import os
import random
import socket
import struct
import subprocess
import sys
import threading
import time

sys.dont_write_bytecode = True
PROJ = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.normpath(os.path.join(PROJ, '..', '..', '..', '..'))
sys.path.insert(0, os.path.join(SRC, 'tools'))
import pn_usb as pn                                                     # noqa: E402

HOME = os.path.expanduser('~/esp/pisen-next-build')
BUILD = os.environ.get('BUILD', HOME + '/plat_usb-emu')
EMU = os.environ.get('ESP_EMU', HOME + '/tools/esp-emu/esp-emu-1.5.0-aarch64-apple-darwin/esp-emu')
IDF = os.environ.get('PN_IDF', os.path.expanduser('~/esp/idf-mosaico-v6.1'))
TOOLS = os.environ.get('PN_IDF_TOOLS', os.path.expanduser('~/esp/tools-mosaico-v6.1'))
CARD_MB = 96
SECTORS = CARD_MB * 2048


# ==================== protobuf，只够用 ====================

def varint(n):
    out = b''
    while n > 127:
        out, n = out + bytes([n & 127 | 128]), n >> 7
    return out + bytes([n])


def num(field, v):
    return varint(field << 3) + varint(v)


def blob(field, b):
    return varint(field << 3 | 2) + varint(len(b)) + b


def parse(b):
    """{字段号: 最后一个值}。只认整数和一段字节两种，用到的几条消息里没有别的。"""
    out, i = {}, 0

    def take():
        nonlocal i
        n = shift = 0
        while True:
            n, shift, i = n | (b[i] & 127) << shift, shift + 7, i + 1
            if b[i - 1] < 128:
                return n
    while i < len(b):
        key = take()
        v = take()
        if key & 7 == 2:
            v, i = b[i:i + v], i + v
        out[key >> 3] = v
    return out


# ==================== 电脑的三个角色 ====================

OK, STALL = 1, 2                        # UsbStatus


class Bus:
    """总线。start 发起一次传输，wait 等它的结果；不同端点可以同时进行。"""

    def __init__(self, port):
        for _ in range(200):
            try:
                self.s = socket.create_connection(('127.0.0.1', port))
                break
            except OSError:
                time.sleep(0.1)
        self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.mu, self.cv, self.id, self.done, self.link, self.dead = threading.Lock(), threading.Condition(), 0, {}, {}, False
        self._send(blob(4, num(1, 1) + blob(2, b'pc') + blob(3, blob(24, b''))))           # Register：我来当 0 号口（高速）的主机
        threading.Thread(target=self._run, daemon=True).start()

    def _send(self, msg):
        with self.mu:
            self.s.sendall(struct.pack('<I', len(msg)) + msg)

    def _run(self):
        f = self.s.makefile('rb')
        while not self.dead:
            head = f.read(4)
            m = f.read(struct.unpack('<I', head)[0]) if len(head) == 4 else b''
            with self.cv:
                e = parse(m[2 + struct.unpack('<H', m[:2])[0]:]) if m else {}               # 前面是主题，用不着
                self.dead = not m
                if 43 in e:                                                                 # UsbLink
                    self.link = parse(e[43])
                if 45 in e:                                                                 # UsbResult
                    r = parse(e[45])
                    self.done[r[1]] = (r.get(2), r.get(3, b''))
                self.cv.notify_all()

    def until(self, f, seconds):
        with self.cv:
            if not self.cv.wait_for(lambda: self.dead or f(), seconds) or self.dead:
                raise OSError('仿真器退了' if self.dead else '%d 秒没有动静' % seconds)

    def start(self, ep, data=b'', size=0, setup=b''):
        with self.cv:
            self.id += 1
            i = self.id
        self._send(blob(44, num(1, i) + num(2, ep) + blob(3, setup) + blob(4, data) + num(5, size)))    # UsbTransfer
        return i

    def wait(self, i, seconds=120):
        self.until(lambda: i in self.done, seconds)
        with self.cv:
            return self.done.pop(i)

    def ctl(self, kind, req, value, index, size=0):
        return self.wait(self.start(0, setup=struct.pack('<BBHHH', kind, req, value, index, size)))


class Serial:
    """一个虚拟串口，装成 pyserial 的样子。stuck = 开着，但是不读。"""

    def __init__(self, bus, itf, ep):
        self.bus, self.itf, self.ep, self.buf, self.cv, self.stuck = bus, itf, ep, bytearray(), threading.Condition(), False
        self.dtr(True)
        threading.Thread(target=self._run, daemon=True).start()

    def dtr(self, on):
        self.bus.ctl(0x21, 0x22, 3 if on else 0, self.itf)

    def _run(self):
        try:
            while True:
                d = self.bus.wait(self.bus.start(0x80 | self.ep, size=16384), 3600)[1]
                with self.cv:
                    self.buf += d
                    self.cv.notify_all()
                    self.cv.wait_for(lambda: not self.stuck)
        except OSError:
            pass

    def hold(self, on):
        with self.cv:
            self.stuck = on
            self.cv.notify_all()

    @property
    def in_waiting(self):
        return len(self.buf)

    def read(self, n=1):
        with self.cv:
            self.cv.wait_for(lambda: self.buf, 0.05)
            out = bytes(self.buf[:n])
            del self.buf[:n]
            return out

    def write(self, data):
        for i in range(0, len(data), 65536):
            if self.bus.wait(self.bus.start(self.ep, data[i:i + 65536]))[0] != OK:
                raise OSError('写不进去')


class Disk:
    """读卡器：USB 大容量存储的批量传输，命令是 SCSI。"""

    def __init__(self, bus, ep):
        self.bus, self.ep, self.tag = bus, ep, 0

    def _in(self, size):
        st, d = self.bus.wait(self.bus.start(0x80 | self.ep, size=(size + 511) // 512 * 512))
        if st == STALL:
            self.bus.ctl(0x02, 1, 0, 0x80 | self.ep)                    # 清掉停顿，电脑就是这么做的
        return d

    def cmd(self, *cdb, size=0, data=b''):
        """返回 (成没成, 数据)。"""
        self.tag += 1
        head = struct.pack('<4sIIBBB', b'USBC', self.tag, len(data) or size, 0 if data else 0x80, 0, len(cdb)) + bytes(cdb).ljust(16, b'\0')
        self.bus.wait(self.bus.start(self.ep, head))
        if data and self.bus.wait(self.bus.start(self.ep, data))[0] == STALL:
            self.bus.ctl(0x02, 1, 0, self.ep)
        got = self._in(size) if size else b''
        end = self._in(13) or self._in(13)
        if end[:8] != struct.pack('<4sI', b'USBS', self.tag):
            raise OSError('录音盘的收尾不对：%r' % end)
        return end[12] == 0, got

    def state(self):
        """好了没。没好就问为什么，返回 SCSI 的三个数。"""
        return 'ok' if self.cmd(*[0] * 6)[0] else self.why()

    def why(self):
        d = self.cmd(3, 0, 0, 0, 18, 0, size=18)[1]
        return '%02x/%02x/%02x' % (d[2] & 15, d[12], d[13])

    def capacity(self):
        ok, d = self.cmd(0x25, *[0] * 9, size=8)
        return struct.unpack('>II', d) if ok else self.why()

    def read(self, lba, n):
        ok, d = self.cmd(*struct.pack('>BBIBHB', 0x28, 0, lba, 0, n, 0), size=n * 512)
        return d if ok else None


NO_CARD, CHANGED, READ_ONLY, NO_SUCH = '02/3a/00', '06/28/00', '07/27/00', '05/20/00'

# ==================== 要试的 ====================

BAD = []


def check(name, ok, more=''):
    print('%s  %s  %s' % ('过  ' if ok else '没过', name, more), flush=True)
    if not ok:
        BAD.append(name)


def soon(f, seconds=60):
    """等 f() 成立。"""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if f():
            return True
        time.sleep(0.05)
    return False


def pushed(clip, kind):
    while True:
        p = clip.push(120)
        if p is None:
            raise OSError('等不到推送 ' + kind)
        if p.get('type') == kind:
            return p


def flood(clip, n):
    clip.call('flood', n=n)
    for k in range(n):
        p = pushed(clip, 'flood')
        if p['i'] != k or len(p['pad']) < 7800 or p['pad'] != chr(97 + k % 26) * len(p['pad']):
            return False
    return not clip.outer.bad and not clip.joiner.bad


def enumeration(bus):
    bus.until(lambda: bus.link.get(1), 300)
    check('高速', bus.link.get(2) == 2)
    bus.ctl(0, 5, 7, 0)
    size = struct.unpack('<H', bus.ctl(0x80, 6, 0x200, 0, 9)[1][2:4])[0]
    high, full = (bus.ctl(0x80, 6, t << 8, 0, size)[1] for t in (2, 7))
    check('高速、全速两份说明一样长', len(high) == len(full) == size and high[4] == 5, '%d 字节，%d 个接口' % (size, high[4]))
    names = [bus.ctl(0x80, 6, 0x300 | i, 0x409, 255)[1][2:].decode('utf-16-le') for i in range(1, 7)]
    check('名字', names[1] == pn.PRODUCT and len(set(names)) == 6, names)
    bus.ctl(0, 9, 1, 0)


def command_port(clip, r):
    pushed(clip, 'usb_test')                                            # 核心晚起来一秒，「连上了」不能丢
    check('设备信息', clip.dev_info().get('st') == 'test')
    i = clip.call('usb_info')
    check('插上、连上各报一次', (i['in'], i['out'], i['up'], i['down']) == (1, 0, 1, 0))
    try:
        clip.call('nothing')
        check('不认识的操作要回错', False)
    except pn.OpError:
        check('不认识的操作要回错', True)

    for _ in range(40):                                                 # 假帧头会把后面的真命令压住 100 ms
        clip.port.write(bytes(r.choice((0x7E, 0x10, 0xFF, 0x00, r.randrange(256))) for _ in range(r.randint(1, 200))))
        clip.call('fac_info')
    i = clip.call('usb_info')
    check('夹着垃圾，每条都办了', i['rx_bad'] > 0 and (i['up'], i['down']) == (1, 0), '拆包时丢了 %d 次' % i['rx_bad'])

    n, first = 30, clip.mid + 1                                         # 不等应答连着发：来得比办得快，多的要留在电脑这头
    for k in range(n):
        for s in pn.slices(pn.NEED_ACK, first + k, b'{"op":"fac_info","pad":"' + bytes([97 + k % 26]) * 8100 + b'"}'):
            clip.port.write(pn.wrap(pn.CH_CTL_RX, s))
    clip.mid += n
    end = time.monotonic() + 120
    while len(clip.answers) < n and time.monotonic() < end:
        clip.pump()
    check('连发 %d 条 8 KB 的请求' % n, sorted(clip.answers) == list(range(first, first + n)))
    clip.answers.clear()
    check('连推 400 条 8 KB 的', flood(clip, 400))


def log_port(clip, log, lines):
    def seen(text, start=0):
        return soon(lambda: any(text in x for x in lines[start:]))
    check('日志出来了', seen('接着电脑 1'))
    d = pn.run_diag(clip, ['usb.enum', 'usb.echo'], idle_s=600)
    check('10 MB 回传', d['pass'] == 2, d)
    check('回传完日志又出来了', seen('接着电脑 1', len(lines)))

    log.hold(True)
    lost = 0
    for _ in range(400):
        clip.call('usb_drive', on=False)                                # 每次打一行日志
        lost = clip.call('usb_info')['log_lost']
        if lost:
            break
    check('开着不读：日志丢掉，别的不卡', lost, '丢了 %d 字节' % lost)
    log.hold(False)
    check('读了以后说明丢过多少', seen('来不及发，丢了'))

    start = len(lines)
    clip._send(pn.CH_LINK, b'{"lc":"bye"}')
    clip.port.dtr(False)
    both = seen('命令串口断开', start) and seen('"bye"', start)
    said, cut = (next(i for i, x in enumerate(lines[start:]) if t in x) if both else 0 for t in ('"bye"', '命令串口断开'))
    check('说完就关口：话先收下，再报断开', both and said < cut)
    clip.port.dtr(True)
    pushed(clip, 'usb_test')
    i = clip.call('usb_info')
    check('关上、打开各报一次', (i['up'], i['down']) == (2, 1))


def recording_disk(bus, clip, disk, card):
    check('平时是没插卡的读卡器', disk.cmd(0x12, 0, 0, 0, 36, 0, size=36)[1][8:13] == b'PISEN' and disk.state() == NO_CARD
          and disk.capacity() == NO_CARD and disk.read(0, 1) is None)
    clip.call('usb_drive', on=True)
    check('空白卡挂不上，要报出来', soon(lambda: clip.call('usb_info')['end'] == 1))
    clip.call('sd_format')
    check('格式化', pushed(clip, 'sd_format')['r'] == 0)
    states = []

    def ready():
        s = disk.state()
        if s != (states or [None])[-1]:
            states.append(s)
        return s == 'ok'

    def lend():
        clip.call('usb_drive', on=True)
        return soon(ready)
    check('借出来，先说换过卡', lend() and states[-2:] == [CHANGED, 'ok'], states)
    check('容量', disk.capacity() == (SECTORS - 1, 512))
    check('写保护', disk.cmd(0x1A, 0, 0x3F, 0, 192, 0, size=192)[1][2] & 0x80)
    with open(card, 'rb') as f:
        img = f.read()
    check('读出来和卡上一样', all(disk.read(a, 128) == img[a * 512:][:65536] for a in list(range(0, 4096, 128)) + [SECTORS - 128])
          and disk.read(100, 3) == img[51200:][:1536])
    check('读过了头', disk.read(SECTORS - 1, 2) is None)
    done = disk.cmd(*struct.pack('>BBIBHB', 0x2A, 0, 5000, 0, 8, 0), data=b'\xA5' * 4096)[0]
    why = disk.why()
    with open(card, 'rb') as f:
        check('不许写，卡上没变', not done and why == READ_ONLY and f.read() == img, why)
    check('不认识的命令', not disk.cmd(0xA5, *[0] * 11)[0] and disk.why() == NO_SUCH)

    stop, reads = threading.Event(), []

    def reader():
        while not stop.is_set():
            a = len(reads) * 64 % 8192
            reads.append(disk.read(a, 64) == img[a * 512:][:32768])
    t = threading.Thread(target=reader)
    t.start()
    try:
        good = flood(clip, 200)
    finally:
        stop.set()
        t.join()
    check('一边读盘，一边推 200 条', good and all(reads), '同时读了 %d 次' % len(reads))

    check('电脑点推出，核心知道', disk.cmd(0x1B, 0, 0, 0, 2, 0)[0] and soon(lambda: clip.call('usb_info')['end'] == 2) and disk.state() == NO_CARD)
    check('再借一次', lend() and disk.read(0, 8) == img[:4096])
    clip.call('usb_drive', on=False)
    check('核心收回', soon(lambda: disk.state() == NO_CARD))

    lend()
    bus.ctl(0, 9, 0, 0)                                                 # 又枚举一遍：当成换了台电脑，同意过的作废
    bus.ctl(0, 9, 1, 0)
    check('换台电脑，盘要重新同意', soon(lambda: disk.state() == NO_CARD))
    clip.port.dtr(True)
    i = clip.call('usb_info')
    check('先报拔了，再报插上', (i['in'], i['out']) == (2, 1) and not i['disk_err'], i)


# ==================== 编、跑 ====================

def idf(cmd, log):
    sh = 'export IDF_TOOLS_PATH="%s"; . "%s/export.sh" >/dev/null 2>&1; %s' % (TOOLS, IDF, cmd)
    with open(log, 'ab') as f:
        if subprocess.call(['/bin/zsh', '-c', sh], cwd=PROJ, stdout=f, stderr=f):
            sys.exit('没编过，日志 ' + log)


def main():
    log = BUILD + '.log'
    if sys.argv[1:] == ['build']:
        open(log, 'w').close()
        idf('"%s/tools/heavy.sh" idf.py -B "%s" -DSDKCONFIG="%s/sdkconfig" -DT_EMU=1 build' % (SRC, BUILD, BUILD), log)
    idf('cd "%s" && python -m esptool --chip esp32p4 merge-bin --pad-to-size 16MB -o flash.bin @flash_args' % BUILD, log)
    card = BUILD + '/card.img'
    with open(card, 'wb') as f:
        f.truncate(CARD_MB << 20)
    with socket.socket() as s:                                          # 借一个没人用的端口号
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    with open(BUILD + '.emu.log', 'wb') as f:
        p = subprocess.Popen([EMU, '--chip', 'esp32p4', '--firmware', BUILD + '/flash.bin', '--elf', BUILD + '/pn_usb_test.elf', '--psram-size', '32M',
                              '--sd', card + ',slot=0', '--usb-host', 'cosim', '--cosim-tcp', '127.0.0.1:%d' % port, '--console', 'uart0',
                              '--timeout', '1800s', '--log-color', 'never'], stdin=subprocess.DEVNULL, stdout=f, stderr=f)
    pn.Clip.RSP_S, pn.Clip.IDLE_S, pn.LogPort.STILL_S = 60, 30, 30      # 仿真比真机慢，这几个是按电脑的钟算的
    try:
        bus = Bus(port)
        enumeration(bus)
        clip = pn.Clip(Serial(bus, 0, 2))                               # 接口号、端点号见 usb_desc.c
        command_port(clip, random.Random(20261216))
        log, lines = Serial(bus, 2, 4), []
        pn.LogPort(log, lines.append)
        log_port(clip, log, lines)
        recording_disk(bus, clip, Disk(bus, 5), card)
    except (pn.NoAnswer, pn.OpError, OSError) as e:
        check('跑完', False, e)
    finally:
        p.kill()
    print('USB-EMU-ALL-PASS' if not BAD else '没过 %d 项：%s\n仿真器的日志 %s.emu.log' % (len(BAD), '、'.join(BAD), BUILD))
    return 1 if BAD else 0


if __name__ == '__main__':
    sys.exit(main())
