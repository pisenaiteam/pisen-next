#!/usr/bin/env python3
"""从 protocol.json 生成 C、Dart 和消息清单文档。

用法：python3 protocol/gen.py            生成
      python3 protocol/gen.py --check    只检查生成物是不是最新（给总测试用）
兼容 Python 3.9，不依赖第三方库。
"""
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'protocol', 'protocol.json')
OUT_H = os.path.join(ROOT, 'firmware', 'core', 'include', 'pn_proto_gen.h')
OUT_C = os.path.join(ROOT, 'firmware', 'core', 'src', 'gen', 'pn_proto_gen.c')
OUT_D = os.path.join(ROOT, 'packages', 'pn_protocol', 'lib', 'src', 'gen', 'messages.g.dart')
OUT_M = os.path.join(ROOT, 'docs', '02a-消息清单.md')

SCALARS = {
    'bool': ('bool', 'bool'), 'u8': ('uint8_t', 'int'), 'u16': ('uint16_t', 'int'), 'u32': ('uint32_t', 'int'),
    'i32': ('int32_t', 'int'), 'i64': ('int64_t', 'int'), 'f32': ('float', 'double'),
}
RANGE = {'u8': (0, 255), 'u16': (0, 65535), 'u32': (0, 4294967295), 'i32': (-2147483648, 2147483647),
         'i64': (-9007199254740992, 9007199254740992)}
EMBED_MAX = 5  # 操作里的对象数组，不超过这么多就放进结构体，否则只给 cJSON 指针

P = json.load(open(SRC, encoding='utf-8'))
ENUMS, TYPES = P['enums'], P['types']


class F:
    """一个字段。"""

    def __init__(self, spec):
        body, _, self.doc = spec.partition('|')
        m = re.match(r'^([a-z_0-9]+)(\?)?:([a-z_0-9]+)(?:\[(\d+)\])?$', body)
        if not m or m.group(1) == 'has':
            raise SystemExit('字段写法不对或用了保留名: ' + spec)
        self.name, self.opt, self.t, self.n = m.group(1), bool(m.group(2)), m.group(3), int(m.group(4) or 0)
        if self.t == 'id':
            self.t = 'str32'
        self.kind = self._kind()

    def _kind(self):
        if self.t in SCALARS:
            return 'scalar'
        if re.match(r'^str\d+$', self.t):
            return 'str'
        if re.match(r'^hex\d+$', self.t):
            return 'hex'
        if self.t in ENUMS:
            return 'enum'
        if self.t in TYPES:
            return 'obj'
        raise SystemExit('不认识的类型: ' + self.t)

    @property
    def size(self):
        return int(self.t[3:]) if self.kind in ('str', 'hex') else 0


def fields(specs):
    out = [F(s) for s in specs]
    names = [f.name for f in out]
    if len(set(names)) != len(names):
        raise SystemExit('字段重名: %s' % names)
    return out


# ------------------------------------------------------------------ C
def c_decl(f, in_op):
    nm = cname(f.name)
    if f.kind == 'obj' and f.n and in_op and f.n > EMBED_MAX:
        return '    const cJSON *%s;   /* %s[%d]，逐个用 pn_m_%s_dec 解 */' % (nm, f.t, f.n, f.t)
    if f.kind == 'scalar':
        base = SCALARS[f.t][0]
    elif f.kind == 'enum':
        base = 'uint8_t'
    elif f.kind == 'obj':
        base = 'pn_m_%s_t' % f.t
    elif f.kind == 'str':
        base = 'char'
    else:
        base = 'uint8_t'
    tail = ''
    if f.kind == 'str':
        tail = '[%d]' % (f.size + 1)
    if f.kind == 'hex':
        tail = '[%d]' % f.size
    note = []
    if f.kind == 'enum':
        note.append('pne_%s_t' % f.t)
    if f.doc:
        note.append(f.doc)
    cm = '   /* %s */' % '；'.join(note) if note else ''
    if f.n:
        return '    uint8_t n_%s; %s %s[%d]%s;%s' % (f.name, base, nm, f.n, tail, cm)
    return '    %s %s%s;%s' % (base, nm, tail, cm)


C_RESERVED = {'do', 'default', 'switch', 'case', 'register', 'auto', 'static', 'int', 'short', 'long'}


def cname(n):
    return n + '_' if n in C_RESERVED else n


def has_opts(fs):
    return any(f.opt for f in fs)


def c_struct(name, fs, in_op, doc):
    out = []
    if doc:
        out.append('/* %s */' % doc)
    out.append('typedef struct {')
    if has_opts(fs):
        out.append('    uint64_t has;   /* 第 n 位 = 下面 %s_HAS_xxx */' % name.upper())
    for f in fs:
        out.append(c_decl(f, in_op))
    if not fs:
        out.append('    uint8_t none;')
    out.append('} %s_t;' % name)
    i = 0
    for f in fs:
        if f.opt:
            out.append('#define %s_HAS_%s (1ULL << %d)' % (name.upper(), f.name.upper(), i))
            i += 1
    if i > 64:
        raise SystemExit('可选字段太多: ' + name)
    return '\n'.join(out) + '\n'


def c_dec_one(f, src, dst, fail):
    """把 cJSON 值 src 解到 dst。"""
    if f.kind == 'scalar':
        if f.t == 'bool':
            return 'if (!cJSON_IsBool(%s)) %s %s = cJSON_IsTrue(%s);' % (src, fail, dst, src)
        if f.t == 'f32':
            return 'if (!cJSON_IsNumber(%s)) %s %s = (float)%s->valuedouble;' % (src, fail, dst, src)
        lo, hi = RANGE[f.t]
        return 'if (!gen_num(%s, %s, %s)) %s %s = (%s)%s->valuedouble;' % (
            src, '%d.0' % lo, '%d.0' % hi, fail, dst, SCALARS[f.t][0], src)
    if f.kind == 'str':
        return 'if (!gen_str(%s, %s, sizeof %s)) %s' % (src, dst, dst, fail)
    if f.kind == 'hex':
        return 'if (!gen_hex(%s, %s, %d)) %s' % (src, dst, f.size, fail)
    if f.kind == 'enum':
        return 'if (!cJSON_IsString(%s)) %s %s = (uint8_t)pn_enum_from(PN_EN_%s, %s->valuestring);' % (
            src, fail, dst, f.t.upper(), src)
    return 'if (pn_m_%s_dec(%s, &%s)) %s' % (f.t, src, dst, fail)


def c_dec(fn, name, fs, in_op):
    o = ['const char *%s(const cJSON *j, %s_t *o)' % (fn, name), '{', '    memset(o, 0, sizeof *o);',
         '    if (!cJSON_IsObject(j)) return "obj";']
    if fs:
        o.append('    const cJSON *v;')
    for f in fs:
        fail = 'return "%s";' % f.name
        nm = cname(f.name)
        o.append('    v = cJSON_GetObjectItemCaseSensitive(j, "%s");' % f.name)
        miss = '' if f.opt else ' else return "%s";' % f.name
        sethas = ' o->has |= %s_HAS_%s;' % (name.upper(), f.name.upper()) if f.opt else ''
        if f.kind == 'obj' and f.n and in_op and f.n > EMBED_MAX:
            o.append('    if (v && !cJSON_IsNull(v)) { if (!cJSON_IsArray(v)) %s o->%s = v;%s }%s' % (fail, nm, sethas, miss))
        elif f.n:
            o.append('    if (v && !cJSON_IsNull(v)) {')
            o.append('        if (!cJSON_IsArray(v)) %s' % fail)
            o.append('        const cJSON *e; cJSON_ArrayForEach(e, v) {')
            o.append('            if (o->n_%s >= %d) break;' % (f.name, f.n))
            o.append('            ' + c_dec_one(f, 'e', 'o->%s[o->n_%s]' % (nm, f.name), fail))
            o.append('            o->n_%s++;' % f.name)
            o.append('        }%s' % sethas)
            o.append('    }%s' % miss)
        else:
            o.append('    if (v && !cJSON_IsNull(v)) { %s%s }%s' % (c_dec_one(f, 'v', 'o->' + nm, fail), sethas, miss))
    o += ['    return NULL;', '}', '']
    return '\n'.join(o)


def c_enc_val(f, src):
    if f.kind == 'scalar':
        return 'cJSON_CreateBool(%s)' % src if f.t == 'bool' else 'cJSON_CreateNumber((double)%s)' % src
    if f.kind == 'str':
        return 'cJSON_CreateString(%s)' % src
    if f.kind == 'hex':
        return 'gen_hex_new(%s, %d)' % (src, f.size)
    if f.kind == 'enum':
        return 'cJSON_CreateString(pn_enum_str(PN_EN_%s, %s))' % (f.t.upper(), src)
    return 'pn_m_%s_enc(&%s)' % (f.t, src)


def c_enc(fn, name, fs, in_op, typ=None):
    o = ['cJSON *%s(const %s_t *i)' % (fn, name), '{', '    cJSON *j = cJSON_CreateObject();', '    if (!j) return NULL;']
    if typ:
        o.append('    cJSON_AddStringToObject(j, "type", "%s");' % typ)
    if not fs:
        o.append('    (void)i;')
    for f in fs:
        nm = cname(f.name)
        guard = 'if (i->has & %s_HAS_%s) ' % (name.upper(), f.name.upper()) if f.opt else ''
        if f.kind == 'obj' and f.n and in_op and f.n > EMBED_MAX:
            o.append('    %scJSON_AddItemToObject(j, "%s", i->%s ? (cJSON *)(uintptr_t)i->%s : cJSON_CreateArray());' % (guard, f.name, nm, nm))
        elif f.n:
            o.append('    %s{ cJSON *a = cJSON_AddArrayToObject(j, "%s"); for (int k = 0; k < i->n_%s && k < %d; k++) cJSON_AddItemToArray(a, %s); }' % (
                guard, f.name, f.name, f.n, c_enc_val(f, 'i->%s[k]' % nm)))
        else:
            o.append('    %scJSON_AddItemToObject(j, "%s", %s);' % (guard, f.name, c_enc_val(f, 'i->' + nm)))
    o += ['    return j;', '}', '']
    return '\n'.join(o)


def type_order():
    done, out = set(), []

    def visit(n):
        if n in done:
            return
        done.add(n)
        for f in fields(TYPES[n]['f']):
            if f.kind == 'obj':
                visit(f.t)
        out.append(n)
    for n in TYPES:
        visit(n)
    return out


def gen_c():
    h = ['/* 由 protocol/gen.py 从 protocol/protocol.json 生成，不要手改。 */', '#pragma once',
         '#include <stdint.h>', '#include <stdbool.h>', '#include <stddef.h>', '#include "cJSON.h"', '',
         '#ifdef __cplusplus', 'extern "C" {', '#endif', '',
         '#define PN_PROTO_VERSION %d' % P['version'], '']
    for k, v in P['limits'].items():
        h.append('#define PN_LIM_%s %d' % (k.upper(), v))
    h.append('')
    h.append('/* ---------- 枚举。前缀一律 PNE_，避免和手写的 PN_ 撞名 ---------- */')
    for n, vals in ENUMS.items():
        h.append('typedef enum { ' + ', '.join('PNE_%s_%s%s' % (n.upper(), v.upper(), ' = 0' if i == 0 else '') for i, v in enumerate(vals)) + ', PNE_%s__N } pne_%s_t;' % (n.upper(), n))
    h.append('')
    h.append('typedef enum { ' + ', '.join('PN_EN_%s' % n.upper() for n in ENUMS) + ', PN_EN__N } pn_enum_id_t;')
    h += ['const char *pn_enum_str(pn_enum_id_t e, int v);          /* 越界回第一个 */',
          'int pn_enum_from(pn_enum_id_t e, const char *s);         /* 不认识回 0（第一个） */',
          'bool pn_enum_known(pn_enum_id_t e, const char *s);', '']
    h.append('/* ---------- 错误名 ---------- */')
    for k, v in P['errors'].items():
        h.append('#define PN_ERR_%s "%s"   /* %s */' % (k.upper(), k, v))
    h += ['', '/* ---------- 能力名，顺序和 pn_cap_t 一致 ---------- */', 'extern const char *const PN_CAP_NAMES[%d];' % len(P['caps']), '']
    h.append('/* ---------- 对象。dec 返回 NULL = 成功，否则是出错字段的名字。enc 的结果由调用方 cJSON_Delete ---------- */')
    c = ['/* 由 protocol/gen.py 生成，不要手改。 */', '#include "pn_proto_gen.h"', '#include <string.h>', '#include <stdlib.h>', '',
         'static bool gen_num(const cJSON *v, double lo, double hi) { return cJSON_IsNumber(v) && v->valuedouble >= lo && v->valuedouble <= hi; }',
         '/* 按 UTF-8 边界截断，不会留下半个汉字 */',
         'static bool gen_str(const cJSON *v, char *out, size_t cap)', '{',
         '    if (!cJSON_IsString(v)) return false;',
         '    size_t n = strlen(v->valuestring);',
         '    if (n >= cap) { n = cap - 1; while (n > 0 && ((unsigned char)v->valuestring[n] & 0xC0) == 0x80) n--; }',
         '    memcpy(out, v->valuestring, n); out[n] = 0; return true;', '}',
         'static int gen_nib(char ch) { return ch >= \'0\' && ch <= \'9\' ? ch - \'0\' : ch >= \'a\' && ch <= \'f\' ? ch - \'a\' + 10 : ch >= \'A\' && ch <= \'F\' ? ch - \'A\' + 10 : -1; }',
         'static bool gen_hex(const cJSON *v, uint8_t *out, size_t n)', '{',
         '    if (!cJSON_IsString(v) || strlen(v->valuestring) != n * 2) return false;',
         '    for (size_t i = 0; i < n; i++) { int a = gen_nib(v->valuestring[2 * i]), b = gen_nib(v->valuestring[2 * i + 1]); if (a < 0 || b < 0) return false; out[i] = (uint8_t)(a << 4 | b); }',
         '    return true;', '}',
         'static cJSON *gen_hex_new(const uint8_t *in, size_t n)', '{',
         '    static const char d[] = "0123456789abcdef"; char s[2 * 64 + 1];',
         '    if (n > 64) return cJSON_CreateString("");',
         '    for (size_t i = 0; i < n; i++) { s[2 * i] = d[in[i] >> 4]; s[2 * i + 1] = d[in[i] & 15]; }',
         '    s[2 * n] = 0; return cJSON_CreateString(s);', '}', '']
    for n, vals in ENUMS.items():
        c.append('static const char *const en_%s[] = { %s };' % (n, ', '.join('"%s"' % v for v in vals)))
    c.append('static const struct { const char *const *v; int n; } en_all[] = { %s };' % ', '.join('{ en_%s, %d }' % (n, len(v)) for n, v in ENUMS.items()))
    c += ['const char *pn_enum_str(pn_enum_id_t e, int v) { if ((int)e < 0 || e >= PN_EN__N) return ""; return en_all[e].v[v >= 0 && v < en_all[e].n ? v : 0]; }',
          'int pn_enum_from(pn_enum_id_t e, const char *s) { if ((int)e < 0 || e >= PN_EN__N || !s) return 0; for (int i = 0; i < en_all[e].n; i++) if (!strcmp(en_all[e].v[i], s)) return i; return 0; }',
          'bool pn_enum_known(pn_enum_id_t e, const char *s) { if ((int)e < 0 || e >= PN_EN__N || !s) return false; for (int i = 0; i < en_all[e].n; i++) if (!strcmp(en_all[e].v[i], s)) return true; return false; }',
          'const char *const PN_CAP_NAMES[%d] = { %s };' % (len(P['caps']), ', '.join('"%s"' % k for k in P['caps'])), '']
    for n in type_order():
        fs = fields(TYPES[n]['f'])
        h.append(c_struct('pn_m_' + n, fs, False, TYPES[n]['doc']))
        h.append('const char *pn_m_%s_dec(const cJSON *j, pn_m_%s_t *o);' % (n, n))
        h.append('cJSON *pn_m_%s_enc(const pn_m_%s_t *i);\n' % (n, n))
        c.append(c_dec('pn_m_%s_dec' % n, 'pn_m_' + n, fs, False))
        c.append(c_enc('pn_m_%s_enc' % n, 'pn_m_' + n, fs, False))
    h.append('/* ---------- 操作（App → 背夹） ---------- */')
    h.append('typedef enum { ' + ', '.join('PN_OP_%s' % o['op'].upper() for o in P['ops']) + ', PN_OP__N } pn_op_t;')
    h.append('typedef enum { PN_STAGE_SESSION = 0, PN_STAGE_OPEN, PN_STAGE_BOUND_OR_USB, PN_STAGE_USB } pn_stage_t;')
    h.append('typedef struct { const char *name; pn_stage_t stage; } pn_op_info_t;')
    h.append('extern const pn_op_info_t PN_OPS[PN_OP__N];')
    h.append('int pn_op_from(const char *name);   /* 没有返回 -1 */\n')
    st = {'session': 'SESSION', 'open': 'OPEN', 'bound_or_usb': 'BOUND_OR_USB', 'usb': 'USB'}
    c.append('const pn_op_info_t PN_OPS[PN_OP__N] = {\n' + ',\n'.join('    { "%s", PN_STAGE_%s }' % (o['op'], st[o.get('stage', 'session')]) for o in P['ops']) + '\n};')
    c.append('int pn_op_from(const char *name) { if (name) for (int i = 0; i < PN_OP__N; i++) if (!strcmp(PN_OPS[i].name, name)) return i; return -1; }\n')
    for o in P['ops']:
        q, r = fields(o['req']), fields(o['rsp'])
        if q:
            h.append(c_struct('pn_q_' + o['op'], q, True, o['doc']))
            h.append('const char *pn_q_%s_dec(const cJSON *j, pn_q_%s_t *o);\n' % (o['op'], o['op']))
            c.append(c_dec('pn_q_%s_dec' % o['op'], 'pn_q_' + o['op'], q, True))
        if r and not o.get('rsp_as'):
            h.append(c_struct('pn_r_' + o['op'], r, True, o['op'] + ' 的返回'))
            h.append('cJSON *pn_r_%s_enc(const pn_r_%s_t *i);\n' % (o['op'], o['op']))
            c.append(c_enc('pn_r_%s_enc' % o['op'], 'pn_r_' + o['op'], r, True))
    h.append('/* ---------- 推送（背夹 → App）。对象数组字段的 cJSON 所有权交给返回值 ---------- */')
    h.append('#define PN_PUSH_ACK  1   /* 要手机确认 */\n#define PN_PUSH_KEEP 2   /* 断线时留在发件箱 */')
    for o in P['pushes']:
        fs = fields(o['f'])
        fl = (1 if o['ack'] else 0) | (2 if o.get('keep') else 0)
        h.append('#define PN_P_%s_FLAGS %d' % (o['type'].upper(), fl))
        h.append(c_struct('pn_p_' + o['type'], fs, True, o['doc']))
        h.append('cJSON *pn_p_%s_enc(const pn_p_%s_t *i);\n' % (o['type'], o['type']))
        c.append(c_enc('pn_p_%s_enc' % o['type'], 'pn_p_' + o['type'], fs, True, o['type']))
    h += ['#ifdef __cplusplus', '}', '#endif', '']
    return '\n'.join(h), '\n'.join(c)


# ------------------------------------------------------------------ Dart
D_RESERVED = {'do', 'is', 'in', 'new', 'default', 'class', 'with', 'switch', 'case', 'null', 'true', 'false', 'this', 'super',
              'var', 'final', 'const', 'void', 'enum', 'for', 'if', 'else', 'while', 'try', 'catch', 'throw', 'return', 'break', 'continue'}


def camel(n, up=False):
    ps = n.split('_')
    s = ''.join(x[:1].upper() + x[1:] for x in ps) if up else ps[0] + ''.join(x[:1].upper() + x[1:] for x in ps[1:])
    return s + '_' if s in D_RESERVED else s


D_TYPE = {'event': 'ClipEvent', 'todo': 'Todo', 'card': 'PushCard', 'rec': 'RecItem', 'action': 'ClipAction', 'src': 'TodoSrc',
          'settings': 'ClipSettings', 'utt': 'Utterance', 'spk': 'SpeakerName', 'mtodo': 'MinuteTodo', 'ctodo': 'CallTodo',
          'segment': 'RecSegment', 'evt': 'TraceEvt', 'fw': 'FwVersions', 'ap': 'WifiAp', 'net': 'WifiNet', 'btn': 'ClipButton',
          'chip': 'CardChip', 'mark': 'RecMark', 'peer': 'PeerCard', 'badge': 'BadgeInfo', 'ride': 'RideInfo', 'price': 'PriceInfo',
          'flight': 'FlightOption', 'talk': 'TalkLine', 'track': 'TrackItem', 'revs': 'ClipRevs', 'ended': 'EndedProof',
          'fs_item': 'FsItem', 'fs_info': 'FsInfo', 'call_cfg': 'CallConfig', 'diag_item': 'DiagItem'}


def dt(n):
    return D_TYPE.get(n, camel(n, True))


def de(n):
    return 'E' + camel(n, True)


def d_base(f):
    if f.kind == 'scalar':
        return SCALARS[f.t][1]
    if f.kind in ('str', 'hex'):
        return 'String'
    return de(f.t) if f.kind == 'enum' else dt(f.t)


def d_parse(f, v):
    if f.kind == 'scalar':
        return {'bool': '_b(%s)', 'f32': '_d(%s)'}.get(f.t, '_i(%s)') % v
    if f.kind in ('str', 'hex'):
        return '_s(%s)' % v
    if f.kind == 'enum':
        return '%s.parse(_s(%s))' % (de(f.t), v)
    return '%s.fromJson(_m(%s))' % (dt(f.t), v)


def d_ser(f, v):
    return v if f.kind in ('scalar', 'str', 'hex') else ('%s.wire' % v if f.kind == 'enum' else '%s.toJson()' % v)


def d_class(cls, fs, doc, ext='', head='', extra=''):
    o = []
    if doc:
        o.append('/// ' + doc)
    o.append('class %s%s {' % (cls, ext))
    ps = []
    for f in fs:
        nm = camel(f.name)
        ty = 'List<%s>' % d_base(f) if f.n else d_base(f)
        if f.doc:
            o.append('  /// ' + f.doc)
        o.append('  final %s%s %s;' % (ty, '?' if f.opt else '', nm))
        ps.append(('this.%s' if f.opt else 'required this.%s') % nm)
    o.append('  const %s(%s);' % (cls, '{' + ', '.join(ps) + '}' if ps else ''))
    o.append('  factory %s.fromJson(Map<String, dynamic> j) => %s%s(%s);' % (
        cls, '' if fs else 'const ', cls, ', '.join('%s: %s' % (camel(f.name), (
            '_l(j[\'%s\'], (e) => %s%s)' % (f.name, d_parse(f, 'e'), '') if f.n and not f.opt else
            'j[\'%s\'] == null ? null : _l(j[\'%s\'], (e) => %s)' % (f.name, f.name, d_parse(f, 'e')) if f.n else
            'j[\'%s\'] == null ? null : %s' % (f.name, d_parse(f, 'j[\'%s\']' % f.name)) if f.opt else
            d_parse(f, 'j[\'%s\']' % f.name))) for f in fs)))
    ser = []
    if head:
        ser.append(head)
    for f in fs:
        nm = camel(f.name)
        if f.n:
            val = '%s%s.map((e) => %s).toList()' % (nm, '!' if f.opt else '', d_ser(f, 'e')) if f.kind in ('enum', 'obj') else nm
        else:
            val = d_ser(f, nm + ('!' if f.opt and f.kind in ('enum', 'obj') else ''))
        ser.append(('if (%s != null) ' % nm if f.opt else '') + '\'%s\': %s' % (f.name, val))
    o.append('  Map<String, dynamic> toJson() => {%s};' % ', '.join(ser))
    if fs:
        o.append('  %s copyWith({%s}) => %s(%s);' % (
            cls, ', '.join('%s? %s' % ('List<%s>' % d_base(f) if f.n else d_base(f), camel(f.name)) for f in fs), cls,
            ', '.join('%s: %s ?? this.%s' % (camel(f.name), camel(f.name), camel(f.name)) for f in fs)))
    if extra:
        o.append(extra)
    o.append('}\n')
    return '\n'.join(o)


def gen_dart():
    o = ['// 由 protocol/gen.py 从 protocol/protocol.json 生成，不要手改。', '// ignore_for_file: constant_identifier_names, camel_case_types, unused_element', '',
         'const int kProtoVersion = %d;' % P['version'], '', 'abstract final class Lim {']
    for k, v in P['limits'].items():
        o.append('  static const int %s = %d;' % (camel(k), v))
    o += ['}', '', 'abstract final class ClipErr {']
    for k, v in P['errors'].items():
        o.append('  /// %s' % v)
        o.append('  static const String %s = \'%s\';' % (camel(k), k))
    o += ['}', '', 'const Map<String, String> kCapNames = {%s};' % ', '.join("'%s': '%s'" % kv for kv in P['caps'].items()), '',
          'int _i(dynamic v) => v is num ? v.toInt() : 0;', 'double _d(dynamic v) => v is num ? v.toDouble() : 0;',
          'bool _b(dynamic v) => v == true;', "String _s(dynamic v) => v is String ? v : '';",
          'Map<String, dynamic> _m(dynamic v) => v is Map ? v.cast<String, dynamic>() : const {};',
          'List<T> _l<T>(dynamic v, T Function(dynamic) f) => v is List ? v.map(f).toList() : <T>[];', '']
    for n, vals in ENUMS.items():
        o.append('enum %s {' % de(n))
        o.append('  ' + ', '.join("%s('%s')" % (camel(v), v) for v in vals) + ';')
        o.append('  const %s(this.wire);\n  final String wire;' % de(n))
        o.append('  static %s parse(String s) => values.firstWhere((e) => e.wire == s, orElse: () => values.first);\n}\n' % de(n))
    for n in type_order():
        o.append(d_class(dt(n), fields(TYPES[n]['f']), TYPES[n]['doc']))
    o.append('/// 发给背夹的请求。R 是返回值的类型。\nabstract interface class ClipRequest<R> {\n  String get op;\n  Map<String, dynamic> toJson();\n  R parseRsp(Map<String, dynamic> data);\n}\n')
    o.append('/// 没有返回字段的操作用它。\nclass Ack {\n  const Ack();\n}\n')
    for op in P['ops']:
        nm = camel(op['op'], True)
        r = fields(op['rsp'])
        if op.get('rsp_as'):
            rt, rp = 'Push' + camel(op['rsp_as'], True), 'Push%s.fromJson(data)' % camel(op['rsp_as'], True)
        elif r:
            rt, rp = nm + 'Rsp', nm + 'Rsp.fromJson(data)'
        else:
            rt, rp = 'Ack', 'const Ack()'
        o.append(d_class(nm + 'Req', fields(op['req']), op['doc'], ' implements ClipRequest<%s>' % rt, "'op': '%s'" % op['op'],
                         "  @override\n  String get op => '%s';\n  @override\n  %s parseRsp(Map<String, dynamic> data) => %s;" % (op['op'], rt, rp)
                         ).replace('  Map<String, dynamic> toJson()', '  @override\n  Map<String, dynamic> toJson()'))
        if r and not op.get('rsp_as'):
            o.append(d_class(nm + 'Rsp', r, op['op'] + ' 的返回'))
    o.append('/// 背夹主动推来的消息。\nsealed class ClipPush {\n  const ClipPush();\n  String get type;\n  bool get needAck;\n  Map<String, dynamic> toJson();\n  static ClipPush? parse(Map<String, dynamic> j) => switch (j[\'type\']) {')
    for p in P['pushes']:
        o.append("        '%s' => Push%s.fromJson(j)," % (p['type'], camel(p['type'], True)))
    o.append('        _ => null,\n      };\n}\n')
    for p in P['pushes']:
        o.append(d_class('Push' + camel(p['type'], True), fields(p['f']), p['doc'], ' extends ClipPush', "'type': '%s'" % p['type'],
                         "  @override\n  String get type => '%s';\n  @override\n  bool get needAck => %s;" % (p['type'], 'true' if p['ack'] else 'false')
                         ).replace('  Map<String, dynamic> toJson()', '  @override\n  Map<String, dynamic> toJson()'))
    return '\n'.join(o)


# ------------------------------------------------------------------ 文档
def gen_md():
    o = ['# 02a 消息清单', '', '由 `protocol/gen.py` 从 `protocol/protocol.json` 生成，不要手改。分帧、会话、绑定见 [02-协议.md](02-协议.md)。', '']
    o += ['- ' + g for g in P['grammar']]
    o += ['', '## 1. App → 背夹（%d 个操作）' % len(P['ops']), '', '「何时可用」空 = 会话校验之后。', '', '| 组 | 操作 | 入参 | 返回 | 何时可用 | 说明 |', '| --- | --- | --- | --- | --- | --- |']
    st = {'open': '校验之前', 'bound_or_usb': '会话或 USB', 'usb': '只在 USB'}

    def fl(specs):
        return '<br>'.join('`%s`%s' % (s.partition('|')[0], ' ' + s.partition('|')[2] if '|' in s else '') for s in specs) or '—'
    for p in P['ops']:
        o.append('| %s | `%s` | %s | %s | %s | %s |' % (p['g'], p['op'], fl(p['req']), '同推送 `%s`' % p['rsp_as'] if p.get('rsp_as') else fl(p['rsp']), st.get(p.get('stage'), ''), p['doc']))
    o += ['', '## 2. 背夹 → App（%d 种推送）' % len(P['pushes']), '', '| 组 | 类型 | 字段 | 要确认 | 断线保留 | 说明 |', '| --- | --- | --- | --- | --- | --- |']
    for p in P['pushes']:
        o.append('| %s | `%s` | %s | %s | %s | %s |' % (p['g'], p['type'], fl(p['f']), '是' if p['ack'] else '', '是' if p.get('keep') else '', p['doc']))
    o += ['', '## 3. 对象', '', '| 名字 | 字段 | 说明 |', '| --- | --- | --- |']
    for n, t in TYPES.items():
        o.append('| `%s` | %s | %s |' % (n, fl(t['f']), t['doc']))
    o += ['', '## 4. 枚举', '', '| 名字 | 取值（第一个是默认） |', '| --- | --- |']
    for n, v in ENUMS.items():
        o.append('| `%s` | %s |' % (n, ' '.join(v)))
    o += ['', '## 5. 错误', '', '| 名字 | 意思 |', '| --- | --- |'] + ['| `%s` | %s |' % kv for kv in P['errors'].items()]
    o += ['', '## 6. 上限', '', '| 名字 | 值 |', '| --- | --- |'] + ['| `%s` | %d |' % kv for kv in P['limits'].items()]
    return '\n'.join(o) + '\n'


def check():
    for o in P['ops']:
        if any(f.name == 'op' for f in fields(o['req'])):
            raise SystemExit('请求里不能有叫 op 的字段: ' + o['op'])
        if o.get('rsp_as') and o['rsp_as'] not in [p['type'] for p in P['pushes']]:
            raise SystemExit('rsp_as 指向不存在的推送: ' + o['op'])
    for p in P['pushes']:
        if any(f.name == 'type' for f in fields(p['f'])):
            raise SystemExit('推送里不能有叫 type 的字段: ' + p['type'])


def main():
    check()
    h, c = gen_c()
    want = {OUT_H: h, OUT_C: c, OUT_D: gen_dart(), OUT_M: gen_md()}
    if '--check' in sys.argv:
        bad = [p for p, s in want.items() if not os.path.exists(p) or open(p, encoding='utf-8').read() != s]
        if bad:
            print('生成物不是最新，请跑 python3 protocol/gen.py：\n  ' + '\n  '.join(os.path.relpath(b, ROOT) for b in bad))
            return 1
        print('协议生成物是最新的')
        return 0
    for p, s in want.items():
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'w', encoding='utf-8') as fp:
            fp.write(s)
        print('写入', os.path.relpath(p, ROOT), len(s.encode('utf-8')) // 1024, 'KB')
    return 0


if __name__ == '__main__':
    sys.exit(main())
