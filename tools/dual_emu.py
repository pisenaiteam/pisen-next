#!/usr/bin/env python3
"""macOS 上的 P4 + C6 主工程 USB 联调。在 IDF 环境中运行 python tools/dual_emu.py [构建标签]。

只创建临时磁盘文件。电池读数用 BSP 测试的 GDB 输入，USB、SDIO、SD 和两颗芯片均为仿真。
"""
import os
from pathlib import Path
import runpy
import socket
import subprocess as sp
import sys
import tempfile
import time
from contextlib import ExitStack

ROOT = Path(__file__).resolve().parents[1]
OUT = Path.home() / 'esp/pisen-next-build'
APPS = ROOT / 'firmware/p4/test_apps'


def port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def stop(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=4)
        except sp.TimeoutExpired:
            proc.kill()
            proc.wait()


def wait_for(proc, ready):
    for _ in range(180):
        if proc.poll() is not None:
            raise RuntimeError(f'仿真器提前退出 {proc.returncode}')
        if ready():
            return
        time.sleep(.1)
    raise TimeoutError('仿真器没有就绪')


def verify_usb(usb, bus):
    usb['enumeration'](bus)
    pn = usb['pn']
    pn.Clip.RSP_S = 25
    clip = pn.Clip(usb['Serial'](bus, 0, 2))
    time.sleep(2)
    info = clip.dev_info()
    print('dev_info', {k: info.get(k) for k in ('hw', 'fw', 'st', 'model')})
    if info['hw'] != 'V3' or info['fw'] != (ROOT/'firmware/VERSION').read_text().strip():
        raise RuntimeError('设备版本不符')
    ids = ['chip.rev', 'mem.size', 'fw.parts', 'nvs.open', 'data.mount',
           'sd.mount', 'c6.boot', 'c6.fw']
    result = pn.run_diag(clip, ids, True, idle_s=20)
    count = len(clip.call('evt_pull', since=0, limit=10).get('items', []))
    print('trace count', count)
    if (not count or usb['BAD'] or result['pass'] != len(ids) or
            any(result[k] for k in ('fail', 'absent', 'skip', 'human'))):
        raise RuntimeError('USB 枚举、自检或事件读回不完整')


def run(tag):
    bsp = runpy.run_path(str(APPS/'bsp/tools/emu.py'))
    usb = runpy.run_path(str(APPS/'usb/tools/emu.py'))
    logs = Path(tempfile.mkdtemp(prefix='dual-', dir=OUT))
    print('日志目录', logs, flush=True)
    with tempfile.TemporaryDirectory(dir='/tmp') as tmp, ExitStack() as stack:
        work = Path(tmp)
        paths = {}

        def launch(name, args):
            log = stack.enter_context((logs/(name+'.log')).open('wb'))
            proc = sp.Popen(args, cwd=work, stdout=log, stderr=sp.STDOUT, stdin=sp.DEVNULL)
            stack.callback(stop, proc)
            return proc

        for chip, size in [('c6', '4MB'), ('p4', '16MB')]:
            build = OUT / ('fw-'+chip+tag)
            paths[chip] = build / ('pisen_next_'+chip+'.elf')
            sp.run([sys.executable, '-m', 'esptool', '--chip', 'esp32'+chip,
                    'merge-bin', '--pad-to-size', size, '-o', work/(chip+'.bin'), '@flash_args'],
                   cwd=build, check=True, stdout=sp.DEVNULL)
        card = work/'card.img'
        with card.open('xb') as f:
            f.truncate(480 << 20)
        sp.run(['/sbin/newfs_msdos', '-F', '16', '-S', '512', '-s', '983040', '-v',
                'PNTEST', '-c', '16', '-h', '16', '-u', '63', card], check=True)
        bridge = work/'bridge.sock'
        emu = [bsp['EMU'], '--log-color', 'never']
        c6 = launch('c6', emu + ['--chip', 'esp32c6', '--firmware', 'c6.bin',
                    '--elf', paths['c6'], '--hosted', 'bridge:slave:'+str(bridge), '--timeout', '135s'])
        wait_for(c6, bridge.is_socket)
        debug, cosim = port(), port()
        while cosim == debug:
            cosim = port()
        p4 = launch('p4', emu + ['--chip', 'esp32p4', '--firmware', 'p4.bin', '--elf', paths['p4'],
                    '--psram-size', '16M', '--sd', 'card.img,slot=0', '--hosted', 'bridge:host:'+str(bridge),
                    '--hosted-reset-gpio', '15', '--timeout', '110s', '--gdb', str(debug), '--gdb-halt',
                    '--usb-host', 'cosim', '--cosim-tcp', f'127.0.0.1:{cosim}', '--console', 'uart0'])
        wait_for(p4, lambda: bsp['listening'](debug))
        (work/'hook.gdb').write_text(
            f'set confirm off\nset pagination off\ntarget remote 127.0.0.1:{debug}\n'
            + bsp['BATT_OK'] + 'continue\n')
        launch('gdb', [bsp['GDB'], '-batch', '-x', 'hook.gdb', paths['p4']])
        bus = usb['Bus'](cosim)
        verify_usb(usb, bus)
        for name in ('p4', 'c6'):
            text = (logs/(name+'.log')).read_text(errors='replace')
            if any(s in text for s in ('Guru Meditation', 'abort()', 'assert failed')):
                raise RuntimeError(name+' 异常')
        print('DUAL USB PASS')


if __name__ == '__main__':
    run('-'+sys.argv[1] if len(sys.argv)>1 else '')
