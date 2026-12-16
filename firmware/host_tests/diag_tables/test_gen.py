#!/usr/bin/env python3
"""故意把两张表改坏，看 gen_diag.py 每一种检查都拦得住，而且说得清是哪一项。"""
import copy
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
sys.path.insert(0, os.path.join(ROOT, 'protocol'))
import gen_diag as G  # noqa: E402
import json  # noqa: E402

T0, E0, F = json.loads(G.read(G.IN_S)), json.loads(G.read(G.IN_E)), G.facts()
bad = []
count = [0]


def expect(name, errs, *words):
    """errs 里要有一条同时含这些词。words 为空 = 不该有错。"""
    count[0] += 1
    ok = not errs if not words else any(all(w in x for w in words) for x in errs)
    if not ok:
        bad.append('%s：要有 %s，实际 %s' % (name, words or '零条错', errs[:4]))


def st(name, change, *words):
    t = copy.deepcopy(T0)
    change(t, {d['id']: d for d in t['items']})
    expect(name, G.check_selftest(t, F), *words)


def ev(name, change, *words):
    e = copy.deepcopy(E0)
    change(e, {s['ev']: s for c in e['chains'] for s in c['steps']}, {c['id']: c for c in e['chains']})
    expect(name, G.check_events(e, T0, F), *words)


def put(d, **kv):
    d.update(kv)


def drop(d, *ks):
    for k in ks:
        d.pop(k)


# ---------------------------------------------------------------- 自检表
st('原表', lambda t, i: None)
st('id 重复', lambda t, i: put(i['sd.rw'], id='pwr.vbat'), 'pwr.vbat', '重复')
st('id 不合规', lambda t, i: put(i['sd.rw'], id='SD.rw'), 'SD.rw', '小写')
st('id 太长', lambda t, i: put(i['sd.rw'], id='a.' + 'b' * 40), '超过 32')
st('缺字段', lambda t, i: drop(i['sd.rw'], 'why'), 'sd.rw', '缺 why')
st('多字段', lambda t, i: put(i['sd.rw'], limit=3), 'sd.rw', '不认识的字段 limit')
st('分组不认识', lambda t, i: put(i['sd.rw'], g='x'), 'sd.rw', 'g = x')
st('归因层不合法', lambda t, i: put(i['sd.rw'], layer='none'), 'sd.rw', 'layer = none')
st('出处不认识', lambda t, i: put(i['sd.rw'], basis='guess'), 'sd.rw', 'basis = guess')
st('出处是空的', lambda t, i: put(i['sd.rw'], ref=' '), 'sd.rw', 'ref 是空的')
st('下限大于上限', lambda t, i: put(i['pwr.vbat'], lo=5000), 'pwr.vbat', '大于上限')
st('没有上下限却写规格书', lambda t, i: put(i['chip.temp'], basis='spec'), 'chip.temp', '只能是 tbd')
st('要人看没写问什么', lambda t, i: drop(i['led.rec'], 'ask'), 'led.rec', '没写问什么')
st('画面不认识', lambda t, i: put(i['disp.red'], ask={'kind': 'pink', 'text': '好吗'}), 'disp.red', 'pink')
st('问的话太长', lambda t, i: put(i['disp.red'], ask={'kind': 'red', 'text': '长' * 41}), 'disp.red', '123 字节')
st('why 按字节算太长', lambda t, i: put(i['sd.rw'], why='坏' * 54), 'sd.rw', 'why 有 162 字节')
st('快检里不许问人', lambda t, i: put(i['pwr.vbat'], ask={'kind': 'plain', 'text': '好吗'}), 'pwr.vbat', '快检')
st('依赖不存在', lambda t, i: put(i['sd.rw'], needs=['sd.nope']), 'sd.rw', 'sd.nope 不存在')
st('依赖成环', lambda t, i: put(i['sd.mount'], needs=['sd.rw']), '依赖成环', 'sd.mount', 'sd.rw')
st('自己依赖自己', lambda t, i: put(i['sd.rw'], needs=['sd.rw']), '依赖成环', 'sd.rw → sd.rw')
st('依赖排在后面', lambda t, i: put(i['chip.rev'], needs=['mem.size']), 'chip.rev', '排在它前面')
st('依赖不在套件里', lambda t, i: i['fw.parts']['suites'].remove('storage'), 'data.mount', 'storage', 'fw.parts')
st('依赖太多', lambda t, i: put(i['age.mix'], needs=['sd.rw', 'sd.mount', 'c6.boot', 'mem.size', 'pwr.vbat']), 'age.mix', '超过 4')
st('套件不认识', lambda t, i: i['sd.rw']['suites'].append('x'), 'sd.rw', '没有套件 x')
st('套件和协议对不上', lambda t, i: t['suites'].pop('aging'), 'diag_suite 对不上')
st('超过预算', lambda t, i: put(i['pwr.vbat'], ms=1400), '套件 quick', '超过预算')
st('套件装不下', lambda t, i: t['items'].extend(dict(i['pwr.vbat'], id='x.n%d' % k, suites=['factory'], ms=0) for k in range(9)), '套件 factory', 'PN_MAX_DIAG')
st('脚没覆盖', lambda t, i: drop(i['motor.run'], 'pins'), 'P4.10', '没有任何自检项覆盖')
st('脚不存在', lambda t, i: put(i['motor.run'], pins=['P4.3']), 'motor.run', 'P4.3')
st('覆盖表引用错', lambda t, i: t['covers'][0]['items'].append('x.y'), '不存在的 x.y')
st('分组空了', lambda t, i: t['groups'].update(zzz='空的'), 'zzz')
st('工装测量缺出处', lambda t, i: t['bench'][0].pop('ref'), '工装测量', '缺字段')

# ---------------------------------------------------------------- 埋点表
ev('原表', lambda e, s, c: None)
ev('步骤号断了', lambda e, s, c: put(s['rec.disk'], n=9), '链 rec', '不连续')
ev('埋点名重复', lambda e, s, c: put(s['rec.disk'], ev='rec.enc'), 'rec.enc', '重复')
ev('埋点名太长', lambda e, s, c: put(s['rec.disk'], ev='rec.' + 'x' * 30), '不合规')
ev('归因层不合法', lambda e, s, c: put(s['rec.disk'], layer='disk'), 'rec.disk', 'disk 不合法')
ev('上一步不在前面', lambda e, s, c: put(s['rec.disk'], prev='rec.sum'), 'rec.disk', 'rec.sum 不在它前面')
ev('超时比正常还短', lambda e, s, c: put(s['rec.disk'], timeout=100), 'rec.disk', '还短')
ev('没写超时', lambda e, s, c: drop(s['rec.disk'], 'timeout'), 'rec.disk', '缺正常耗时')
ev('第一步可选', lambda e, s, c: put(s['rec.start'], opt=True), '链 rec', '第一步')
ev('最后一步可选', lambda e, s, c: put(s['rec.show'], opt=True), '链 rec', '最后一步')
ev('提前结束却必经', lambda e, s, c: drop(s['rec.cancel'], 'opt'), 'rec.cancel', '必须是可选')
ev('云端必经', lambda e, s, c: drop(s['bind.issue'], 'opt'), 'bind.issue', '可选步')
ev('背夹带了 c', lambda e, s, c: put(s['rec.disk'], c='多少字节'), 'rec.disk', '只带 a、b')
ev('带内容', lambda e, s, c: put(s['card.make'], b='标题'), 'card.make', '不许带内容')
ev('用户看不懂的词', lambda e, s, c: put(s['rec.disk'], user='NVS 写入异常'), 'rec.disk', 'NVS')
ev('原因码里用户看不懂的词', lambda e, s, c: put(e['codes']['wifi']['items']['1'], user='固件不认'), 'wifi.psk', '固件')
ev('原因码表不存在', lambda e, s, c: put(s['rec.disk'], codes='disk'), 'rec.disk', '原因码表 disk')
ev('原因码和 PN_E 对不上', lambda e, s, c: e['codes']['pn']['items'].pop('-6'), '原因码 pn', '对不上')
ev('原因和 ServiceErr 对不上', lambda e, s, c: e['codes']['svc']['items'].pop('offline'), '原因码 svc', 'offline')
ev('原因和 BrainError.code 对不上', lambda e, s, c: e['codes']['clip']['items'].pop('no_clip'), '原因码 clip', 'no_clip')
ev('原因和协议错误名对不上', lambda e, s, c: e['codes']['clip']['items'].update(oops={'eng': '没有这个'}), '原因码 clip', 'oops')
ev('没说原因写在哪个字段', lambda e, s, c: drop(e['codes']['svc'], 'field'), '原因码 svc', 'field')
ev('背夹的点用了按名字的码表', lambda e, s, c: put(s['rec.disk'], codes='clip'), 'rec.disk', '带不了名字')
ev('笼统的原因没写兜底的话', lambda e, s, c: drop(e['codes']['pn']['items']['-6'], 'user'), '原因码 pn.IO', 'weak')
ev('原因码归因层不合法', lambda e, s, c: put(e['codes']['ble']['items']['1'], layer='phone'), '原因码 ble.off', 'phone')
ev('建议的自检不存在', lambda e, s, c: put(s['rec.disk'], see=['sd.nope']), 'rec.disk', 'sd.nope 不存在')
ev('缺时间依据', lambda e, s, c: drop(c['rec'], 'time'), '链 rec', '时间依据')
ev('链重复', lambda e, s, c: e['chains'].append(c['off']), '链 off 重复')
ev('缺开机链', lambda e, s, c: e['chains'].remove(c['boot']), '缺 boot 链')
ev('单点也检查', lambda e, s, c: put(e['points'][0], layer='x'), 'link.bad_frame', 'x 不合法')
ev('层和协议对不上', lambda e, s, c: e['layers'].pop('cloud'), '归因层和 protocol.json')

# ---------------------------------------------------------------- --check 认得出生成物过期
real, argv = G.read, sys.argv
sys.argv = ['gen_diag.py', '--check']
try:
    out = sys.stdout
    for rel in (G.OUT_H, G.OUT_C, G.OUT_D, G.OUT_M):
        G.read = lambda r, rel=rel: real(r) + (' ' if r == rel else '')
        sys.stdout = open(os.devnull, 'w')
        rc = G.main()
        sys.stdout.close()
        sys.stdout = out
        expect('过期的 ' + rel, [] if rc == 1 else ['没认出来'])
finally:
    G.read, sys.argv = real, argv

print('%d 例 %d 失败' % (count[0], len(bad)))
print('\n'.join('  ' + x for x in bad))
sys.exit(1 if bad else 0)
