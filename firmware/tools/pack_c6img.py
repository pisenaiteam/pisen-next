#!/usr/bin/env python3
"""把 C6 的编译产物打成 c6img.bin（2 MB），烧进 P4 的 c6img 分区。产线只烧 P4，P4 再用它把 C6 烧好；C6 以后坏了也靠它救。

  firmware/tools/pack_c6img.py -o c6img.bin [--c6 编译目录]         打包。目录默认 ~/esp/pisen-next-build/fw-c6
  firmware/tools/pack_c6img.py --check c6img.bin [--c6 编译目录]    读回来核对；给了编译目录再和里面的产物逐字节比

格式见 firmware/p4/components/plat_c6flash/c6f_img.h，两边要一起改。能挡在这里的都挡在这里：
固件里发现镜像不对只会不动 C6，人还得回来重打一次。
"""
import argparse, hashlib, json, os, struct, sys, zlib

PART, KIT_AT, KIT_SIZE, HEAD = 0x200000, 0x1E0000, 0x20000, 32
MAGIC, VER = b'PC6K', 1
BOOT_AT, PTAB_AT = 0x0, 0x8000
CHIP, NAME = 0x0D, 'pisen_next_c6'
FW_C6 = os.path.expanduser('~/esp/pisen-next-build/fw-c6')


class Bad(Exception):
    pass


def need(ok, msg):
    if not ok: raise Bad(msg)


def slurp(*path):
    with open(os.path.join(*path), 'rb') as f: return f.read()


def image(b, what):
    """核对一份 ESP 镜像，返回它的真实长度（后面可以还有别的东西）。"""
    need(len(b) > 24 and b[0] == 0xE9 and 1 <= b[1] <= 16 and b[23] == 1, f'{what}：不是 ESP 固件，或者末尾没带校验')
    chip = struct.unpack_from('<H', b, 12)[0]
    need(chip == CHIP, f'{what}：是给别的芯片的（编号 {chip:#x}）')
    at, total = 24, 0xEF
    for _ in range(b[1]):
        need(at + 8 <= len(b), f'{what}：文件不完整')
        n = struct.unpack_from('<I', b, at + 4)[0]; at += 8
        need(n % 4 == 0 and at + n <= len(b), f'{what}：段的长度不对')
        for x in b[at:at + n]: total ^= x
        at += n
    body = (at + 16) & ~15
    need(body + 32 <= len(b), f'{what}：文件不完整')
    need(b[body - 1] == total and hashlib.sha256(b[:body]).digest() == b[body:body + 32], f'{what}：校验对不上')
    return body + 32


def app_ver(b):
    text = lambda at: b[at:at + 32].split(b'\0')[0].decode('ascii', 'replace')
    need(struct.unpack_from('<I', b, 32)[0] == 0xABCD5432, '应用：里面没有版本信息')
    need(text(80) == NAME, f'应用：工程名是 {text(80)}，不是 {NAME}')
    return text(48)


def table(t):
    """C6 的分区表 → {(type, subtype): (位置, 大小)}"""
    out = {}
    for i in range(0, len(t) - 31, 32):
        if t[i:i + 2] != b'\xAA\x50': break
        ty, sub, at, size = struct.unpack_from('<BBII', t, i + 2)
        out[ty, sub] = at, size
    need({(1, 0), (0, 0x10), (0, 0x11)} <= out.keys(), '分区表里没有 otadata、ota_0 或 ota_1')
    need(min(out[0, 0x10][1], out[0, 0x11][1]) >= KIT_AT, 'C6 的应用槽比 c6img 里留给应用的还小')
    return out


def build(c6):
    """从 C6 的编译目录取三样东西。位置对不上就说明 C6 那边改了布局，这里和固件里都要跟着改。"""
    a = json.loads(slurp(c6, 'flasher_args.json'))
    need(a['extra_esptool_args']['chip'] == 'esp32c6', f'{c6} 不是 C6 的编译目录')
    at = lambda k: int(a[k]['offset'], 16)
    f = {k: slurp(c6, a[k]['file']) for k in ('bootloader', 'partition-table', 'app', 'otadata')}
    t = table(f['partition-table'])
    need(at('bootloader') == BOOT_AT and at('partition-table') == PTAB_AT, '引导程序或分区表的位置变了')
    need(at('app') == t[0, 0x10][0] and at('otadata') == t[1, 0][0], '分区表和烧录清单对不上')
    need(set(f['otadata']) == {0xFF}, 'otadata 的初始内容不是空的。烧 C6 时是直接擦空的，要跟着改')
    return f['bootloader'], f['partition-table'], f['app']


def pack(boot, ptab, app):
    need(image(boot, '引导程序') == len(boot) and len(boot) <= PTAB_AT, '引导程序太长')
    need(image(app, '应用') == len(app) and len(app) <= KIT_AT, f'应用：{len(app)} 字节，最多 {KIT_AT}')
    ptab = ptab.ljust((len(ptab) + 3) & ~3, b'\xFF')
    need(len(ptab) <= 4096, '分区表太长')
    b_at, t_at = HEAD, HEAD + len(boot)
    body = boot + ptab
    head = struct.pack('<4s6I', MAGIC, VER, b_at, len(boot), t_at, len(ptab), HEAD + len(body))
    kit = head + struct.pack('<I', zlib.crc32(body, zlib.crc32(head))) + body
    need(len(kit) <= KIT_SIZE, '引导件太长')
    return app.ljust(KIT_AT, b'\xFF') + kit.ljust(KIT_SIZE, b'\xFF')


def unpack(b):
    need(len(b) == PART, f'大小是 {len(b)}，应该正好 {PART}')
    k = b[KIT_AT:]
    magic, ver, b_at, b_n, t_at, t_n, n, crc = struct.unpack_from('<4s7I', k)
    need(magic == MAGIC and ver == VER, '后面没有引导件')
    need(n <= KIT_SIZE and zlib.crc32(k[HEAD:n], zlib.crc32(k[:HEAD - 4])) == crc, '引导件的校验对不上')
    boot, ptab = k[b_at:b_at + b_n], k[t_at:t_at + t_n]
    need(image(boot, '引导程序') == len(boot), '引导程序：长度不对')
    table(ptab)
    return boot, ptab, b[:image(b[:KIT_AT], '应用')]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('-o', metavar='c6img.bin', help='打包到哪里')
    ap.add_argument('--check', metavar='c6img.bin', help='核对一份打好的')
    ap.add_argument('--c6', metavar='目录', help='C6 的编译目录')
    a = ap.parse_args()
    if bool(a.o) == bool(a.check): ap.error('-o 和 --check 选一个')
    if a.o:
        img = pack(*build(a.c6 or FW_C6))
        tmp = a.o + '.tmp'                      # 先写旁边再换过去，打到一半断了不会留半份
        with open(tmp, 'wb') as f: f.write(img)
        os.replace(tmp, a.o)
    boot, ptab, app = unpack(slurp(a.o or a.check))
    if a.check and a.c6:
        for what, have, want in zip(('引导程序', '分区表', '应用'), (boot, ptab, app), build(a.c6)):
            need(have == want, f'{what}：和 {a.c6} 里的不一样')
    print(f'C6 {app_ver(app)}：应用 {len(app)}，引导程序 {len(boot)}，分区表 {len(ptab)} 字节，'
          f'应用区还剩 {(KIT_AT - len(app)) // 1024} KB')


if __name__ == '__main__':
    try: main()
    except (Bad, OSError, KeyError, struct.error) as e: sys.exit(f'没成：{e}')
