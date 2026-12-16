#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""背夹的 USB 命令行工具：产线写设备信息、跑自检、拉埋点、取死机现场、看日志、发任意操作。

  pn_usb.py ports                              电脑上接着哪些背夹
  pn_usb.py info                               设备信息和产线信息
  pn_usb.py diag [套装 | 项目 …]               跑自检，不写 = factory。要人看的会问 y/n；有没过的项，退出码是 1
  pn_usb.py evt [--since N] [-o 文件]          拉埋点，一条一行 JSON
  pn_usb.py crash [-o 文件]                    上次为什么死机，把现场转储取回来
  pn_usb.py fac write --id PSN-4E1A-07C2 --sn 序列号 --hw V3 --secret-file 文件     只能写一次，写完当场核对密钥
  pn_usb.py fac lock --yes                     锁定：产线操作从此全部关闭，不能撤销
  pn_usb.py fac key left|right|ai [毫秒]       按一下键
  pn_usb.py fac tap X Y [X2 Y2] [--ms 毫秒]    点一下；给了终点就是划过去
  pn_usb.py fac shot [-o 文件.png]             截屏
  pn_usb.py op 操作名 [字段=值 …]              发任意一条操作，清单见 docs/02a-消息清单.md。USB 上只放行「产线」「自检」两组
  pn_usb.py log [-o 文件]                      一直看日志，Ctrl-C 结束

背夹插上电脑是两个串口加一个录音盘，这里自己认哪个是命令串口、哪个是日志串口。认错了，或者同时接着几台，
用 --port、--log-port 指定。接电脑模拟器时 --port 写 <数据目录>/usb。

只依赖 pyserial。协议见 docs/02 第 1、2、3、7、9 节。
自测不用真串口：python3 firmware/host_tests/usb/test_pn_usb.py
"""
import argparse
import binascii
import collections
import hmac
import json
import os
import re
import struct
import sys
import threading
import time
import zlib

USB_IDS = {(0x303A, 0x4002)}            # 和 plat_usb 的 Kconfig 一致。乐鑫自己的号，换成正式的以后加在这里
PRODUCT = 'PISEN Next'                  # 产品名里带这个才算：上面那个号别的乐鑫样板也在用

SYNC, FRAME_MAX, MSG_MAX, WINDOW = 0x7E, 4096, 8192, 65536
CH_DEV_INFO, CH_CTL_RX, CH_CTL_TX, CH_BULK_TX, CH_LINK = 0x01, 0x10, 0x11, 0x13, 0xF0
CHANNELS = {1, 2, 3, 4, 5, 0x10, 0x11, 0x12, 0x13, 0xF0}
CTL, FILE = 0x43, 0x46
FIRST, LAST, RSP, NEED_ACK = 1, 2, 4, 8

SUITES = ('quick', 'full', 'factory', 'audio', 'display', 'radio', 'storage', 'chain', 'aging')
STATES = {'pass': '过', 'fail': '没过', 'absent': '没装', 'skip': '跳过', 'human': '要人看', 'running': '在测', 'none': '没测'}


class OpError(Exception):
    """办不成：背夹说不行，或者电脑这边做不了。"""


class NoAnswer(Exception):
    """背夹没有应答。"""


# ==================== 第一层：0x7E ‖ 通道 ‖ 长度 ‖ 帧 ‖ CRC16（docs/02 第 1 节） ====================

def crc16(data):
    return binascii.crc_hqx(data, 0xFFFF)               # CRC-16/CCITT-FALSE


def wrap(chan, frame):
    body = struct.pack('<BH', chan, len(frame)) + frame
    return b'\x7e' + body + struct.pack('<H', crc16(body))


class Outer:
    """拆外层。和 firmware/core/src/link/pn_outer.c 的做法一样：凡是不对，只丢掉那个 0x7E，从下一个字节重新找。"""

    def __init__(self):
        self.buf, self.bad = bytearray(), 0

    def feed(self, data):
        self.buf += data
        return self._scan()

    def idle(self):
        """半帧等不到下文：认输，看看它后面压着什么。"""
        out = []
        while self.buf:
            self._drop()
            out += self._scan()
        return out

    def _drop(self):
        del self.buf[0]
        self.bad += 1

    def _scan(self):
        out, b = [], self.buf
        while True:
            at = b.find(SYNC)
            del b[:at if at >= 0 else len(b)]
            if len(b) >= 2 and b[1] not in CHANNELS:
                self._drop()
                continue
            if len(b) < 4:
                return out
            n = b[2] | b[3] << 8
            if n > FRAME_MAX:
                self._drop()
                continue
            if len(b) < n + 6:
                return out
            if crc16(b[1:n + 4]) != b[n + 4] | b[n + 5] << 8:
                self._drop()
                continue
            out.append((b[1], bytes(b[4:n + 4])))
            del b[:n + 6]


# ==================== 第二层：8 字节头（docs/02 第 2 节） ====================

def slices(flags, mid, body, frame_max=FRAME_MAX):
    """一条控制消息切成几帧。"""
    out, off, room = [], 0, frame_max - 8
    while True:
        part = body[off:off + room]
        f = flags | (FIRST if off == 0 else 0) | (LAST if off + len(part) == len(body) else 0)
        out.append(struct.pack('<BBBBHH', CTL, 1, f, 0, mid, len(body)) + part)
        off += len(part)
        if off == len(body):
            return out


class Joiner:
    """把控制消息的片拼回来。"""

    def __init__(self):
        self.cur, self.bad = None, 0

    def feed(self, f):
        """返回 (标志, 消息号, 正文)，没拼完或坏了返回 None。"""
        if len(f) < 8 or f[0] != CTL or f[1] != 1:
            self.cur, self.bad = None, self.bad + 1
            return None
        _, _, flags, _, mid, total = struct.unpack('<BBBBHH', f[:8])
        if flags & FIRST:
            self.bad += self.cur is not None
            self.cur = (flags, mid, total, bytearray()) if 0 < total <= MSG_MAX else None
            if not self.cur:
                self.bad += 1
                return None
        if not self.cur or self.cur[1:3] != (mid, total) or len(self.cur[3]) + len(f) - 8 > total \
                or (flags & LAST and len(self.cur[3]) + len(f) - 8 != total):
            self.cur, self.bad = None, self.bad + 1
            return None
        self.cur[3].extend(f[8:])
        if not flags & LAST:
            return None
        done, self.cur = self.cur, None
        return done[0], mid, bytes(done[3])


# ==================== 一次会话 ====================

class Clip:
    """和一台背夹的一次产线会话。port 只要有 in_waiting、read、write、close，真串口和测试里的假串口都行。"""

    RSP_S, RETRY = 3.0, 2               # 3 秒没应答用同一个消息号重发，最多 2 次（docs/02 第 3 节）
    IDLE_S = 0.1                        # 收了一半又这么久没有新字节，就放弃这半帧（docs/02 第 1 节）

    def __init__(self, port):
        self.port, self.outer, self.joiner = port, Outer(), Joiner()
        self.mid, self.heard = 0, 0.0
        self.answers, self.reads = {}, collections.deque()
        self.pushes, self.chunks = collections.deque(), collections.deque()
        self.seen = collections.deque(maxlen=32)
        self._send(CH_LINK, b'{"lc":"usb"}')            # 声明产线会话。背夹不回这一句

    def close(self):
        self.port.close()

    # ---------- 收 ----------

    def pump(self):
        """收一次，最多等串口自己的超时（50 ms）那么久。"""
        data = self.port.read(self.port.in_waiting or 1)
        now = time.monotonic()
        if data:
            self.heard = now
            frames = self.outer.feed(data)
        else:
            frames = self.outer.idle() if now - self.heard >= self.IDLE_S else []
        for chan, f in frames:
            if chan == CH_CTL_TX:
                self._on_ctl(f)
            elif chan == CH_BULK_TX and len(f) >= 8 and f[0] == FILE:
                _, _, flags, xfer, lo, hi = struct.unpack('<BBBBHH', f[:8])
                self.chunks.append((xfer, lo | hi << 16, bool(flags & LAST), f[8:]))
            elif chan == CH_DEV_INFO:
                self.reads.append(f)

    def _on_ctl(self, f):
        m = self.joiner.feed(f)
        if not m:
            return
        flags, mid, body = m
        try:
            j = json.loads(body.decode('utf-8', 'replace'))
        except ValueError:
            j = {}
        if flags & RSP:
            self.answers[mid] = j
            return
        if flags & NEED_ACK:                            # 看不懂的也要答，不然背夹会一直重发
            for s in slices(RSP, mid, b'{"ok":true}'):
                self._send(CH_CTL_RX, s)
            if mid in self.seen:                        # 我们的应答丢了，它又发了一遍
                return
            self.seen.append(mid)
        self.pushes.append(j)

    def push(self, seconds):
        """等下一条推送，等不到返回 None。"""
        end = time.monotonic() + seconds
        while not self.pushes:
            if time.monotonic() >= end:
                return None
            self.pump()
        return self.pushes.popleft()

    # ---------- 发 ----------

    def _send(self, chan, frame):
        self.port.write(wrap(chan, frame))

    def _pack(self, op, fields):
        body = json.dumps(dict(op=op, **fields), ensure_ascii=False, separators=(',', ':')).encode()
        if len(body) > MSG_MAX:
            raise OpError('%s：整条 %d 字节，超过 %d' % (op, len(body), MSG_MAX))
        return body

    def call(self, op, **fields):
        """发一条操作，返回应答里的 data。"""
        body = self._pack(op, fields)
        self.mid = self.mid % 0xFFFF + 1
        mid = self.mid
        for _ in range(1 + self.RETRY):
            for s in slices(NEED_ACK, mid, body):
                self._send(CH_CTL_RX, s)
            end = time.monotonic() + self.RSP_S
            while time.monotonic() < end:
                self.pump()
                if mid in self.answers:
                    r = self.answers.pop(mid)
                    if r.get('ok'):
                        return r.get('data') or {}
                    raise OpError('%s：%s' % (op, explain(r.get('error'))))
        raise NoAnswer('%s：背夹没有应答' % op)

    def tell(self, op, **fields):
        """发一条不要应答的。"""
        for s in slices(0, 0, self._pack(op, fields)):
            self._send(CH_CTL_RX, s)

    def dev_info(self):
        for _ in range(10):                             # 答 {"st":"wait"} 就隔 200 ms 再问，最多 10 次（docs/02 第 1 节）
            self.reads.clear()
            self._send(CH_DEV_INFO, b'')
            end = time.monotonic() + self.RSP_S
            while not self.reads:
                if time.monotonic() >= end:
                    raise NoAnswer('读不到设备信息：背夹没有应答')
                self.pump()
            j = json.loads(self.reads.popleft().decode('utf-8', 'replace'))
            if j.get('st') != 'wait':
                return j
            time.sleep(0.2)
        raise NoAnswer('背夹一直说还没准备好')

    # ---------- 收文件（docs/02 第 7 节） ----------

    def fetch(self, opened, reopen=None, tick=None):
        """opened 是 file_open、fac_shot 的返回。中间丢了一块就用 reopen(从哪儿) 重新打开；fac_shot 没有这条路，传 None。"""
        size, data, crc, start, acked = opened['size'], bytearray(), 0, 0, 0
        xfer, end, opens = opened['xfer'], None, 1
        if not reopen:
            self.tell('xfer_ack', xfer=xfer, off=0)     # 收到这句它才开始发
        last = time.monotonic()
        while len(data) < size or end is None:
            self.pump()
            gap = False
            while self.chunks:
                x, off, final, part = self.chunks.popleft()
                if x != xfer or off < len(data):
                    continue
                if off > len(data):
                    gap = True
                    break
                data += part
                crc, last = zlib.crc32(part, crc), time.monotonic()
                if final or len(data) - acked >= WINDOW // 2:
                    self.tell('xfer_ack', xfer=xfer, off=len(data), crc32=crc)
                    acked = len(data)
                if tick:
                    tick(len(data), size)
            for p in [p for p in self.pushes if p.get('type') == 'xfer_end' and p.get('xfer') == xfer]:
                self.pushes.remove(p)
                end = p
            if end and not end.get('ok'):
                gap = True
            if gap or time.monotonic() - last > self.RSP_S:
                if not reopen or opens > 5:
                    raise OpError('文件没取成：收到 %d / %d 字节，%s' % (
                        len(data), size, explain(end['err']) if end and end.get('err') else '背夹没有说收尾'))
                if not end:
                    self.tell('xfer_abort', xfer=xfer)
                if end and end.get('err') == 'bad_hash':        # 它算的和我们对不上：从上次打开的地方重来
                    del data[start:]
                opens, start = opens + 1, len(data)
                xfer, end, crc, acked, last = reopen(start)['xfer'], None, 0, start, time.monotonic()
        if opened.get('crc32') is not None and zlib.crc32(bytes(data)) != opened['crc32']:
            raise OpError('文件收完了，但校验不对')
        return bytes(data)


# 跟着 protocol.json 的 errors。抄一份在这里，是为了这一个文件拷到产线电脑上就能用
ERRORS = {
    'bad_json': '它说不是合法的 JSON', 'bad_op': '没有这个操作', 'bad_field': '缺字段或字段不对', 'too_big': '太长',
    'no_session': '要先用手机连上', 'not_bound': '还没绑定', 'denied': 'USB 上不让做这个；锁定以后产线操作也全关了', 'busy': '正在忙别的',
    'not_found': '没有这个东西', 'no_space': '空间不够', 'no_media': '录音盘不可用', 'low_batt': '电量太低', 'recording': '正在录音',
    'in_call': '正在通话', 'expired': '过期了', 'bad_sig': '签名不对', 'bad_hash': '校验不对', 'not_supported': '这台机器没有这个能力',
    'need_screen': '要在背夹上确认', 'cancelled': '被取消了', 'io': '读写失败', 'timeout': '超时', 'internal': '背夹内部错误',
}


def explain(err):
    code, _, field = str(err).partition(':')
    return '%s（%s）' % (ERRORS.get(code, '不认识的错误') + ('：' + field if field else ''), err)


# ==================== 日志串口和 10 MB 回传 ====================

def echo_block():
    """回传测试的花样，一轮 4093 字节。固件那边是 usb_logic.c 的 usb_echo_check()。"""
    return bytes((i * 7 + (i >> 5)) & 0xFF for i in range(4093))


def count_wrong(got, want):
    """错的加上缺的。10 MB 一个一个比要半秒多，背夹只等 1 秒，所以整块异或。"""
    n = min(len(got), len(want))
    diff = int.from_bytes(got[:n], 'little') ^ int.from_bytes(want[:n], 'little')
    return n - diff.to_bytes(n, 'little').count(0) + len(want) - n


class LogPort(threading.Thread):
    """后台读日志串口，一行一行交给 sink。读到「@ECHO 字节数」就陪背夹做一次回传（做法见 usb_log.c）。"""

    STILL_S = 1.0                       # 这么久一个字节都没动，就算断了

    def __init__(self, port, sink):
        super().__init__(daemon=True)
        self.port, self.sink, self.over, self.error = port, sink, False, None
        self.start()

    def stop(self):
        self.over = True
        self.join(2)
        self.port.close()

    def run(self):
        buf = b''
        try:
            while not self.over:
                buf += self.port.read(self.port.in_waiting or 1)
                while b'\n' in buf:
                    line, buf = buf.split(b'\n', 1)
                    m = re.match(rb'@ECHO (\d+)\s*$', line)
                    if m:
                        self._echo(int(m.group(1)), buf)
                        buf = b''
                    elif line.strip():
                        self.sink(line.decode('utf-8', 'replace').rstrip('\r'))
        except Exception as e:                          # 线拔了，或者背夹重启了
            self.error = e

    def _echo(self, n, got):
        block = echo_block()
        want = (block * (n // len(block) + 1))[:n]
        t0 = time.monotonic()

        def send():
            try:
                for i in range(0, n, 16384):
                    self.port.write(want[i:i + 16384])
            except Exception:                           # 写不动了：收的那边会数出来少了多少
                pass
        w = threading.Thread(target=send, daemon=True)
        w.start()
        got, last = bytearray(got), time.monotonic()
        while len(got) < n and time.monotonic() - last < self.STILL_S:
            part = self.port.read(min(n - len(got), self.port.in_waiting or 1))
            if part:
                got += part
                last = time.monotonic()
        w.join(5)
        wrong = count_wrong(bytes(got), want)
        self.port.write(b'%08x\n' % min(wrong, 0xFFFFFFFF))
        s = max(time.monotonic() - t0, 1e-6)
        self.sink('回传 %d 字节，电脑这边数出来错 %d，一个方向 %.1f MB/s' % (n, wrong, n / s / 1e6))


# ==================== 找串口 ====================

def pick(ports):
    """pyserial 列出来的串口 → [(序列号, 命令串口, 日志串口)]。同一台的两个口，接口号小的是命令串口。"""
    clips = collections.OrderedDict()
    for p in ports:
        if (p.vid, p.pid) not in USB_IDS or (p.product and PRODUCT not in p.product):       # Windows 上读不到产品名
            continue
        itf = re.search(r'\.(\d+)$', p.location or '')         # Linux「1-2:1.2」、Windows「1-2:x.2」，末尾是接口号
        clips.setdefault(p.serial_number or '?', []).append((int(itf.group(1)) if itf else 0, p.device))        # 苹果两个口的位置一样，接口号在设备名末尾
    return [(sn, sorted(v)[0][1], sorted(v)[1][1] if len(v) > 1 else None) for sn, v in clips.items()]


def pyserial():
    try:
        import serial
        import serial.tools.list_ports
        return serial
    except ImportError:
        sys.exit('还没装 pyserial。装一下：python3 -m pip install --user pyserial')


def open_port(dev):
    serial = pyserial()
    try:
        return serial.Serial(dev, 115200, timeout=0.05, write_timeout=5, exclusive=None if os.name == 'nt' else True)
    except serial.SerialException as e:
        raise OpError('打不开 %s：%s\n是不是被别的程序占着（串口工具、另一个 pn_usb.py）？' % (dev, e))


def find(a):
    """(命令串口, 日志串口)。日志串口可能是 None。"""
    if a.port:
        return a.port, a.log_port
    clips = pick(pyserial().tools.list_ports.comports())
    if not clips:
        sys.exit('没找到背夹。看看：线是不是只能充电的那种；苹果电脑右上角有没有问「允许配件连接」；背夹开机了没有')
    if len(clips) > 1:
        sys.exit('接着 %d 台，用 --port 指定：\n%s' % (len(clips), '\n'.join('  %s  %s' % c[:2] for c in clips)))
    return clips[0][1], a.log_port or clips[0][2]


# ==================== 命令 ====================

def show(j):
    print(json.dumps(j, ensure_ascii=False, indent=2))


def note(text):
    print(text, file=sys.stderr, flush=True)


def save(path, data):
    with open(path, 'wb') as f:
        f.write(data)
    note('存到 %s，%d 字节' % (path, len(data)))


def ticker():
    last = [0.0]

    def tick(n, size):
        if sys.stderr.isatty() and (n == size or time.monotonic() - last[0] > 0.2):
            last[0] = time.monotonic()
            print('\r%d / %d' % (n, size), end='\n' if n == size else '', file=sys.stderr, flush=True)
    return tick


def value(text):
    """字段=值 里的值：能当 JSON 读就当 JSON，否则就是一段文字。"""
    try:
        return json.loads(text)
    except ValueError:
        return text


def ask(clip, text):
    """问 y/n，等回答的时候照样收发。没有人在键盘前就返回 None。"""
    if not sys.stdin or not sys.stdin.isatty():
        return None
    box = []
    t = threading.Thread(target=lambda: box.append(input('%s [y/n] ' % text)), daemon=True)
    t.start()
    while t.is_alive():
        clip.pump()
    return bool(box) and box[0].strip().lower() in ('y', 'yes', '是')


def line_of(i):
    """一项自检结果写成一行。"""
    s = '%s  %s' % (STATES.get(i.get('st'), i.get('st')), i.get('id'))
    if i.get('val') is not None:
        s += '  %g%s' % (i['val'], ' ' + i['unit'] if i.get('unit') else '')
    if i.get('lo') is not None or i.get('hi') is not None:
        s += '（要 %s–%s）' % tuple('%g' % i[k] if i.get(k) is not None else '' for k in ('lo', 'hi'))
    if i.get('st') == 'fail' and i.get('why'):
        s += '\n        ' + i['why']
    return s + ('\n        ' + i['extra'] if i.get('extra') and i.get('st') == 'fail' else '')


def run_diag(clip, names, as_json=False, asker=ask, idle_s=60.0):
    """返回 diag_done。idle_s：这么久什么都没推，就当它卡住了。"""
    names = names or ['factory']
    if len(names) == 1 and names[0] in SUITES:
        r = clip.call('diag_start', suite=names[0])
    else:
        r = clip.call('diag_start', ids=names)
    if not as_json:
        print('第 %s 次，一共 %s 项' % (r.get('run'), r.get('n')))
    while True:
        p = clip.push(idle_s)
        if p is None:
            raise NoAnswer('自检停在半路：%d 秒没有新结果' % idle_s)
        if p.get('run') != r.get('run') or p.get('type') not in ('diag_item', 'diag_done'):
            continue
        if as_json:
            print(json.dumps(p, ensure_ascii=False), flush=True)
        if p['type'] == 'diag_done':
            return p
        i = p.get('item') or {}
        if not as_json:
            print('%4d/%-4d %s' % (p.get('i', 0) + 1, p.get('n', 0), line_of(i)), flush=True)
        if i.get('st') == 'running' and i.get('ask'):
            note('        ' + i['ask'])
        if i.get('st') == 'human':
            ok = asker(clip, '        ' + (i.get('ask') or '看到了吗？'))
            if ok is None:
                note('        这项要人看，现在没有人能回答，等它自己超时')
            else:
                clip.call('diag_human', id=i['id'], ok=ok)


def cmd_info(clip, a):
    out = {'dev_info': clip.dev_info()}
    try:
        out['fac_info'] = clip.call('fac_info')
    except OpError as e:
        out['fac_info'] = str(e)
    show(out)


def cmd_diag(clip, a):
    d = run_diag(clip, a.names, a.json)
    if not a.json:
        print('过 %s，没过 %s，没装 %s，跳过 %s，要人看 %s，用了 %.1f 秒' % (
            d.get('pass'), d.get('fail'), d.get('absent'), d.get('skip'), d.get('human'), d.get('ms', 0) / 1000))
    return 1 if d.get('fail') else 0


def cmd_evt(clip, a):
    out = open(a.out, 'w', encoding='utf-8') if a.out else sys.stdout
    since, n, lost = a.since, 0, 0
    while True:
        r = clip.call('evt_pull', since=since, limit=30)
        for e in r.get('items') or []:
            out.write(json.dumps(e, ensure_ascii=False) + '\n')
            n += 1
        lost += r.get('lost') or 0
        if not r.get('items') or r.get('next', 0) <= since:
            break
        since = r['next']
    if a.out:
        out.close()
    note('%d 条%s。下次从 --since %d 接着拉' % (n, '，另有 %d 条太旧已经被盖掉' % lost if lost else '', since))


def cmd_crash(clip, a):
    r = clip.call('crash_get')
    if not r.get('found'):
        print('没有死机记录')
        return
    show(r)
    if r.get('size'):
        def reopen(off):                                # 名字见 pn_port.h 的 diag->crash
            return clip.call('file_open', src='crash', id='last', file='last.bin', off=off)
        save(a.out or 'crash-%s.bin' % (r.get('ver') or 'unknown'), clip.fetch(reopen(0), reopen, ticker()))


def cmd_op(clip, a):
    fields = {}
    for kv in a.fields:
        k, eq, v = kv.partition('=')
        if not eq:
            sys.exit('「%s」要写成 字段=值' % kv)
        fields[k] = value(v)
    show(clip.call(a.name, **fields))
    end = time.monotonic() + a.wait
    while time.monotonic() < end:                       # 慢操作的结果、它引起的推送
        p = clip.push(0.1)
        if p:
            print(json.dumps(p, ensure_ascii=False), flush=True)


def cmd_fac_write(clip, a):
    """密钥只从文件或标准输入进来，不进命令行（会留在历史和进程列表里），也不打印。"""
    with (sys.stdin if a.secret_file == '-' else open(a.secret_file, encoding='utf-8')) as f:
        secret = f.read().strip().lower()
    if not re.match(r'^[0-9a-f]{64}$', secret):
        sys.exit('密钥要是 64 个十六进制数字（32 字节）')
    chal = bytes.fromhex(clip.dev_info()['chal'])
    mac = clip.call('fac_write', device_id=a.id, sn=a.sn, hw=a.hw, secret=secret)['info_mac']
    # 背夹用刚存下的密钥算一遍设备证明（docs/02 第 5.1 节的 auth），两边一样才说明写对了
    if mac != hmac.new(bytes.fromhex(secret), b'info' + a.id.encode() + chal, 'sha256').hexdigest():
        raise OpError('写进去了，但密钥核对不上。这台不要锁定，先挑出来')
    print('写好了，密钥核对过：%s  %s' % (a.id, a.sn))


def cmd_fac_lock(clip, a):
    if not a.yes:
        sys.exit('锁定以后产线操作全部关闭，不能撤销。确定的话加 --yes')
    clip.call('fac_lock')
    print('已锁定')


def cmd_fac_key(clip, a):
    clip.call('fac_key', key=a.key, ms=a.ms)


def cmd_fac_tap(clip, a):
    if len(a.xy) not in (2, 4):
        sys.exit('坐标要 2 个（点一下）或 4 个（从哪划到哪）')
    clip.call('fac_tap', **dict(zip(('x', 'y', 'x2', 'y2'), a.xy), **({'ms': a.ms} if a.ms else {})))


def png565(w, h, data):
    """RGB565（小端）转 PNG。"""
    rows = bytearray()
    px = struct.unpack('<%dH' % (w * h), data)
    for y in range(h):
        rows.append(0)
        for v in px[y * w:(y + 1) * w]:
            r, g, b = v >> 11, v >> 5 & 63, v & 31
            rows += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))

    def chunk(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) \
        + chunk(b'IDAT', zlib.compress(bytes(rows), 6)) + chunk(b'IEND', b'')


def cmd_fac_shot(clip, a):
    r = clip.call('fac_shot')
    data = clip.fetch(r, None, ticker())
    if len(data) != r['w'] * r['h'] * 2:
        raise OpError('截屏是 %d 字节，%d×%d 应该是 %d' % (len(data), r['w'], r['h'], r['w'] * r['h'] * 2))
    save(a.out or time.strftime('shot-%Y%m%d-%H%M%S.png'), png565(r['w'], r['h'], data))


def cmd_ports():
    clips = pick(pyserial().tools.list_ports.comports())
    for sn, cmd, log in clips:
        print('%s  命令 %s  日志 %s' % (sn, cmd, log or '没找到'))
    if not clips:
        print('没有背夹')


def cmd_log(a):
    dev = a.log_port or find(a)[1]
    if not dev:
        sys.exit('没找到日志串口，用 --log-port 指定')
    out = open(a.out, 'a', encoding='utf-8') if a.out else None

    def sink(line):
        print(line, flush=True)
        if out:
            out.write(line + '\n')
            out.flush()
    log = LogPort(open_port(dev), sink)
    try:
        while log.is_alive():
            time.sleep(0.2)
        sys.exit('日志断了：%s' % log.error)
    except KeyboardInterrupt:
        log.stop()


def parser():
    ap = argparse.ArgumentParser(prog='pn_usb.py', description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', help='命令串口')
    ap.add_argument('--log-port', help='日志串口')
    sub = ap.add_subparsers(dest='cmd', required=True, metavar='命令')

    def add(name, fn, where=sub):
        p = where.add_parser(name)
        p.set_defaults(fn=fn)
        return p
    add('ports', None)
    add('info', cmd_info)
    p = add('diag', cmd_diag)
    p.add_argument('names', nargs='*')
    p.add_argument('--json', action='store_true', help='一条结果一行 JSON，给产线程序读')
    p = add('evt', cmd_evt)
    p.add_argument('--since', type=int, default=0)
    p.add_argument('-o', '--out')
    add('crash', cmd_crash).add_argument('-o', '--out')
    p = add('op', cmd_op)
    p.add_argument('name')
    p.add_argument('fields', nargs='*')
    p.add_argument('--wait', type=float, default=0, help='应答之后再看这么多秒推送')
    add('log', None).add_argument('-o', '--out')

    fac = sub.add_parser('fac').add_subparsers(dest='fac', required=True, metavar='write|lock|key|tap|shot')
    p = add('write', cmd_fac_write, fac)
    for k in ('--id', '--sn', '--hw', '--secret-file'):
        p.add_argument(k, required=True)
    add('lock', cmd_fac_lock, fac).add_argument('--yes', action='store_true')
    p = add('key', cmd_fac_key, fac)
    p.add_argument('key', choices=('left', 'right', 'ai'))
    p.add_argument('ms', type=int, nargs='?', default=100)
    p = add('tap', cmd_fac_tap, fac)
    p.add_argument('xy', type=int, nargs='+')
    p.add_argument('--ms', type=int)
    add('shot', cmd_fac_shot, fac).add_argument('-o', '--out')
    return ap


def main(argv=None):
    a = parser().parse_args(argv)
    clip = log = None
    try:
        if a.cmd == 'ports':
            return cmd_ports()
        if a.cmd == 'log':
            return cmd_log(a)
        cmd, log_dev = find(a)
        clip = Clip(open_port(cmd))
        if a.cmd == 'diag' and log_dev:                 # 产线那套里有 10 MB 回传，走的是日志串口
            try:
                log = LogPort(open_port(log_dev), lambda s: note('    | ' + s))
            except OpError as e:
                note('%s\n是另一个窗口开着 pn_usb.py log 的话不要紧，回传由它来做' % e)
        return a.fn(clip, a) or 0
    except (OpError, NoAnswer) as e:
        sys.exit(str(e))
    except OSError as e:                                # 线拔了、背夹重启了，或者文件读写不了
        sys.exit('出错了：%s' % e)
    except KeyboardInterrupt:
        if a.cmd == 'diag' and clip:
            clip.tell('diag_stop')
        return 130
    finally:
        if clip:
            clip.close()
        if log:
            log.stop()


if __name__ == '__main__':
    sys.exit(main())
