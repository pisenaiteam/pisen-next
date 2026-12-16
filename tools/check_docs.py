#!/usr/bin/env python3
"""核对差距表（docs/03）和验收用例（docs/06）：编号、列数、互相覆盖、引用的名字都还在协议和埋点表里。

用法：python3 tools/check_docs.py [--todo]
  --todo  再列出哪些功能还没做、哪些用例还没过，收尾时看。
改了功能、协议、埋点或自检表以后跑一遍。规则的由来见 docs/交接/gap.md。
"""
import json, os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
read = lambda p: open(os.path.join(ROOT, p), encoding='utf-8').read()
D03, D06 = 'docs/03-功能与接口差距.md', 'docs/06-验收用例.md'
bad = []


def ck(ok, msg):
    if not ok: bad.append(msg)
    return ok


def cells(row):
    return [x.strip() for x in row.strip().strip('|').split('|')]


def check_tables(path, text):
    lines = text.split('\n')
    for i, l in enumerate(lines):
        if not re.match(r'^\|( --- \|)+$', l): continue
        w, j = len(cells(lines[i - 1])), i + 1
        while j < len(lines) and lines[j].startswith('|'):
            ck(len(cells(lines[j])) == w, f'{path}:{j + 1} 有 {len(cells(lines[j]))} 列，表头是 {w} 列')
            j += 1


def check_head(path, text, proto):
    m = re.search(r'（(\d+) 个操作、(\d+) 种推送）', text)
    n = (len(proto['ops']), len(proto['pushes']))
    ck(m and (int(m[1]), int(m[2])) == n, f'{path} 文档头的数不对，协议现在是 {n[0]} 个操作、{n[1]} 种推送')


# 功能的状态：未开始 ／ 做了 ／ 验过 V1 V2 ／ 差一点：原因 ／ 不做了：原因
STATE = re.compile(r'^(未开始|做了|验过( V[1-6])+|差一点：.+|不做了：.+)$')
# 用例的结果：没跑 ／ V1 过、V2 没过：原因 ……
RESULT = re.compile(r'^(没跑|V[1-6] (过|没过：[^；]+|跑不了：[^；]+)(；V[1-6] (过|没过：[^；]+|跑不了：[^；]+))*)$')


def check03(text, proto):
    sec = text[text.index('## 2. 总表'):text.index('## 3. 硬件做不到')]
    rows = {}
    for r in sec.split('\n'):
        m = re.match(r'^\| ([A-S]\d\d) ', r)
        if not m: continue
        ck(m[1] not in rows, '编号重复 ' + m[1])
        rows[m[1]] = c = cells(r)
        if not ck(len(c) == 8, m[1] + ' 不是 8 列'): continue
        ck(all(c), m[1] + ' 有空格子')
        ck(STATE.match(c[7]), f'{m[1]} 的状态写法不对：{c[7]}')
        ck((c[5] == '不用') == (c[6] == '—'), f'{m[1]} 的「需要配置什么」和「没配置时怎样」对不上')
    for z in sorted({k[0] for k in rows}):
        ns = sorted(int(k[1:]) for k in rows if k[0] == z)
        ck(ns == list(range(1, len(ns) + 1)), z + ' 组编号不连续')
    ops, pushes = {o['op'] for o in proto['ops']}, {o['type'] for o in proto['pushes']}
    other = {'dev_info', 'signed_cmd', 'bind_req', 'bind_evt', 'bind_state'}      # 通道名，不是操作
    used = set()
    for k, c in rows.items():
        for n in re.findall(r'`([a-z_0-9]+)`', c[4]):
            ck(n in ops | pushes | other, f'{k} 引用了协议里没有的 {n}')
            used.add(n)
    ck(not ops - used, f'没有一行功能用到的操作：{sorted(ops - used)}')
    ck(not pushes - used, f'没有一行功能用到的推送：{sorted(pushes - used)}')
    for a, b in re.findall(r'(?<![A-Za-z])([A-OQ-S]\d\d)(?:–([A-OQ-S]\d\d))?', text[text.index('## 3. 硬件做不到'):]):
        for z in (a, b): ck(not z or z in rows, '引用了不存在的功能 ' + z)
    ts = [int(x) for x in re.findall(r'^\| T(\d\d) \|', text, re.M)]
    ck(sorted(ts) == list(range(1, len(ts) + 1)), 'T 编号不连续')
    ck(all(int(x) in ts for x in re.findall(r'T(\d\d)', text)), '引用了不存在的 T 编号')
    return rows


def check06(text, feats, events, items):
    chain = {c['id']: {s['ev']: s for s in c['steps']} for c in events['chains']}
    point = {p['ev'] for p in events['points']}
    step = {ev: s for c in chain.values() for ev, s in c.items()}
    rows, used, named = {}, set(), set()
    for l in text.split('\n'):
        if not re.match(r'^\| [A-Z]+-\d\d ', l): continue
        c = cells(l); k = c[0].split(' ')[0]
        ck(k not in rows, '编号重复 ' + k)
        rows[k] = c
        if not ck(len(c) == 9, k + ' 不是 9 列'): continue
        ck(all(c), k + ' 有空格子')
        ck(c[2] != '—', k + ' 没有步骤')
        ck(any(x != '—' for x in c[3:6]), k + ' 三边都没有期望')
        ck(re.match(r'^V[1-6]( V[1-6])*$', c[6]), f'{k} 的层级写法不对：{c[6]}')
        ck(RESULT.match(c[8]), f'{k} 的结果写法不对：{c[8]}')
        for a, b in re.findall(r'([A-S]\d\d)(?:–([A-S]\d\d))?', c[0][c[0].find('（'):]):
            used |= {f'{a[0]}{n:02d}' for n in range(int(a[1:]), int((b or a)[1:]) + 1)}
        for q in re.findall(r'`([^`]+)`', c[7]):
            ck(q in point or q in step or q in chain, f'{k} 的埋点不存在：{q}')
            named.add(q.split('.')[0] if q in step else q)
        for q in re.findall(r'停在 `([^`]+)`', c[7]):
            ck(q in step and not step[q].get('opt'), f'{k}「停在 {q}」：这一步可有可无，诊断不会指着它')
        for q in re.findall(r'以 `([^`]+)` 收尾', c[7]):
            ck(q in step and step[q].get('end'), f'{k}「{q}」不是收尾步')
    ck(used <= set(feats), f'用例引用了差距表里没有的功能：{sorted(used - set(feats))}')
    ck(set(feats) <= used, f'没有用例的功能：{sorted(set(feats) - used)}')
    ck(set(chain) <= named, f'没有用例点名的业务链：{sorted(set(chain) - named)}')
    groups = {k.split('-')[0] for k in rows}
    ref = {f'{g}-{n}' for g, n in re.findall(r'(?<![A-Z])([A-Z]+)-(\d\d)(?!\d)', text) if g in groups}
    ck(ref <= set(rows), f'引用了不存在的用例：{sorted(ref - set(rows))}')
    for q in re.findall(r'自检 `([^`]+)`', text): ck(q in items, '自检项不存在：' + q)
    return rows


def main():
    proto = json.loads(read('protocol/protocol.json'))
    events = json.loads(read('protocol/events.json'))
    items = {i['id'] for i in json.loads(read('protocol/selftest.json'))['items']}
    t03, t06 = read(D03), read(D06)
    for p, t in ((D03, t03), (D06, t06)):
        check_tables(p, t)
        check_head(p, t, proto)
        for m in re.findall(r'\]\(([^)#]+)\)', t):
            ck(m.startswith('http') or os.path.exists(os.path.join(ROOT, 'docs', m)), f'{p} 的链接不通：{m}')
    feats = check03(t03, proto)
    cases = check06(t06, feats, events, items)
    done = sum(c[7].startswith('验过') for c in feats.values())
    ran = sum(c[8] != '没跑' for c in cases.values())
    print(f'功能 {len(feats)} 行，验过 {done}；用例 {len(cases)} 条，跑过 {ran}')
    if '--todo' in sys.argv:
        for k, c in feats.items():
            if not c[7].startswith(('验过', '不做了')): print(f'  {c[0]}　{c[7]}')
        for k, c in cases.items():
            if '没过' in c[8] or c[8] == '没跑': print(f'  {c[0]}　{c[6]}　{c[8]}')
    for x in bad: print('×', x)
    print('对得上' if not bad else f'{len(bad)} 处对不上')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
