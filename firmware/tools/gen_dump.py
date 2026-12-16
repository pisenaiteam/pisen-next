#!/usr/bin/env python3
"""从 pn_model.h 生成 core/src/gen/pn_model_dump.c：把画面数据写成 JSON。
用法：python3 firmware/tools/gen_dump.py [--check]

约定：
  数组 xs 如果旁边有 n_xs，或者（数组叫 rows、s、btns 时）有 n，就只写前 n 个；否则全写。
  0、false、空串、空数组都不写（没有的键 = 0 / 空）。
  枚举类型的字段写名字（去掉共同前缀）；uint8_t 写数字。
"""
import os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
INC = os.path.join(ROOT, 'firmware/core/include')
OUT = os.path.join(ROOT, 'firmware/core/src/gen/pn_model_dump.c')

src = subprocess.run(['cc', '-E', '-P', '-I', INC, '-x', 'c', '-'], input='#include "pn_model.h"\n', capture_output=True, text=True, check=True).stdout
src = src[src.index('PN_PG_NONE') - 200:]
src = src[src.index('typedef enum'):]
tok = re.findall(r'[A-Za-z_]\w*|\d+|[{}\[\]();,=*+\-<|&/]', src)
pos = 0
structs, enums = {}, {}
INT = {'uint8_t', 'int8_t', 'uint16_t', 'int16_t', 'uint32_t', 'int32_t', 'int64_t', 'int'}


def peek(): return tok[pos]
def take(t=None):
    global pos
    v = tok[pos]; pos += 1
    if t and v != t: raise SystemExit(f'期待 {t}，看到 {v}：{" ".join(tok[pos-8:pos+8])}')
    return v


def const(s): return eval(s, {}, {}) if s else 0


def body():
    """{ 字段 … } → [(类型, 名字, [维度])]；类型是字符串或子字段列表"""
    take('{'); out = []
    while peek() != '}':
        if peek() == 'struct':
            take(); ty = body()
        else:
            ty = take()
            ty = {'_Bool': 'bool'}.get(ty, ty)
            if ty not in INT and ty not in ('bool', 'char') and ty not in structs and ty not in enums: raise SystemExit(f'不认识的字段类型 {ty}')
        while True:
            name = take(); dims = []
            while peek() == '[':
                take(); e = ''
                while peek() != ']': e += take()
                take(); dims.append(const(e))
            out.append((ty, name, dims))
            if peek() == ',': take(); continue
            take(';'); break
    take('}')
    return out


while pos < len(tok):
    if take() != 'typedef': continue
    k = take()
    if k == 'enum':
        take('{'); names = []
        while peek() != '}':
            names.append(take())
            while peek() not in (',', '}'): take()
            if peek() == ',': take()
        take('}'); enums[take()] = names
    elif k == 'struct':
        if peek() != '{': take()
        structs_body = body(); structs[take()] = structs_body

lines = []
w = lines.append


def prefix(names):
    p = os.path.commonprefix([n for n in names if not n.endswith('_COUNT')])
    return p[:p.rfind('_') + 1]


def emit(fields, ptr, obj, ind, depth):
    have = {f[1] for f in fields}
    pad = '    ' * ind
    for ty, name, dims in fields:
        if name == 'rev' and depth: continue
        v = f'{ptr}{name}'
        key = f'"{name}"'
        if isinstance(ty, str) and ty == 'char':
            if len(dims) == 1: w(f'{pad}put_s({obj}, {key}, {v});')
            else:
                n = count(name, have, ptr, dims[0])
                w(f'{pad}{{ cJSON *a = cJSON_CreateArray(); for (int i = 0; i < {n}; i++) cJSON_AddItemToArray(a, cJSON_CreateString({v}[i])); put_a({obj}, {key}, a); }}')
            continue
        if isinstance(ty, str) and (ty in INT or ty == 'bool' or ty in enums):
            if dims:
                n = count(name, have, ptr, dims[0])
                w(f'{pad}{{ cJSON *a = cJSON_CreateArray(); for (int i = 0; i < {n}; i++) cJSON_AddItemToArray(a, cJSON_CreateNumber({v}[i])); put_a({obj}, {key}, a); }}')
            elif ty == 'bool': w(f'{pad}put_b({obj}, {key}, {v});')
            elif ty in enums: w(f'{pad}put_s({obj}, {key}, name_of({v}, {ty}_names, (int)PN_ARRAY_LEN({ty}_names)));')
            else: w(f'{pad}put_n({obj}, {key}, {v});')
            continue
        d = depth + 1
        if dims:
            n = count(name, have, ptr, dims[0])
            w(f'{pad}{{ cJSON *a{d} = cJSON_CreateArray();')
            w(f'{pad}  for (int i{d} = 0; i{d} < {n}; i{d}++) {{ cJSON *o{d} = cJSON_CreateObject();')
            if isinstance(ty, list): emit(ty, f'{v}[i{d}].', f'o{d}', ind + 1, d)
            else: w(f'{pad}    d_{ty}(o{d}, &{v}[i{d}]);')
            w(f'{pad}    cJSON_AddItemToArray(a{d}, o{d}); }}')
            w(f'{pad}  put_a({obj}, {key}, a{d}); }}')
        else:
            w(f'{pad}{{ cJSON *o{d} = cJSON_CreateObject();')
            if isinstance(ty, list): emit(ty, f'{v}.', f'o{d}', ind + 1, d)
            else: w(f'{pad}  d_{ty}(o{d}, &{v});')
            w(f'{pad}  put_a({obj}, {key}, o{d}); }}')


def count(name, have, ptr, dim):
    for c in (f'n_{name}', 'n_' + name.rstrip('s'), 'n_line' if name == 'lines' else ''):
        if c in have: return f'min_i({ptr}{c}, {dim})'
    if name in ('rows', 's', 'btns') and 'n' in have: return f'min_i({ptr}n, {dim})'
    return str(dim)


used_enums = {ty for f in structs.values() for ty, _, _ in f if isinstance(ty, str) and ty in enums}
for e in sorted(used_enums):
    p = prefix(enums[e])
    names = [n[len(p):] for n in enums[e] if not n.endswith('_COUNT')]
    w(f'static const char *const {e}_names[] = {{ ' + ', '.join(f'"{n}"' for n in names) + ' };')
w('')
order = [s for s in structs if s != 'pn_model_t' and not s.endswith('intent_t')]
for s in order:
    w(f'static void d_{s}(cJSON *o, const {s} *v)'); w('{'); emit(structs[s], 'v->', 'o', 1, 0); w('}'); w('')
w('cJSON *pn_vm_dump(const pn_model_t *m, const char *name)')
w('{')
w('    cJSON *o = cJSON_CreateObject();')
for ty, name, dims in structs['pn_model_t']:
    if ty in structs: w(f'    if (!strcmp(name, "{name}")) d_{ty}(o, &m->{name});')
w('    return o;')
w('}')

text = '''/* 由 firmware/tools/gen_dump.py 从 pn_model.h 生成，不要手改。 */
#include "../pn_internal.h"
#include <string.h>

static int min_i(int a, int b) { return a < b ? a : b; }
static void put_s(cJSON *o, const char *k, const char *s) { if (s && *s) cJSON_AddStringToObject(o, k, s); }
static void put_n(cJSON *o, const char *k, double v) { if (v != 0) cJSON_AddNumberToObject(o, k, v); }
static void put_b(cJSON *o, const char *k, bool v) { if (v) cJSON_AddTrueToObject(o, k); }
static void put_a(cJSON *o, const char *k, cJSON *a) { if (a && a->child) cJSON_AddItemToObject(o, k, a); else cJSON_Delete(a); }
static const char *name_of(int v, const char *const *t, int n) { return v > 0 && v < n ? t[v] : ""; }

''' + '\n'.join(lines) + '\n'

if '--check' in sys.argv:
    old = open(OUT, encoding='utf-8').read() if os.path.exists(OUT) else ''
    if old != text: sys.exit('pn_model_dump.c 不是最新的，请运行 python3 firmware/tools/gen_dump.py')
    print('最新'); sys.exit(0)
with open(OUT, 'w', encoding='utf-8') as f: f.write(text)
print(f'写好 {os.path.relpath(OUT, ROOT)}：{len(order)} 个结构，{len(text)} 字节')
