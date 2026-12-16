"""Cross-check the emulator's IDF writes against the supplied LCD Studio file."""
from pathlib import Path
import re
import sys

REF = Path(__file__).resolve().parents[5] / 'docs/资料/SD5207/yinchuan325.c'


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def verify(path, mode):
    log = Path(path).read_text(errors='replace')
    require('自检完：0 项不过' in log and 'CHECK END' in log, '显示自检未完成或出现失败')
    rows = re.findall(r'SD5207 t=(\d+) mode=(\d+) rc=(-?\d+) cmd=([0-9A-F ]+)', log)
    require(len(rows) == log.count('SD5207 t='), '命令日志不完整')
    if mode in ('低电', '无屏'):
        require(not rows, '禁止点屏时检测到屏幕命令')
        require(('电量太低' if mode == '低电' else '无屏模式') in log, '未进入预期分支')
        print(mode, '零条屏幕命令')
        return
    require(mode == '假屏', '未知测试场景')
    source = REF.read_text(encoding='gb18030')
    commands = re.findall(r'^\s*SSD_SEND\(([^)]*)\);', source, re.M)
    want = [bytes(int(b.strip(), 0) for b in cmd.split(',')) for cmd in commands]
    require(len(want) == 5 and all(cmd[0] == 0x11 for cmd in want), '需复核原始表')
    expected = [cmd[1:] for cmd in want]
    writes = []
    for t, video, rc, cmd in rows:
        require(video == '0' and rc == '0', 'DSI 模式或命令返回值异常')
        data = bytes.fromhex(cmd)
        if data[0] == 0x51:
            require(len(data)==3 and int.from_bytes(data[1:], 'big') <= 0x3ff, '亮度越界')
        writes.append((int(t), data))
    i = cycles = 0
    while i < len(writes):
        batch = writes[i:i+8]
        require(len(batch)==8 and [b for _, b in batch[:5]] == expected, '初始化顺序或参数不一致')
        require(batch[5][1][0]==0x51, '未恢复受限亮度')
        require(batch[6][1]==b'\x11' and batch[7][1]==b'\x29', '退睡眠或开显示顺序异常')
        delta = batch[7][0]-batch[6][0]
        require(delta>=600, '退睡眠等待不足')
        i += 8
        while i<len(writes) and writes[i][1][0]==0x51:
            i += 1
        require(i+1<len(writes) and writes[i][1]==b'\x28' and writes[i+1][1]==b'\x10', '关显示顺序异常')
        off = writes[i+1][0]-writes[i][0]
        require(off>=200, '关显示等待不足')
        cycles += 1
        print(f'第 {cycles} 轮，5 条原始指令匹配，11→29 {delta} ms，28→10 {off} ms')
        i += 2
    require(cycles>=2, '未覆盖熄屏后重新唤醒')
    print('模拟 DSI 命令检查通过，实屏待验')


if __name__ == '__main__':
    verify(*sys.argv[1:])
