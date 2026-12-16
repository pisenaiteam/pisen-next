#!/usr/bin/env python3
"""从 selftest.json（自检项）和 events.json（业务埋点）生成 C 表、Dart 表和 docs/05。

用法：python3 protocol/gen_diag.py            先检查，没问题再生成
      python3 protocol/gen_diag.py --check    只检查；表有错或生成物不是最新就返回 1（给总测试用）
兼容 Python 3.9，不依赖第三方库。
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IN_S, IN_E = 'protocol/selftest.json', 'protocol/events.json'
OUT_H = 'firmware/core/include/pn_diag_gen.h'
OUT_C = 'firmware/core/src/gen/pn_diag_gen.c'
OUT_D = 'packages/pn_protocol/lib/src/gen/diag.g.dart'
OUT_M = 'docs/05-自检与埋点.md'

WHO = {'fw': '背夹', 'app': '手机', 'cloud': '云端'}
MAX_NEEDS = 4          # pn_diag_def_t.needs 的格数
MAX_NAME = 48          # 自检项的名字要放得进背夹屏上一行
ID_RE = re.compile(r'^[a-z][a-z0-9_]*(\.[a-z0-9_]+)+$')

# 给用户看的话里不许出现的词。对照 docs/04 的「出错文案用大白话」
JARGON = ['固件', '协议', '会话', '握手', '令牌', '数据帧', '缓存', '埋点', '报文', '通道', '调用', '异常', '鉴权', '心跳', '归因',
          'GATT', 'MTU', 'ANCS', 'SDIO', 'I2C', 'NVS', 'HTTP', 'JSON', 'API', 'CRC', 'C6', 'P4', 'SMP', 'DNS', 'key']
# 埋点字段的说明里出现这些词，多半是想往埋点里塞内容
CONTENT = ['标题', '人名', '姓名', '号码', '原话', '密码', '地址', '网址', '文字内容', '正文', '名称']


def at(rel):
    return os.path.join(ROOT, *rel.split('/'))


def read(rel):
    with open(at(rel), encoding='utf-8') as f:
        return f.read()


def blen(s):
    return len(s.encode('utf-8'))


def dart_enum(body):
    return [x.strip() for x in re.sub(r'///[^\n]*', '', body).split(',') if x.strip()]


def facts():
    """检查时对照的契约。一律从原文件现读，不在这里另抄一份。"""
    pj = json.loads(read('protocol/protocol.json'))
    types, model = read('firmware/core/include/pn_types.h'), read('firmware/core/include/pn_model.h')
    pins = json.loads(read('firmware/tools/v3_pins.json'))
    lens = {}
    for t in ('diag_item', 'evt'):
        for s in pj['types'][t]['f']:
            m = re.match(r'([a-z_0-9]+)\??:str(\d+)', s)
            if m:
                lens[t + '.' + m.group(1)] = int(m.group(2))
    ask = re.search(r'typedef enum \{([^}]*)\} pn_diag_ask_t;', model).group(1)
    svc = re.search(r'enum ServiceErr \{([^}]*)\}', read('packages/pn_services/lib/src/api.dart')).group(1)
    # 大脑给业务模块的 BrainError.code：协议的错误名，加上手机自己判的
    mine = re.findall(r"static const String \w+ = '(\w+)';", read('packages/pn_protocol/lib/src/errors.dart')) + \
        re.findall(r"BrainError\(.*code: '(\w+)'\)", read('packages/pn_brain/lib/src/live.dart'))
    used = {}
    for g in pins['p4']['gpios']:
        if g['kind'] != 'spare':
            used['P4.%d' % g['gpio']] = g['use']
    for g in pins['c6']['pins']:
        if g['gpio'] is not None and g['kind'] != 'spare':
            used['C6.%d' % g['gpio']] = g['use']
    return {
        'suites': pj['enums']['diag_suite'], 'layers': pj['enums']['layer'], 'lens': lens,
        'max_diag': int(re.search(r'#define PN_MAX_DIAG\s+(\d+)', types).group(1)),
        'pn_err': {int(v): n for n, v in re.findall(r'PN_E_([A-Z]+) = (-\d+)', types)},
        'ask': [x.split('=')[0].strip()[len('PN_ASK_'):].lower() for x in ask.split(',') if x.strip()],
        'svc_err': dart_enum(svc), 'clip_err': list(pj['errors']) + mine,
        'pins': used,
    }


# ------------------------------------------------------------------ 检查
def check_selftest(T, F):
    e = []
    items, seen = T['items'], {}
    L = F['lens']
    if list(T['by']) != ['p4', 'c6', 'human'] or list(T['basis']) != ['spec', 'calc', 'tbd']:
        e.append('by、basis 的键和次序是写死在 C 枚举里的，不能改')
    if list(T['suites']) != F['suites']:
        e.append('套件和 protocol.json 的 diag_suite 对不上：%s / %s' % (list(T['suites']), F['suites']))
    for i, d in enumerate(items):
        k = d.get('id', '第 %d 项' % i)
        miss = [x for x in ('id', 'g', 'name', 'by', 'do', 'get', 'basis', 'ref', 'needs', 'absent', 'layer', 'why', 'fix', 'suites', 'ms') if x not in d]
        if miss:
            e.append('%s：缺 %s' % (k, '、'.join(miss)))
            continue
        extra = set(d) - {'id', 'g', 'name', 'by', 'do', 'get', 'unit', 'lo', 'hi', 'basis', 'ref', 'needs', 'absent', 'layer', 'why', 'fix', 'ask', 'suites', 'ms', 'pins'}
        if extra:
            e.append('%s：多了不认识的字段 %s' % (k, '、'.join(sorted(extra))))
        if not ID_RE.match(k):
            e.append('%s：id 只能是小写字母、数字、下划线，用点分段' % k)
        if blen(k) > L['diag_item.id']:
            e.append('%s：id 超过 %d 字节' % (k, L['diag_item.id']))
        if k in seen:
            e.append('%s：id 重复' % k)
        seen.setdefault(k, i)
        for f, ok in (('g', T['groups']), ('by', T['by']), ('basis', T['basis']), ('layer', F['layers'][1:])):
            if d[f] not in ok:
                e.append('%s：%s = %s 不认识' % (k, f, d[f]))
        for f, cap in (('name', MAX_NAME), ('unit', L['diag_item.unit']), ('why', L['diag_item.why'])):
            if blen(d.get(f, '')) > cap:
                e.append('%s：%s 有 %d 字节，最多 %d' % (k, f, blen(d[f]), cap))
        for f in ('name', 'do', 'get', 'ref', 'absent', 'why', 'fix'):
            if not str(d[f]).strip():
                e.append('%s：%s 是空的' % (k, f))
        lo, hi = d.get('lo'), d.get('hi')
        if lo is not None and hi is not None and lo > hi:
            e.append('%s：下限 %s 大于上限 %s' % (k, lo, hi))
        if d['by'] != 'human' and lo is None and hi is None and d['basis'] != 'tbd':
            e.append('%s：没有上下限，出处就只能是 tbd（待样机定）' % k)
        a = d.get('ask')
        if d['by'] == 'human' and not a:
            e.append('%s：要人看，却没写问什么' % k)
        if a:
            if a['kind'] not in F['ask']:
                e.append('%s：pn_diag_ask_t 里没有画面 %s' % (k, a['kind']))
            if blen(a['text']) > L['diag_item.ask']:
                e.append('%s：问的话有 %d 字节，最多 %d' % (k, blen(a['text']), L['diag_item.ask']))
        if len(d['needs']) > MAX_NEEDS:
            e.append('%s：依赖超过 %d 项' % (k, MAX_NEEDS))
        if not d['suites']:
            e.append('%s：不在任何套件里' % k)
        for s in d['suites']:
            if s not in F['suites']:
                e.append('%s：没有套件 %s' % (k, s))
        if 'quick' in d['suites'] and a:
            e.append('%s：开机快检里不许有要人配合的项' % k)
        for p in d.get('pins', []):
            if p not in F['pins']:
                e.append('%s：%s 不是 V3 用到的脚' % (k, p))
    if e:
        return e                      # 基本字段都不对，后面的关系检查没有意义
    by = {d['id']: d for d in items}
    for d in items:
        for n in d['needs']:
            if n not in by:
                e.append('%s：依赖的 %s 不存在' % (d['id'], n))
    if e:
        return e
    loop = cycles({d['id']: d['needs'] for d in items})
    e += loop
    for d in items:
        for n in d['needs']:
            if seen[n] >= seen[d['id']] and not loop:
                e.append('%s：依赖 %s 要排在它前面（表的顺序就是执行顺序）' % (d['id'], n))
            lack = [s for s in d['suites'] if s not in by[n]['suites']]
            if lack:
                e.append('%s：在套件 %s 里，它依赖的 %s 却不在' % (d['id'], '、'.join(lack), n))
    for s, info in T['suites'].items():
        its = [d for d in items if s in d['suites']]
        ms = sum(d['ms'] for d in its)
        if not its:
            e.append('套件 %s 是空的' % s)
        if len(its) > F['max_diag']:
            e.append('套件 %s 有 %d 项，PN_MAX_DIAG 只有 %d' % (s, len(its), F['max_diag']))
        if ms > info['budget_ms']:
            e.append('套件 %s 合计 %d ms，超过预算 %d ms' % (s, ms, info['budget_ms']))
    got = {p for d in items for p in d.get('pins', [])}
    for p in sorted(set(F['pins']) - got, key=lambda x: (x[:2], int(x[3:]))):
        e.append('%s（%s）没有任何自检项覆盖' % (p, F['pins'][p]))
    for c in T['covers']:
        if not c['items']:
            e.append('覆盖表「%s」一项都没有' % c['what'])
        for n in c['items']:
            if n not in by:
                e.append('覆盖表「%s」引用了不存在的 %s' % (c['what'], n))
    for g in T['groups']:
        if not any(d['g'] == g for d in items):
            e.append('分组 %s 是空的' % g)
    for b in T['bench']:
        if set(b) != {'what', 'limit', 'basis', 'ref', 'why'} or b['basis'] not in T['basis']:
            e.append('工装测量「%s」缺字段或出处不认识' % b.get('what'))
    return e


def cycles(g):
    """依赖图里的环。每个环只报一次，把整圈写出来。"""
    out, done = [], set()

    def walk(n, path):
        if n in path:
            out.append('依赖成环：' + ' → '.join(path[path.index(n):] + [n]))
            return
        if n in done:
            return
        for m in g[n]:
            walk(m, path + [n])
        done.add(n)
    for n in g:
        walk(n, [])
    return out


def check_events(E, T, F):
    e = []
    L, names, chains = F['lens'], set(), set()
    diag = {d['id'] for d in T['items']}
    if [x for x in F['layers'] if x != 'none'] != list(E['layers']):
        e.append('归因层和 protocol.json 的 layer 对不上')

    def words(k, s):
        for w in JARGON:
            if w in s:
                e.append('%s：给用户看的话里有「%s」' % (k, w))

    def one(k, s):
        """步骤和单点共同的检查"""
        for x in ('ev', 'name', 'who', 'layer', 'user', 'eng'):
            if not s.get(x):
                e.append('%s：缺 %s' % (k, x))
                return
        ev = s['ev']
        if not ID_RE.match(ev) or blen(ev) > L['evt.n']:
            e.append('%s：埋点名 %s 不合规（小写、点分段、≤%d 字节）' % (k, ev, L['evt.n']))
        if ev in names:
            e.append('%s：埋点名 %s 重复' % (k, ev))
        names.add(ev)
        if s['who'] not in WHO:
            e.append('%s：who = %s 不认识' % (ev, s['who']))
        if s['layer'] not in F['layers'][1:]:
            e.append('%s：归因层 %s 不合法' % (ev, s['layer']))
        if 'c' in s and s['who'] == 'fw':
            e.append('%s：背夹的 pn_trace 只带 a、b 两个数' % ev)
        for x in 'abc':
            for w in CONTENT:
                if w in s.get(x, ''):
                    e.append('%s：字段 %s 的说明里有「%s」，埋点不许带内容' % (ev, x, w))
        if s.get('codes') and s['codes'] not in E['codes']:
            e.append('%s：原因码表 %s 不存在' % (ev, s['codes']))
        elif s['who'] == 'fw' and s.get('codes') and E['codes'][s['codes']].get('field') == 's':
            e.append('%s：背夹的 pn_trace 带不了名字，不能用原因码表 %s' % (ev, s['codes']))
        for x in s.get('see', []):
            if x not in diag:
                e.append('%s：建议跑的自检 %s 不存在' % (ev, x))
        words(ev, s['user'])

    for c in E['chains']:
        k = c['id']
        if k in chains:
            e.append('链 %s 重复' % k)
        chains.add(k)
        if not c.get('about') or not c.get('time'):
            e.append('链 %s 缺说明 about 或时间依据 time' % k)
        S = c['steps']
        if [s.get('n') for s in S] != list(range(1, len(S) + 1)):
            e.append('链 %s 的步骤号不连续：%s' % (k, [s.get('n') for s in S]))
            continue
        pos = {}
        for s in S:
            one('%s 第 %d 步' % (k, s['n']), s)
            ev = s.get('ev', '')
            extra = set(s) - {'n', 'ev', 'name', 'who', 'layer', 'prev', 'ms', 'timeout', 'opt', 'end', 'user', 'eng', 'a', 'b', 'c', 'codes', 'see'}
            if extra:
                e.append('%s：多了不认识的字段 %s' % (ev, '、'.join(sorted(extra))))
            if not isinstance(s.get('ms'), int) or not isinstance(s.get('timeout'), int):
                e.append('%s：缺正常耗时 ms 或超时 timeout（0 = 不限，等人）' % ev)
            elif s['timeout'] and s['timeout'] < s['ms']:
                e.append('%s：超时 %d 比正常耗时 %d 还短' % (ev, s['timeout'], s['ms']))
            p = s.get('prev')
            if p and p not in pos:
                e.append('%s：上一步 %s 不在它前面' % (ev, p))
            if s.get('end') and not s.get('opt'):
                e.append('%s：提前结束的步骤必须是可选的' % ev)
            if s.get('who') == 'cloud' and not s.get('opt'):
                e.append('%s：云端打的点手机不一定拿得到，只能是可选步' % ev)
            pos[ev] = s['n']
        for s, w in ((S[0], '第一步'), (S[-1], '最后一步')):
            if s.get('opt'):
                e.append('链 %s 的%s不能是可选的' % (k, w))
    if 'boot' not in chains:
        e.append('缺 boot 链：诊断函数靠它的第 1 步分辨背夹的每次开机')
    for p in E['points']:
        one(p.get('ev', '单点'), p)
    for k, c in E['codes'].items():
        if c.get('field') not in ('a', 's'):
            e.append('原因码 %s：field 只能是 a（编号）或 s（名字）' % k)
        want = {'pn': {str(v): n for v, n in F['pn_err'].items()}, 'svc': {n: n for n in F['svc_err']}, 'clip': {n: n for n in F['clip_err']}}.get(k)
        have = {i: x.get('name', i) for i, x in c['items'].items()}
        if want is not None and have != want:
            e.append('原因码 %s 和源头对不上：%s' % (k, sorted(set(want.items()) ^ set(have.items()))))
        for i, x in c['items'].items():
            if set(x) - {'name', 'eng', 'layer', 'user', 'weak'} or not x.get('eng'):
                e.append('原因码 %s.%s：缺 eng，或多了不认识的字段' % (k, have[i]))
            if x.get('weak') and not x.get('user'):
                e.append('原因码 %s.%s：标了 weak 却没写 user' % (k, have[i]))
            if x.get('layer') and x['layer'] not in F['layers'][1:]:
                e.append('原因码 %s.%s：归因层 %s 不合法' % (k, have[i], x['layer']))
            words('原因码 %s.%s' % (k, have[i]), x.get('user', ''))
    return e


def prev_of(c, s):
    return s.get('prev') or (c['steps'][s['n'] - 2]['ev'] if s['n'] > 1 else '')


# ------------------------------------------------------------------ C
def cs(s):
    return '"%s"' % s.replace('\\', '\\\\').replace('"', '\\"')


def cf(v, side):
    return side if v is None else '%sf' % repr(float(v))


def cid(s):
    return s.upper().replace('.', '_')


def fw_events(E):
    return [s for c in E['chains'] for s in c['steps'] if s['who'] == 'fw'] + [p for p in E['points'] if p['who'] == 'fw']


def own_codes(E, who):
    """自己定的原因码里，这一端真用得到的。"""
    use = {s.get('codes') for c in E['chains'] for s in c['steps'] if s['who'] == who} | {p.get('codes') for p in E['points'] if p['who'] == who}
    return [(k, c) for k, c in E['codes'].items() if c.get('own') and k in use]


C_HEAD = '''/*
 * pn_diag_gen.h —— 自检项总表、埋点编号。
 * 由 protocol/gen_diag.py 从 selftest.json、events.json 生成，不要手改。说明见 docs/05-自检与埋点.md。
 */
#pragma once
#include "pn_types.h"
#include "pn_proto_gen.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==================== 自检 ==================== */
typedef pne_diag_st_t    pn_diag_st_t;       /* PNE_DIAG_ST_xxx */
typedef pne_diag_suite_t pn_diag_suite_t;    /* PNE_DIAG_SUITE_xxx */

/* 谁来判。P4、C6 测的也可能要人配合（按一下键、贴一下手机）：那时 ask 不为空，把话显示出来，但结果由机器定。
 * 只有 HUMAN 才等人回答「看到了 / 没看到」。 */
typedef enum { PN_DIAG_BY_P4 = 0, PN_DIAG_BY_C6, PN_DIAG_BY_HUMAN } pn_diag_by_t;
/* 上下限从哪来。TBD = 待样机定：现在的数是先用着的，没过不等于坏了。 */
typedef enum { PN_DIAG_SPEC = 0, PN_DIAG_CALC, PN_DIAG_TBD } pn_diag_basis_t;

/* 下标。顺序就是执行顺序：依赖的项一定排在前面。 */
typedef enum {
%(idx)s
    PN_DIAG_N
} pn_diag_idx_t;

typedef struct {
    const char *id;              /* 和 pn_diag_port_t.run、diag_item.id 用的是同一个名字 */
    const char *name;
    const char *unit;            /* "" = 没有单位 */
    const char *why;             /* 没过时大概率是什么。放得进 diag_item.why */
    const char *ask;             /* 要人配合时显示的话，放得进 diag_item.ask；NULL = 不用人 */
    float       lo, hi;          /* 没有这一头就是 ∓INFINITY；发给手机前用 isfinite 判断要不要带 */
    uint32_t    ms;              /* 预计耗时，给进度条用 */
    uint16_t    suites;          /* 1u << PNE_DIAG_SUITE_xxx */
    uint8_t     needs[%(max_needs)d], n_needs;   /* 依赖谁，PN_DIAG 的下标 */
    uint8_t     group;           /* PN_DIAG_GROUPS 的下标 */
    uint8_t     by, basis;       /* pn_diag_by_t、pn_diag_basis_t */
    uint8_t     layer;           /* pn_layer_t：没过算谁的 */
    uint8_t     ask_kind;        /* pn_diag_ask_t（pn_model.h） */
} pn_diag_def_t;

extern const pn_diag_def_t PN_DIAG[PN_DIAG_N];
#define PN_DIAG_GROUP_N %(ngroup)d
extern const char *const PN_DIAG_GROUPS[PN_DIAG_GROUP_N];    /* 分组的中文名 */
extern const char *const PN_LAYER_NAMES[PNE_LAYER__N];       /* 归因层的中文名：「硬件」「手机」… */

int pn_diag_find(const char *id);                            /* 没有返回 -1 */

/* 一整套有哪些项，按执行顺序写进 out，返回个数。依赖的项一定也在里面。out 至少 PN_MAX_DIAG 格。 */
int pn_diag_suite(pn_diag_suite_t suite, uint8_t *out, int cap);
/* 点名跑几项：把它们依赖的项一起补上，按执行顺序写进 out。不认识的名字跳过。 */
int pn_diag_pick(char (*ids)[33], int n_ids, uint8_t *out, int cap);

/* 按上下限复核。平台说没装、跳过、坏了，照平台的；平台说过了或没表态，再看读数。
 * 读数不是数（NaN）算没过。by = HUMAN 的项回 PNE_DIAG_ST_HUMAN，等人回答；它的上下限是给拿表量的人看的。 */
pn_diag_st_t pn_diag_judge(int i, pn_diag_st_t st, float val);
/* 依赖里第一个没过的（坏了、没装、被跳过），返回它的下标；-1 = 可以测。st[] 是这一轮每一项的结果。 */
int pn_diag_blocked_by(int i, const uint8_t st[PN_DIAG_N]);

/* ==================== 埋点 ==================== */
/* pn_trace(c, PN_T_xxx, ok, a, b)。a、b 填什么写在每一行后面；ok = false 时，写着「失败 a=」的换成填原因码，没写的照旧。 */
typedef enum {
%(tr)s
    PN_T__N
} pn_trace_id_t;

typedef struct { const char *name; uint8_t layer; } pn_trace_def_t;   /* name = evt.n；layer = 失败时默认算谁的 */
extern const pn_trace_def_t PN_TRACES[PN_T__N];
int pn_trace_find(const char *name);                         /* 没有返回 -1 */

/* 原因码。标着 pn 的埋点直接填 PN_E_xxx，其余用下面的。 */
%(codes)s

#ifdef __cplusplus
}
#endif
'''

C_BODY = '''
int pn_diag_find(const char *id)
{
    for (int i = 0; id && i < PN_DIAG_N; i++) if (!strcmp(PN_DIAG[i].id, id)) return i;
    return -1;
}

int pn_diag_suite(pn_diag_suite_t suite, uint8_t *out, int cap)
{
    int n = 0;
    for (int i = 0; i < PN_DIAG_N && n < cap; i++) if (PN_DIAG[i].suites & (1u << suite)) out[n++] = (uint8_t)i;
    return n;
}

int pn_diag_pick(char (*ids)[33], int n_ids, uint8_t *out, int cap)
{
    bool want[PN_DIAG_N] = { false };
    int n = 0;
    for (int k = 0; k < n_ids; k++) { int i = pn_diag_find(ids[k]); if (i >= 0) want[i] = true; }
    /* 依赖都排在前面，从后往前扫一遍就补齐了 */
    for (int i = PN_DIAG_N - 1; i >= 0; i--)
        if (want[i]) for (int k = 0; k < PN_DIAG[i].n_needs; k++) want[PN_DIAG[i].needs[k]] = true;
    for (int i = 0; i < PN_DIAG_N && n < cap; i++) if (want[i]) out[n++] = (uint8_t)i;
    return n;
}

pn_diag_st_t pn_diag_judge(int i, pn_diag_st_t st, float val)
{
    const pn_diag_def_t *d = &PN_DIAG[i];
    if (st != PNE_DIAG_ST_NONE && st != PNE_DIAG_ST_PASS) return st;
    if (d->by == PN_DIAG_BY_HUMAN) return PNE_DIAG_ST_HUMAN;
    return val >= d->lo && val <= d->hi ? PNE_DIAG_ST_PASS : PNE_DIAG_ST_FAIL;   /* NaN 两边都不成立 */
}

int pn_diag_blocked_by(int i, const uint8_t st[PN_DIAG_N])
{
    for (int k = 0; k < PN_DIAG[i].n_needs; k++) {
        int d = PN_DIAG[i].needs[k];
        if (st[d] == PNE_DIAG_ST_FAIL || st[d] == PNE_DIAG_ST_ABSENT || st[d] == PNE_DIAG_ST_SKIP) return d;
    }
    return -1;
}

int pn_trace_find(const char *name)
{
    for (int i = 0; name && i < PN_T__N; i++) if (!strcmp(PN_TRACES[i].name, name)) return i;
    return -1;
}
'''


def gen_c(T, E, F):
    items, groups = T['items'], list(T['groups'])
    by, basis = list(T['by']), list(T['basis'])
    idx = ['    PN_D_%s%s,' % (cid(d['id']), ' = 0' if i == 0 else '') for i, d in enumerate(items)]
    tr = []
    for i, s in enumerate(fw_events(E)):
        note = [s['name']]
        for x in 'ab':
            if s.get(x):
                note.append('%s=%s' % (x, s[x]))
        if s.get('codes'):
            note.append('失败 a=%s' % ('PN_E_xxx' if s['codes'] == 'pn' else 'PN_TW_%s_xxx' % s['codes'].upper()))
        tr.append('    PN_T_%s%s,   /* %s */' % (cid(s['ev']), ' = 0' if i == 0 else '', '；'.join(note)))
    codes = []
    for k, c in own_codes(E, 'fw'):
        codes.append('typedef enum {   /* %s */' % c['about'])
        codes += ['    PN_TW_%s_%s = %s,   /* %s */' % (k.upper(), x['name'].upper(), i, x['eng']) for i, x in c['items'].items()]
        codes.append('} pn_tw_%s_t;' % k)
    h = C_HEAD % {'idx': '\n'.join(idx), 'max_needs': MAX_NEEDS, 'ngroup': len(groups), 'tr': '\n'.join(tr), 'codes': '\n'.join(codes)}
    o = ['/* 由 protocol/gen_diag.py 生成，不要手改。 */', '#include "pn_diag_gen.h"', '#include <math.h>', '#include <string.h>', '',
         'const char *const PN_DIAG_GROUPS[PN_DIAG_GROUP_N] = { %s };' % ', '.join(cs(T['groups'][g]) for g in groups),
         'const char *const PN_LAYER_NAMES[PNE_LAYER__N] = { "", %s };' % ', '.join(cs(E['layers'][x]['name']) for x in F['layers'][1:]), '',
         '#define S(x) (1u << PNE_DIAG_SUITE_##x)', 'const pn_diag_def_t PN_DIAG[PN_DIAG_N] = {']
    for d in items:
        ask = d.get('ask')
        f = ['.id = ' + cs(d['id']), '.name = ' + cs(d['name']), '.unit = ' + cs(d.get('unit', '')), '.why = ' + cs(d['why'])]
        if ask:
            f += ['.ask = ' + cs(ask['text']), '.ask_kind = %d' % F['ask'].index(ask['kind'])]
        f += ['.lo = ' + cf(d.get('lo'), '-INFINITY'), '.hi = ' + cf(d.get('hi'), 'INFINITY'), '.ms = %d' % d['ms'],
              '.suites = ' + ' | '.join('S(%s)' % s.upper() for s in d['suites'])]
        if d['needs']:
            f.append('.needs = { %s }, .n_needs = %d' % (', '.join('PN_D_' + cid(n) for n in d['needs']), len(d['needs'])))
        f += ['.group = %d' % groups.index(d['g']), '.by = %d' % by.index(d['by']), '.basis = %d' % basis.index(d['basis']),
              '.layer = PNE_LAYER_' + d['layer'].upper()]
        o.append('    [PN_D_%s] = { %s },' % (cid(d['id']), ', '.join(f)))
    o += ['};', '#undef S', '', 'const pn_trace_def_t PN_TRACES[PN_T__N] = {']
    o += ['    [PN_T_%s] = { %s, PNE_LAYER_%s },' % (cid(s['ev']), cs(s['ev']), s['layer'].upper()) for s in fw_events(E)]
    o += ['};', C_BODY]
    return h, '\n'.join(o)


# ------------------------------------------------------------------ Dart
def ds(s):
    return "'%s'" % s.replace('\\', '\\\\').replace("'", "\\'").replace('$', '\\$')


def dcamel(s):
    ps = re.split(r'[._]', s)
    r = ps[0] + ''.join(x[:1].upper() + x[1:] for x in ps[1:])
    return r + '_' if r in ('in', 'is', 'do', 'new', 'default') else r


D_HEAD = '''// 由 protocol/gen_diag.py 从 selftest.json、events.json 生成，不要手改。说明见 docs/05-自检与埋点.md。
// ignore_for_file: constant_identifier_names

import 'messages.g.dart';

/* ==================== 归因层 ==================== */

/// 一层是谁、该找谁。
class LayerInfo {
  const LayerInfo(this.name, this.user, this.who);
  final String name;

  /// 给用户看的一句话。
  final String user;

  /// 谁去处理。
  final String who;
}

const Map<ELayer, LayerInfo> kLayers = {
%(layers)s
};

/* ==================== 自检 ==================== */

enum DiagBy { p4, c6, human }

/// 上下限从哪来：规格书、计算、待样机定。
enum DiagBasis { spec, calc, tbd }

/// 要背夹配合显示的画面，和固件的 pn_diag_ask_t 同序。
enum DiagAsk { %(asks)s }

class DiagDef {
  const DiagDef(this.id, this.group, this.name, {required this.by, required this.stimulus, required this.measure, this.unit = '', this.lo, this.hi, required this.basis, required this.ref, this.needs = const [], required this.absent, required this.layer, required this.why, required this.fix, this.ask, this.askText = '', required this.suites, required this.ms});
  final String id;

  /// [kDiagGroups] 的键。
  final String group;
  final String name;
  final DiagBy by;
  final String stimulus;
  final String measure;
  final String unit;

  /// null = 没有这一头的限。
  final double? lo;
  final double? hi;

  /// tbd 时界面要注明「门限还没定」，没过不等于坏了。
  final DiagBasis basis;

  /// 上下限的出处。
  final String ref;
  final List<String> needs;

  /// 怎么判「没装」。
  final String absent;
  final ELayer layer;

  /// 坏了大概率是什么、怎么排查。
  final String why;
  final String fix;
  final DiagAsk? ask;
  final String askText;
  final List<EDiagSuite> suites;
  final int ms;
}

const Map<String, String> kDiagGroups = {%(groups)s};

/// 套件：名字、说明、预算毫秒。
const Map<EDiagSuite, (String, String, int)> kDiagSuites = {
%(suites)s
};

/// 表的顺序就是执行顺序。
const List<DiagDef> kDiagItems = [
%(items)s
];

/// V3 测不到的：什么、为什么、拿什么代替。
const List<(String, String, String)> kDiagCannot = [
%(cannot)s
];

final Map<String, DiagDef> _diagById = {for (final d in kDiagItems) d.id: d};
DiagDef? diagDef(String id) => _diagById[id];

/* ==================== 埋点 ==================== */

/// 埋点名。手机端打点用这里的常量，不要手写字符串。
abstract final class TraceName {
%(names)s
}

/// 失败时填进 a 的原因码。标着 svc、clip 的步骤不用它：把 BrainError.code 填进 s。
abstract final class TraceWhy {
%(whys)s
}

/// 这一步由谁打点。
enum TraceWho { fw, app, cloud }

class TraceStep {
  const TraceStep(this.n, this.ev, this.name, {required this.who, required this.layer, this.prev = 0, required this.ms, required this.timeoutMs, this.opt = false, this.end = false, required this.user, required this.eng, this.a = '', this.b = '', this.c = '', this.codes, this.see = const []});

  /// 第几步，从 1 起。不成链的单点是 0。
  final int n;
  final String ev;
  final String name;
  final TraceWho who;
  final ELayer layer;

  /// 上一步的编号；0 = 没有。
  final int prev;

  /// 正常要多久、最多等多久（从上一步算）。超时 0 = 不限，在等人。
  final int ms;
  final int timeoutMs;

  /// 没有也不算断。
  final bool opt;

  /// 走到这里就算正常结束（取消、忽略一类）。
  final bool end;
  final String user;
  final String eng;

  /// 数字字段的含义；空 = 不用。
  final String a;
  final String b;
  final String c;

  /// 失败的原因查 [kTraceCodes] 里的哪张表。
  final String? codes;

  /// 原因是名字，写在 s 里。否则是编号，写在 a 里。
  bool get whyInS => _whyInS.contains(codes);

  /// 断在这里时建议跑的自检项。
  final List<String> see;
}

class TraceChain {
  const TraceChain(this.id, this.name, this.about, this.steps);
  final String id;
  final String name;
  final String about;
  final List<TraceStep> steps;
}

class TraceCode {
  const TraceCode(this.name, this.eng, {this.layer, this.user = '', this.weak = false});
  final String name;
  final String eng;

  /// null = 用步骤自己的归因层。
  final ELayer? layer;

  /// 空 = 用步骤自己的话。
  final String user;

  /// 原因笼统：步骤自己的话更准（「先看看有没有订单，别急着再叫一次」），只有那一步是在等人时才用 [user]。
  final bool weak;
}

/// 原因码：哪张表 → 编号或名字 → 含义。
const Map<String, Map<String, TraceCode>> kTraceCodes = {
%(codes)s
};
const Set<String> _whyInS = {%(why_s)s};

const List<TraceChain> kTraceChains = [
%(chains)s
];

/// 不成链的单点：随时可能出现，出现就值得看一眼。
const List<TraceStep> kTracePoints = [
%(points)s
];

const String _bootEv = %(boot)s;

final Map<String, TraceStep> _stepByEv = {
  for (final c in kTraceChains)
    for (final s in c.steps) s.ev: s,
  for (final p in kTracePoints) p.ev: p,
};

/// 按名字查一步或一个单点。
TraceStep? traceStep(String ev) => _stepByEv[ev];
'''

D_TAIL = r'''
/* ==================== 断在哪一步 ==================== */

enum TraceState {
  /// 没有记录：这件事没发生过，或者记录还没拿到。
  none,

  /// 正在进行，或者在等人。
  running,

  /// 走完了，包括用户自己取消这类正常结束。
  done,

  /// 断了。
  broken,

  /// 下一步该背夹打点，而背夹那边的记录还没拿到，现在判不了。
  unknown,
}

class TraceVerdict {
  const TraceVerdict(this.chain, this.state, {this.step, this.last, this.layer = ELayer.none, this.user = '', this.eng = '', this.startMs = 0, this.hits = const {}, this.missed = const [], this.fails = const []});
  final TraceChain chain;
  final TraceState state;

  /// broken：断在这一步。running、unknown：在等这一步。done：结束在这一步。
  final TraceStep? step;

  /// 最后成功走到的一步。一步都没成功时为 null。
  final TraceStep? last;

  /// 算谁的。只有 broken 时有意义。
  final ELayer layer;

  /// 给用户看的、给工程师看的。
  final String user;
  final String eng;

  /// 这一次从什么时候开始，Unix 毫秒。
  final int startMs;

  /// 步骤编号 → 这一步最后一次的记录。
  final Map<int, TraceHit> hits;

  /// 后面的都到了、自己却没有记录的必经步。业务没断，是漏打了点。
  final List<TraceStep> missed;

  /// 这一次里出过的全部失败，包括后来好了的和可选步的。
  final List<TraceHit> fails;
}

/// 一条记录，认出了是哪一步、什么时候。
class TraceHit {
  const TraceHit(this.at, this.step, this.evt);

  /// Unix 毫秒。背夹没对过时的也换算好了（整次开机都没对过时的，是开机后的毫秒）。
  final int at;
  final TraceStep step;
  final TraceEvt evt;
  bool get ok => evt.ok != false;

  /// 失败的原因。没写、不认识都是 null。
  TraceCode? get why => ok ? null : kTraceCodes[step.codes]?[step.whyInS ? evt.s : '${evt.a}'];
}

/// 两边的钟最多差这么多：背夹的时间是连上时手机给的，之后各走各的。
const int _skewMs = 2000;

/// 看最近一次 [chainId] 断在哪一步。
///
/// [evts] 手机和背夹的记录混在一起传进来；背夹的那些要保持原来的先后，没对过时的（t = 0）会按开机后的毫秒换算。
/// [now] 现在，Unix 毫秒。
/// [fwUpTo] 背夹的记录拿到了哪个时刻；不传 = 刚拿过。背夹没连着时一定要传，不然「还不知道」会被说成「断了」。
TraceVerdict diagnoseChain(String chainId, List<TraceEvt> evts, {required int now, int? fwUpTo}) {
  final c = kTraceChains.firstWhere((x) => x.id == chainId);
  final all = _hits(c, evts);
  final run = _onlyMine(all, _lastRun(all));
  if (run.isEmpty) return TraceVerdict(c, TraceState.none);

  final hit = {for (final h in run) h.step.n: h};
  var reached = 0;
  for (final h in hit.values) {
    if (h.ok && h.step.n > reached) reached = h.step.n;
  }
  final last = reached == 0 ? null : c.steps[reached - 1];
  final seenTo = fwUpTo ?? now;
  TraceVerdict out(TraceState st, TraceStep? step, {ELayer layer = ELayer.none, String user = '', String eng = ''}) => TraceVerdict(
        c, st,
        step: step, last: last, layer: layer, user: user, eng: eng, startMs: run.first.at,
        hits: hit,
        missed: [
          for (final s in c.steps)
            if (!s.opt && s.n < reached && !hit.containsKey(s.n) && !(s.who == TraceWho.fw && seenTo < hit[reached]!.at)) s,
        ],
        fails: [for (final h in run) if (!h.ok) h],
      );

  // 必经步最后一次是失败的就断在那里。后面又走到头也不算过：背夹会把「没办成」也显示出来
  for (final s in c.steps) {
    final h = hit[s.n];
    if (s.opt || h == null || h.ok) continue;
    final why = h.why, own = h.evt.layer;
    return out(
      TraceState.broken, s,
      // 码表分得最细，先听它的；原因不认识才听打点的人说的那一层
      layer: why?.layer ?? (own == null || own == ELayer.none ? s.layer : own),
      user: why == null || why.user.isEmpty || (why.weak && s.layer != ELayer.user) ? s.user : why.user,
      eng: '${s.eng}（报了失败${_whyText(h)}）',
    );
  }
  for (final s in c.steps) {
    if (!s.end && s.n != c.steps.length) continue;
    if (hit[s.n]?.ok ?? false) return out(TraceState.done, s, user: s.end ? s.user : '', eng: s.end ? s.eng : '');
  }

  // 没有失败，看下一个必经步等了多久
  final next = c.steps.firstWhere((s) => !s.opt && s.n > reached);
  final base = (hit[next.prev] ?? hit[reached] ?? run.last).at;
  final due = base + next.timeoutMs;
  if (next.timeoutMs == 0 || now <= due) return out(TraceState.running, next, user: next.timeoutMs == 0 ? next.user : '');
  if (next.who == TraceWho.fw && seenTo < due) return out(TraceState.unknown, next);
  return out(
    TraceState.broken, next,
    layer: next.layer, user: next.user,
    eng: '${next.eng}（「${last?.name ?? '开始'}」之后等了 ${((now - base) / 1000).round()} 秒没有下文，正常 ${next.ms} 毫秒）',
  );
}

String _whyText(TraceHit h) {
  if (h.step.codes == null) return '';
  final why = h.why;
  if (why != null) return '，原因 ${h.step.whyInS ? '' : '${h.evt.a} '}${why.name}：${why.eng}';
  final raw = [if (h.evt.a != null) 'a = ${h.evt.a}', if (h.evt.s != null) 's = ${h.evt.s}'].join('，');
  return raw.isEmpty ? '，没写原因' : '，原因没认出来：$raw';
}

/// 挑出这条链的记录，换算成同一个时间基准，按先后排好。
List<TraceHit> _hits(TraceChain c, List<TraceEvt> evts) {
  final at = List<int>.filled(evts.length, 0);
  // 背夹每次开机是一段；段里只要有一条对过时的，整段都能换算
  var seg = <int>[];
  var up = 0;
  void close() {
    final i = seg.indexWhere((i) => evts[i].t > 0);
    final off = i < 0 ? 0 : evts[seg[i]].t - evts[seg[i]].up;
    for (final k in seg) {
      at[k] = evts[k].t > 0 ? evts[k].t : evts[k].up + off;
    }
    seg = [];
  }

  for (var i = 0; i < evts.length; i++) {
    final e = evts[i];
    if (_stepByEv[e.n]?.who != TraceWho.fw) {
      at[i] = e.t;
      continue;
    }
    if (e.n == _bootEv || e.up < up) close();
    up = e.up;
    seg.add(i);
  }
  close();
  final mine = {for (final s in c.steps) s.ev: s};
  final out = <TraceHit>[
    for (var i = 0; i < evts.length; i++)
      if (mine[evts[i].n] != null) TraceHit(at[i], mine[evts[i].n]!, evts[i]),
  ];
  out.sort((x, y) => x.at != y.at ? x.at.compareTo(y.at) : x.step.n.compareTo(y.step.n));
  return out;
}

/// 每出现一次第 1 步就是新的一次。只要最后一次。
List<TraceHit> _lastRun(List<TraceHit> all) {
  var prev = <TraceHit>[], run = <TraceHit>[];
  for (final h in all) {
    if (h.step.n != 1) {
      run.add(h);
      continue;
    }
    prev = run;
    run = [h];
    // 钟有偏差时，对方的第 2 步可能记得比第 1 步还早。上一次已经有过同一步、又紧挨着这次开头的，归这一次
    while (prev.isNotEmpty) {
      final x = prev.last;
      final dup = prev.any((y) => !identical(x, y) && y.step.n == x.step.n) || !prev.any((y) => y.step.n == 1);
      if (x.step.who == h.step.who || h.at - x.at > _skewMs || !dup) break;
      run.add(prev.removeLast());
    }
  }
  return run;
}

/// 几个对象常常同时在走：一次推三张卡；第二场开录了，第一场还在转写。只留这一次的。
/// 第 1 步带编号就认它；背夹打的第 1 步没有编号，就认以前没露过面的编号里最晚的那个。
/// 失败时 s 可能写的是原因，所以编号只认成功的记录里出现过的；认不出的失败算这一次的，宁可多报也不藏起来。
List<TraceHit> _onlyMine(List<TraceHit> all, List<TraceHit> run) {
  if (run.isEmpty) return run;
  final ids = {for (final h in all) if (h.ok && h.evt.s != null) h.evt.s};
  String? idOf(TraceHit h) => ids.contains(h.evt.s) ? h.evt.s : null;
  var mine = idOf(run.first);
  if (mine == null) {
    final seen = {for (final h in all.toSet().difference(run.toSet())) idOf(h)};
    for (final h in run) {
      final id = idOf(h);
      if (id != null && seen.add(id)) mine = id;
    }
  }
  final out = <TraceHit>[];
  for (final h in run) {
    final id = idOf(h);
    if (id == null || id == mine) {
      out.add(h);
    } else if (h.ok) {
      // 别的对象在这一步成功了：前面那条认不出编号的失败是它的
      out.removeWhere((x) => !x.ok && idOf(x) == null && x.step.n == h.step.n);
    }
  }
  return out;
}
'''


def gen_dart(T, E, F):
    def step(s, n=0, prev=0):
        a = ['%d' % n, ds(s['ev']), ds(s['name']), 'who: TraceWho.%s' % s['who'], 'layer: ELayer.%s' % s['layer']]
        if prev:
            a.append('prev: %d' % prev)
        a += ['ms: %d' % s.get('ms', 0), 'timeoutMs: %d' % s.get('timeout', 0)]
        a += ['%s: true' % x for x in ('opt', 'end') if s.get(x)]
        a += ['user: ' + ds(s['user']), 'eng: ' + ds(s['eng'])]
        a += ['%s: %s' % (x, ds(s[x])) for x in 'abc' if s.get(x)]
        if s.get('codes'):
            a.append('codes: ' + ds(s['codes']))
        if s.get('see'):
            a.append('see: [%s]' % ', '.join(ds(x) for x in s['see']))
        return 'TraceStep(%s)' % ', '.join(a)

    def num(v):
        return repr(float(v))
    items = []
    for d in T['items']:
        a = [ds(d['id']), ds(d['g']), ds(d['name']), 'by: DiagBy.' + d['by'], 'stimulus: ' + ds(d['do']), 'measure: ' + ds(d['get'])]
        if d.get('unit'):
            a.append('unit: ' + ds(d['unit']))
        a += ['%s: %s' % (x, num(d[x])) for x in ('lo', 'hi') if d.get(x) is not None]
        a += ['basis: DiagBasis.' + d['basis'], 'ref: ' + ds(d['ref'])]
        if d['needs']:
            a.append('needs: [%s]' % ', '.join(ds(x) for x in d['needs']))
        a += ['absent: ' + ds(d['absent']), 'layer: ELayer.' + d['layer'], 'why: ' + ds(d['why']), 'fix: ' + ds(d['fix'])]
        if d.get('ask'):
            a += ['ask: DiagAsk.' + dcamel(d['ask']['kind']), 'askText: ' + ds(d['ask']['text'])]
        a += ['suites: [%s]' % ', '.join('EDiagSuite.' + s for s in d['suites']), 'ms: %d' % d['ms']]
        items.append('  DiagDef(%s),' % ', '.join(a))
    chains = []
    for c in E['chains']:
        pos = {s['ev']: s['n'] for s in c['steps']}
        chains.append('  TraceChain(%s, %s, %s, [' % (ds(c['id']), ds(c['name']), ds(c['about'])))
        chains += ['    %s,' % step(s, s['n'], pos.get(prev_of(c, s), 0)) for s in c['steps']]
        chains.append('  ]),')
    codes = []
    for k, c in E['codes'].items():
        codes.append('  %s: {' % ds(k))
        for i, x in c['items'].items():
            a = [ds(x.get('name', i)), ds(x['eng'])]
            if x.get('layer'):
                a.append('layer: ELayer.' + x['layer'])
            if x.get('user'):
                a.append('user: ' + ds(x['user']))
            if x.get('weak'):
                a.append('weak: true')
            codes.append('    %s: TraceCode(%s),' % (ds(i), ', '.join(a)))
        codes.append('  },')
    names = [(s['ev'], s['name']) for c in E['chains'] for s in c['steps']] + [(p['ev'], p['name']) for p in E['points']]
    boot = next(c for c in E['chains'] if c['id'] == 'boot')['steps'][0]['ev']
    return D_HEAD % {
        'layers': '\n'.join('  ELayer.%s: LayerInfo(%s, %s, %s),' % (k, ds(v['name']), ds(v['user']), ds(v['who'])) for k, v in E['layers'].items()),
        'asks': ', '.join(dcamel(x) for x in F['ask']),
        'groups': ', '.join('%s: %s' % (ds(k), ds(v)) for k, v in T['groups'].items()),
        'suites': '\n'.join('  EDiagSuite.%s: (%s, %s, %d),' % (k, ds(v['name']), ds(v['about']), v['budget_ms']) for k, v in T['suites'].items()),
        'items': '\n'.join(items),
        'cannot': '\n'.join('  (%s, %s, %s),' % (ds(x['what']), ds(x['why']), ds(x['instead'])) for x in T['cannot']),
        'names': '\n'.join('  /// %s\n  static const String %s = %s;' % (nm, dcamel(ev), ds(ev)) for ev, nm in names),
        'whys': '\n'.join('  /// %s\n  static const int %s = %s;' % (x['eng'], dcamel(k + '_' + x['name']), i) for k, c in own_codes(E, 'app') for i, x in c['items'].items()),
        'codes': '\n'.join(codes), 'why_s': ', '.join(ds(k) for k, c in E['codes'].items() if c['field'] == 's'), 'chains': '\n'.join(chains),
        'points': '\n'.join('  %s,' % step(p) for p in E['points']), 'boot': ds(boot),
    } + D_TAIL


# ------------------------------------------------------------------ 文档
def md(s):
    return str(s).replace('|', '\\|')


def limit_text(d):
    u = ' ' + d['unit'] if d.get('unit') else ''
    lo, hi = d.get('lo'), d.get('hi')
    if lo is None and hi is None:
        return '人看' if d['by'] == 'human' else '只记录'
    if not u and (lo, hi) == (1, None):
        return '= 1'
    if not u and (lo, hi) == (0, 1):
        return '0、1 都算过'
    f = lambda v: ('%.7g' % v).replace('-', '−')
    if lo == hi:
        return '= %s%s' % (f(lo), u)
    if lo is None:
        return '≤ %s%s' % (f(hi), u)
    if hi is None:
        return '≥ %s%s' % (f(lo), u)
    return '%s%s%s%s' % (f(lo), ' 到 ' if lo < 0 else '–', f(hi), u)


def ms_text(ms):
    if ms == 0:
        return '不限'
    if ms < 1000:
        return '%d ms' % ms
    return '%g s' % round(ms / 1000, 1 if ms < 20000 else 0) if ms < 600000 else '%g 分钟' % round(ms / 60000)


def gen_md(T, E, F):
    items = T['items']
    tbd = [d for d in items if d['basis'] == 'tbd']
    o = ['# 05 自检与埋点', '',
         '由 `protocol/gen_diag.py` 从 `protocol/selftest.json`、`protocol/events.json` 生成，不要手改。对象：写固件、App 的人，产线和维修。', '',
         '出了问题先看哪里：**手机上的「诊断」页**把每条业务链断在第几步、算谁的直接写出来（第 7 节）；断在背夹这边时，按那一步的「建议跑的自检」点名跑几项（第 3 节）。', '',
         '## 1. 算谁的', '', '| 层 | 给用户的说法 | 谁处理 |', '| --- | --- | --- |']
    o += ['| %s `%s` | %s | %s |' % (v['name'], k, md(v['user']), md(v['who'])) for k, v in E['layers'].items()]
    o += ['', '## 2. 自检怎么跑', '']
    o += ['- ' + x for x in T['rules']]
    o += ['', '结果五种：通过、不通过、**没装（不算失败）**、跳过（依赖的那一项没过）、要人看。', '',
          '| 套件 | 项数 | 预计 | 什么时候跑 |', '| --- | --- | --- | --- |']
    for s, v in T['suites'].items():
        its = [d for d in items if s in d['suites']]
        o.append('| %s `%s` | %d | %s | %s |' % (v['name'], s, len(its), ms_text(sum(d['ms'] for d in its)), md(v['about'])))
    o += ['', '### 2.1 要查某个东西，跑哪几项', '', '| 类别 | 查什么 | 跑哪几项 |', '| --- | --- | --- |']
    o += ['| %s | %s | %s |' % (c['g'], md(c['what']), ' '.join('`%s`' % n for n in c['items'])) for c in T['covers']]
    o += ['', 'P4、C6 上每一只用到的脚都至少有一项覆盖（%d 只，生成时对照 `firmware/tools/v3_pins.json` 检查）。' % len(F['pins']), '',
          '## 3. 自检项（%d 项，按执行顺序）' % len(items), '',
          '判据后面括号里是上下限的出处：规格书 / 计算 / 待样机定。依赖没过就跳过，不再测。', '']
    suite_short = {'quick': '快', 'full': '整', 'factory': '产', 'audio': '音', 'display': '屏', 'radio': '无线', 'storage': '存', 'chain': '连', 'aging': '老化'}
    o += ['套件简写：' + '、'.join('%s = %s' % (b, T['suites'][a]['name']) for a, b in suite_short.items()), '']
    for g, gn in T['groups'].items():
        o += ['### %s' % gn, '', '| 项 | 怎么测 | 判据 | 没装怎么判 | 没过算谁的、大概率是什么 | 怎么排查 | 依赖 | 套件 / 耗时 |',
              '| --- | --- | --- | --- | --- | --- | --- | --- |']
        for d in items:
            if d['g'] != g:
                continue
            ask = '<br>%s：「%s」' % ('问人' if d['by'] == 'human' else '提示人', md(d['ask']['text'])) if d.get('ask') else ''
            o.append('| %s<br>`%s` | %s → %s%s | %s（%s，%s） | %s | **%s**：%s | %s | %s | %s<br>%s |' % (
                md(d['name']), d['id'], md(d['do']), md(d['get']), ask, limit_text(d), T['basis'][d['basis']], md(d['ref']), md(d['absent']),
                E['layers'][d['layer']]['name'], md(d['why']), md(d['fix']), ' '.join('`%s`' % n for n in d['needs']) or '—',
                ' '.join(suite_short[s] for s in d['suites']), ms_text(d['ms'])))
        o.append('')
    o += ['## 4. 首板要拿仪器量的', '', '自检表管不到的几件事：上电前、关机后、睡着时。产线项 `rail.*`、`disp.elv*` 也要拿表，在第 3 节。', '',
          '| 怎么量 | 判据 | 出处 | 说明什么 |', '| --- | --- | --- | --- |']
    o += ['| %s | %s | %s：%s | %s |' % (md(b['what']), md(b['limit']), T['basis'][b['basis']], md(b['ref']), md(b['why'])) for b in T['bench']]
    o += ['', '## 5. 这台机器测不到的', '', 'V3 板上没有相应的芯片或接线，固件再怎么写也测不出来。界面和客服口径不要承诺这些。', '',
          '| 测不到什么 | 为什么 | 只能怎么办 |', '| --- | --- | --- |']
    o += ['| %s | %s | %s |' % (md(x['what']), md(x['why']), md(x['instead'])) for x in T['cannot']]
    o += ['', '## 6. 门限还没定的（%d 项）' % len(tbd), '', '这些项的数是先用着的或者还空着。样机、首批良品测过以后，改 `selftest.json` 里的 `lo`、`hi`、`basis`、`ref`，重跑生成器。', '',
          '| 项 | 现在的判据 | 要怎么定 |', '| --- | --- | --- |']
    o += ['| %s `%s` | %s | %s |' % (md(d['name']), d['id'], limit_text(d), md(d['ref'])) for d in tbd]
    o += ['', '## 7. 业务链（%d 条，%d 步）' % (len(E['chains']), sum(len(c['steps']) for c in E['chains'])), '', '### 7.0 打点的规矩', '']
    o += ['- ' + x for x in E['rules']]
    cloud = [s['ev'] for c in E['chains'] for s in c['steps'] if s['who'] == 'cloud']
    o += ['', '「耗时」是从上一步算起的正常值，「超时」是最多等多久；超过就判断在这一步。「可选」的步骤没有也不算断；「到此结束」是取消、忽略这类正常收场。', '',
          '每一步由谁打看「谁打」一列。背夹的编号在 `pn_diag_gen.h` 的 `PN_T_xxx`，手机的名字在 `diag.g.dart` 的 `TraceName`。云端只打 %d 个：%s。' % (
              len(cloud), ' '.join('`%s`' % x for x in cloud)), '']
    for c in E['chains']:
        o += ['### %s `%s`' % (c['name'], c['id']), '', c['about'], '', '时间依据：' + c['time'], '',
              '| # | 步骤 | 谁打 | 上一步 | 耗时 / 超时 | 数字字段 | 断在这里：算谁的、对用户说 | 给工程师 | 建议跑的自检 |',
              '| --- | --- | --- | --- | --- | --- | --- | --- | --- |']
        pos = {s['ev']: s['n'] for s in c['steps']}
        for s in c['steps']:
            tag = '<br>（到此结束）' if s.get('end') else '<br>（可选）' if s.get('opt') else ''
            p = prev_of(c, s)
            o.append('| %d | %s<br>`%s`%s | %s | %s | %s / %s | %s | **%s**：%s | %s | %s |' % (
                s['n'], md(s['name']), s['ev'], tag, WHO[s['who']], pos[p] if p else '—', ms_text(s['ms']) if s['ms'] else '—', ms_text(s['timeout']),
                fields_text(s, E), E['layers'][s['layer']]['name'], md(s['user']), md(s['eng']), ' '.join('`%s`' % x for x in s.get('see', [])) or '—'))
        o.append('')
    o += ['## 8. 单点（%d 个）' % len(E['points']), '', '不属于哪条链，出现就值得看一眼。', '',
          '| 埋点 | 谁打 | 数字字段 | 算谁的、对用户说 | 给工程师 | 建议跑的自检 |', '| --- | --- | --- | --- | --- | --- |']
    o += ['| %s<br>`%s` | %s | %s | **%s**：%s | %s | %s |' % (
        md(p['name']), p['ev'], WHO[p['who']], fields_text(p, E), E['layers'][p['layer']]['name'], md(p['user']), md(p['eng']),
        ' '.join('`%s`' % x for x in p.get('see', [])) or '—') for p in E['points']]
    o += ['', '## 9. 原因码', '', '归因先听这里的；写「按步骤」的，才看打点时自己带的层，再没有就用那一步的。', '']
    for k, c in E['codes'].items():
        o += ['### `%s`：%s' % (k, c['about']), '', '失败时写进 `%s`。' % c['field'], '', '| 原因 | 算谁的 | 对用户说 | 给工程师 |', '| --- | --- | --- | --- |']
        o += ['| %s | %s | %s | %s |' % (
            '`%s` %s' % (i, x['name']) if x.get('name') else '`%s`' % i, E['layers'][x['layer']]['name'] if x.get('layer') else '按步骤', (('按步骤；那一步是在等人时说：' if x.get('weak') else '') + md(x['user'])) if x.get('user') else '按步骤', md(x['eng']))
              for i, x in c['items'].items()]
        o.append('')
    return '\n'.join(o)


def fields_text(s, E):
    f = ['%s = %s' % (x, md(s[x])) for x in 'abc' if s.get(x)]
    if s.get('codes'):
        f.append('失败时 %s = 原因 `%s`' % (E['codes'][s['codes']]['field'], s['codes']))
    return '<br>'.join(f) or '—'


# ------------------------------------------------------------------
def main():
    T, E, F = json.loads(read(IN_S)), json.loads(read(IN_E)), facts()
    err = check_selftest(T, F)
    err += check_events(E, T, F)
    if err:
        print('表有 %d 处不对：' % len(err))
        print('\n'.join('  ' + x for x in err))
        return 1
    h, c = gen_c(T, E, F)
    want = {OUT_H: h, OUT_C: c, OUT_D: gen_dart(T, E, F), OUT_M: gen_md(T, E, F)}
    if '--check' in sys.argv:
        stale = [p for p, v in want.items() if not os.path.exists(at(p)) or read(p) != v]
        if stale:
            print('生成物不是最新，请跑 python3 protocol/gen_diag.py：' + '、'.join(stale))
            return 1
        print('自检和埋点的生成物是最新的')
        return 0
    for p, v in want.items():
        os.makedirs(os.path.dirname(at(p)), exist_ok=True)
        with open(at(p), 'w', encoding='utf-8') as f:
            f.write(v)
        print('写入 %s %d KB' % (p, len(v.encode('utf-8')) // 1024))
    print('自检 %d 项；业务链 %d 条 %d 步，单点 %d 个，其中背夹打 %d 个' % (
        len(T['items']), len(E['chains']), sum(len(x['steps']) for x in E['chains']), len(E['points']), len(fw_events(E))))
    return 0


if __name__ == '__main__':
    sys.exit(main())
