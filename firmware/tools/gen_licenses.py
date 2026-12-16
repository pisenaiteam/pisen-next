#!/usr/bin/env python3
"""背夹固件里用到的开源代码和许可原文，给 App「关于 › 开源许可」用。许可证要求随产品给出声明，背夹自己的屏不适合看长文。

不靠人列：从链接结果（.map）里找真正进了固件的目标文件，查到源文件或预编译库，再往上找最近的许可证文件。
换了组件、升了版本，重编以后重跑一次就对了。

用法：firmware/tools/gen_licenses.py [--check] [编译目录…]      默认 ~/esp/pisen-next-build/fw-p4 和 fw-c6
输出：app/assets/legal/clip_licenses.json。--check 只核对，不一样就返回 1。
碰到不能随便分发的许可证（GPL、LGPL、MPL、非商用）会列出来并返回 1。
"""
import glob, json, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, 'app/assets/legal/clip_licenses.json')
BUILD = os.path.expanduser('~/esp/pisen-next-build')
IS_LIC = re.compile(r'(LICEN[SC]E|COPYING|NOTICE|FTL)([._-].*)?$', re.I)

# 同一个目录里放着好几份、或者许可证不在最近的上级目录里的，在这里指定。键是路径里的一段
PICK = {
    'esp_libc/': ['COPYING.picolibc'],                       # NEWLIB 那份的内容这里面都有
    'espressif__freetype/': ['freetype/docs/FTL.TXT'],       # 双许可，选 FTL，不选 GPL
    'wpa_supplicant/': ['COPYING', 'README'],                # 条款写在 README 里，COPYING 只有版权声明
}
# 名字写得像样一点；没列的用目录名
NAMES = {
    'lwip/lwip': 'lwIP', 'mbedtls/mbedtls': 'Mbed TLS', 'tf-psa-crypto': 'TF-PSA-Crypto', 'wpa_supplicant': 'wpa_supplicant',
    'nimble/nimble': 'Apache NimBLE', 'FreeRTOS-Kernel': 'FreeRTOS', 'tinycrypt': 'TinyCrypt', 'esp_phy/lib': 'Espressif 射频库', 'esp_wifi/lib': 'Espressif Wi-Fi 库',
    'esp_coex/lib': 'Espressif 共存库', 'bt-lib': 'Espressif 蓝牙控制器库', 'esp_libc': 'picolibc', 'http_parser': 'http-parser', 'linenoise': 'linenoise', 'argtable3': 'argtable3',
}
GCC = ('libgcc 和 libstdc++ 按 GPL-3.0 加 GCC Runtime Library Exception 3.1 发布。这个例外允许把它们链接进任何程序，不影响程序本身的许可。\n'
       'https://www.gnu.org/licenses/gcc-exception-3.1.html')


def spdx(t):
    """粗认一下是哪种，给人看和拦截用。不认识就老实写「见原文」。"""
    s = re.sub(r'\s+', ' ', t)
    if 'FreeType Project LICENSE' in s: return 'FTL'
    if 'Apache License' in s and 'dual' in s[:400]: return 'Apache-2.0'          # 双许可，我们选 Apache-2.0
    if re.search(r'GNU (LESSER|LIBRARY) GENERAL PUBLIC', s, re.I): return 'LGPL'
    if re.search(r'GNU GENERAL PUBLIC LICENSE', s) and 'BSD license' not in s: return 'GPL'
    if 'Mozilla Public License' in s: return 'MPL'
    if 'NonCommercial' in s: return '非商用'
    if re.search(r'Apache License,? Version 2', s): return 'Apache-2.0'
    if 'SIL OPEN FONT LICENSE' in s.upper(): return 'OFL-1.1'
    if 'Espressif' in s and re.search(r'ESPRESSIF (MIT|PRODUCT|SYSTEMS)[^.]{0,80}(only|solely|products)', s, re.I): return 'Espressif MIT'
    if 'Permission is hereby granted, free of charge' in s: return 'MIT'
    if 'Redistribution and use in source and binary forms' in s: return 'BSD'
    if 'This software is provided \'as-is\'' in s or 'This software is provided "as-is"' in s or "'as-is', without any express" in s: return 'zlib'
    return '见原文'


def linked(build):
    """进了固件的目标文件对应的源文件，和预编译库。"""
    m = glob.glob(build + '/pisen_next_*.map')
    if not m: sys.exit(f'{build} 里没有 .map，先编固件：tools/fw_build.sh')
    text = open(m[0], encoding='utf-8', errors='replace').read()
    text = text[text.index('Linker script and memory map'):]
    # 「 段 地址 大小 库(成员)」，大小为 0 的没占地方，不算
    used = {(os.path.normpath(os.path.join(build, a)), o) for size, a, o in re.findall(r'0x[0-9a-f]+\s+(0x[0-9a-f]+) (\S+\.a)\(([^)]+)\)', text) if int(size, 16)}
    cc = {}
    for e in json.load(open(build + '/compile_commands.json', encoding='utf-8')):
        o = e.get('output') or re.search(r' -o (\S+)', e['command']).group(1)
        cc.setdefault(os.path.basename(o), []).append((os.path.normpath(os.path.join(e['directory'], o)), os.path.normpath(e['file'])))
    out = set()
    for a, o in used:
        src = [f for p, f in cc.get(o, []) if p.startswith(os.path.dirname(a) + '/')]
        out.update(src or [a])
    return out


def nearest(path, roots):
    """往上找最近的许可证文件。返回 (所在目录, [文件])；找到组件的根还没有就交给上一层。"""
    for key, files in PICK.items():
        if key in path:
            base = path[:path.index(key) + len(key)]
            hit = [base + f for f in files if os.path.isfile(base + f)]
            if hit: return base.rstrip('/'), hit
    d, at, got = os.path.dirname(path), None, []
    while len(d) > 1:
        hit = sorted(os.path.join(d, f) for f in os.listdir(d) if IS_LIC.match(f) and os.path.isfile(os.path.join(d, f))) if os.path.isdir(d) else []
        at, got = at or (d if hit else None), got + hit
        # 只有 NOTICE 的还没完，它说的那份许可证在更上面
        if any(not os.path.basename(f).upper().startswith('NOTICE') for f in hit) or d in roots: return at or d, got
        d = os.path.dirname(d)
    return None, []


def version(d, idf):
    """托管组件的版本写在自己的 idf_component.yml 里；IDF 自带的跟 IDF 走。"""
    while len(d) > 1:
        y = os.path.join(d, 'idf_component.yml')
        if os.path.isfile(y) and 'managed_components' in d:
            m = re.search(r'^version:\s*["\']?([^"\'\s]+)', open(y, encoding='utf-8').read(), re.M)
            return m.group(1) if m else ''
        if d == idf: return ''
        d = os.path.dirname(d)
    return ''


def name_of(d, idf):
    if d == idf: return 'ESP-IDF'
    m = re.search(r'managed_components/([^/]+)', d)
    if m and d.endswith(m.group(1)): return m.group(1).split('__')[-1]
    return next((v for k, v in NAMES.items() if d.endswith(k)), os.path.basename(d))


def condense(t):
    """picolibc 那份按文件逐个列版权，230 KB，手机上没法看。按许可证归类，版权声明和条款原文都留着，只去掉文件名。"""
    who, texts, bsd = {}, {}, t.split('\n\n')
    i = 0
    while i < len(bsd):
        m = re.match(r'Files: (.*?)\nCopyright: (.*?)\nLicense: (\S+)', bsd[i], re.S)
        if m:
            # 脚本和测试不进固件
            if not all(re.search(r'^(scripts|test|debian)/|\.(sh|py|pl|md)$', f) for f in m.group(1).split()):
                for c in m.group(2).split('\n'): who.setdefault(m.group(3), {}).setdefault(c.strip(), 1)
        elif bsd[i].startswith('License: '):
            j = i + 1
            while j < len(bsd) and not re.match(r'(Files|License): ', bsd[j]): j += 1
            k, _, rest = '\n\n'.join(bsd[i:j]).partition('\n')
            texts[k[9:].strip()] = re.sub(r'^ \.?', '', rest, flags=re.M).strip()
            i = j - 1
        i += 1
    gone = [k for k in who if k not in texts]
    assert not gone, gone
    return '\n\n———\n\n'.join('\n'.join('Copyright ' + c for c in who[k]) + '\n\n' + texts[k] for k in who)


def read(f):
    t = open(f, encoding='utf-8', errors='replace').read().strip()
    if f.endswith('COPYING.picolibc'): return condense(t)
    if f.endswith('wpa_supplicant/README'): t = t[t.index('License\n-------'):t.index('SUCH DAMAGE.') + 12]      # 后面全是使用说明
    return t


def main():
    check = '--check' in sys.argv
    builds = [os.path.abspath(a) for a in sys.argv[1:] if not a.startswith('--')] or [BUILD + '/fw-p4', BUILD + '/fw-c6']
    items, missing = {}, {}
    for b in builds:
        desc = json.load(open(b + '/project_description.json', encoding='utf-8'))
        idf = os.path.normpath(desc['idf_path'])
        chip = {'esp32p4': 'P4', 'esp32c6': 'C6'}[desc['target']]
        roots = {os.path.normpath(c['dir']) for c in desc['build_component_info'].values() if c.get('dir') and 'managed_components' in c['dir']} | {idf}
        for src in sorted(linked(b)):
            if src.startswith(ROOT + '/') and 'managed_components' not in src: continue          # 我们自己写的
            if src.startswith(b + '/'): continue                                                # 编译时生成的
            if '/riscv32-esp-elf/' in src:
                if not re.search(r'/lib(c|m|nosys)\.a$', src):
                    items.setdefault('gcc', {'name': 'GCC 运行库', 'ver': '', 'kind': 'GPL-3.0 加例外', 'in': set(), 'texts': [GCC]})['in'].add(chip)
                    continue
                src = idf + '/components/esp_libc/libc.a'      # 工具链里编好的 C 库，许可证 IDF 里带着一份
            d, lic = nearest(src, roots)
            if not lic:
                missing.setdefault(d or src, src); continue
            texts = [read(f) for f in lic]
            if d == idf: texts.append(read(idf + '/docs/en/COPYRIGHT.rst'))      # IDF 里夹带的其他代码，官方列在这一份里
            top = re.match(r'.*managed_components/[^/]+', d)
            # 组件里套着的目录，许可证和组件自己的一样，就算同一项
            if top and top.group() != d and texts == [read(f) for f in nearest(top.group() + '/x', roots)[1]]: d = top.group()
            it = items.setdefault(d, {'name': name_of(d, idf), 'ver': version(d, idf) if not top or top.group() == d else '', 'in': set(), 'texts': texts})
            it['in'].add(chip)
    font = os.path.join(ROOT, 'firmware/ui/fonts/OFL.txt')
    items['font'] = {'name': 'Noto Sans CJK SC 字体（裁剪过）', 'ver': '', 'in': {'P4'}, 'texts': [read(font)]}

    out, bad = {}, []
    for it in items.values():                      # 同名的并成一项，例如组件和它里面那份上游代码
        o = out.setdefault(it['name'], {'name': it['name'], 'ver': '', 'kind': it.get('kind'), 'in': set(), 'texts': []})
        o['ver'] = o['ver'] or it['ver']
        o['in'] |= it['in']
        o['texts'] += [t for t in it['texts'] if t not in o['texts']]
    rows = []
    for o in sorted(out.values(), key=lambda o: o['name'].lower()):
        text = '\n\n———\n\n'.join(o['texts'])
        kind = o['kind'] or ('多种，见原文' if text.count('———') > 10 else next((k for k in map(spdx, o['texts']) if k != '见原文'), '见原文'))
        if kind in ('GPL', 'LGPL', 'MPL', '非商用'): bad.append(f'{o["name"]}：{kind}')
        rows.append({'name': o['name'], 'ver': o['ver'], 'kind': kind, 'in': sorted(o['in']), 'text': text})
    body = json.dumps(rows, ensure_ascii=False, indent=1) + '\n'
    for r in rows: print(f'  {r["name"]:34} {r["ver"]:12} {r["kind"]:14} {"、".join(r["in"])}')
    for d, s in missing.items(): print(f'✗ 没找到许可证：{d}（例如 {s}）')
    for b in bad: print(f'✗ 不能随便分发：{b}')
    old = open(OUT, encoding='utf-8').read() if os.path.isfile(OUT) else ''
    if check:
        if old != body: print('✗ clip_licenses.json 过期了，重跑 firmware/tools/gen_licenses.py')
        return 1 if old != body or missing or bad else 0
    with open(OUT, 'w', encoding='utf-8') as f: f.write(body)
    print(f'{len(rows)} 项，写进 {os.path.relpath(OUT, ROOT)}（{len(body.encode()) // 1024} KB）')
    return 1 if missing or bad else 0


if __name__ == '__main__':
    sys.exit(main())
