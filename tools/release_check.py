#!/usr/bin/env python3
"""发布前检查：哪些开关、文本、密钥还停在开发状态。只看文件，不编译、不联网。

用法：python3 tools/release_check.py [app|fw|docs …]      不写就全查
返回 1 = 有「拦住」的，这一版不能给别人用。每一项写了去哪改；办理办法见 docs/13-发布.md。
"""
import json, os, re, sys
from urllib.parse import urlsplit

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BLOCK, WARN = '拦住', '留意'
out = []      # (哪一块, 级别, 是什么, 去哪改)


def path(p): return os.path.join(ROOT, p)
def has(p): return os.path.exists(path(p))
def read(p):
    if not has(p): return ''
    with open(path(p), encoding='utf-8') as src:
        return src.read()
def add(area, level, what, fix): out.append((area, level, what, fix))


# ---------- P-256 公钥：是不是曲线上的点，是不是仓库里那几把测试用的 ----------
P = 2**256 - 2**224 + 2**192 + 2**96 - 1
B = 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B


def key_problem(hexs, tests):
    if not re.fullmatch(r'[0-9a-fA-F]{128}', hexs): return '不是 128 个十六进制字'
    if hexs.lower() in tests: return '是仓库里测试用的那把，私钥谁都看得到'
    x, y = int(hexs[:64], 16), int(hexs[64:], 16)
    return None if x < P and y < P and (y * y - (x**3 - 3 * x + B)) % P == 0 else '不是一把有效的公钥'


def test_keys():
    """样本里出现过的公钥全算测试用的。"""
    keys = set()
    for f in os.listdir(path('protocol/fixtures')):
        if f.endswith('.json'):
            t = read('protocol/fixtures/' + f).lower()
            keys |= set(re.findall(r'"(?:04)?([0-9a-f]{128})"', t))
    return keys


def valid_cloud(value):
    if not isinstance(value, str) or re.search(r'[\s\\?#]', value):
        return False
    try:
        u = urlsplit(value)
        return bool(u.scheme == 'https' and u.hostname and u.username is None
                    and u.port != 0 and not u.netloc.endswith(':'))
    except ValueError:
        return False


def check_app():
    a = 'App'
    for f in ('privacy', 'terms', 'collected', 'shared'):
        t = read(f'app/assets/legal/{f}.md')
        n = len(re.findall(r'【[^】]*】', t))
        if not t: add(a, BLOCK, f'少了法律文本 {f}.md', 'app/assets/legal/')
        elif n: add(a, BLOCK, f'{f}.md 还有 {n} 处【】没填', 'app/assets/legal/，公司和法务填')
    rel = 'app/release.json'
    try: cfg = json.loads(read(rel) or '{}')
    except ValueError as e: return add(a, BLOCK, f'{rel} 不是合法的 JSON：{e}', rel)
    if not cfg: add(a, BLOCK, '没有发布用的设置', rel)
    for k in ('PN_SIM', 'PN_DEV'):
        if cfg.get(k): add(a, BLOCK, f'发布设置里带着开发开关 {k}', rel)
    if not re.search(r'ICP备\d+号', cfg.get('PN_ICP', '')): add(a, BLOCK, 'App 备案号没填，国内商店不收', rel)
    if not cfg.get('PN_LLM'): add(a, BLOCK, '用了哪家大模型、登记号是多少没填，「关于」里要公示', rel)
    for k, what, ok in (('PN_MAIL', '客服邮箱', r'[^@\s]+@[^@\s]+\.\w+'), ('PN_TEL', '客服电话', r'[\d\- ]{7,}')):
        v = cfg.get(k, '')
        if not re.fullmatch(ok, v): add(a, BLOCK, f'{what}没填，「帮助与反馈」没地方发（生成式 AI 办法第十五条）', rel)
        elif not all(v in read(f'app/assets/legal/{f}.md') for f in ('privacy', 'terms')): add(a, BLOCK, f'{what}和隐私政策、用户协议里写的不一样', rel)
    cloud = cfg.get('PN_CLOUD', '')
    if not cloud:
        add(a, BLOCK, '没有云端地址，正式固件拒绝手机自行签发的绑定', rel)
    elif not valid_cloud(cloud):
        add(a, BLOCK, '云端地址须用 HTTPS，不能带账号、密码、查询串或片段', rel)
    if 'signingConfigs' not in read('app/android/app/build.gradle.kts') or not has('app/android/key.properties'):
        add(a, BLOCK, '安卓没有正式签名', 'app/android/key.properties（不进仓库）')
    plist = read('app/ios/Runner/Info.plist')
    if 'ITSAppUsesNonExemptEncryption' not in plist: add(a, BLOCK, '苹果的加密出口申报没填', 'app/ios/Runner/Info.plist')
    priv = read('app/ios/Runner/PrivacyInfo.xcprivacy')
    if not priv: add(a, BLOCK, '苹果的隐私清单没有', 'app/ios/Runner/PrivacyInfo.xcprivacy')
    elif cloud and re.search(r'NSPrivacyCollectedDataTypes</key>\s*<array/>', priv):
        add(a, BLOCK, '接了云端账号，隐私清单里却写着什么都不收集', 'app/ios/Runner/PrivacyInfo.xcprivacy')
    m = re.search(r'^version:\s*(\S+)', read('app/pubspec.yaml'), re.M)
    if not m or m[1].startswith('0.'): add(a, WARN, f'App 版本还是 {m[1] if m else "空的"}', 'app/pubspec.yaml')


def panel_gaps(source):
    # Only accept explicit numeric fields in the board profile. A test-app
    # timing, a comment, or an omitted C initializer is not configuration.
    body = re.sub(r'/\*.*?\*/|//[^\n]*', '', source, flags=re.S)
    body = body.partition('const panel_profile_t panel_dxq325101')[2]
    def value(field):
        m = re.search(r'\.' + field + r'\s*=\s*(0[xX][0-9a-fA-F]+|[0-9]+)[uUlL]*\s*,', body)
        return int(m[1], 16 if m[1].lower().startswith('0x') else 10) if m else 0

    gaps = []
    if not all(value(k) for k in ('hsa','hbp','hfp','vsa','vbp','vfp','hres','vres','refresh_dhz')):
        gaps.append('行场时序')
    if not re.search(r'\.link_fmt\s*=\s*PANEL_FMT_RGB(?:565|888)\b', body):
        gaps.append('像素格式')
    if value('lanes') != 2 or value('lane_mbps') != 850:
        gaps.append('双通道速率')
    if not re.search(r'\.nonburst_sync_pulses\s*=\s*true\b', body):
        gaps.append('非突发同步脉冲模式')
    if not re.search(r'\.init\s*=\s*\{\s*init\s*,\s*sizeof\(init\)', body):
        gaps.append('初始化表')
    if value('bright_bytes') != 2 or value('bright_max') != 1023 or value('cmd_bright') != 0x51:
        gaps.append('亮度参数')
    return gaps


def check_fw():
    a, rel = '背夹固件', 'firmware/p4/sdkconfig.release'
    cfg = dict(re.findall(r'^(CONFIG_\w+)=(.*)$', read(rel), re.M))
    panel = 'firmware/p4/components/plat_display/panel_dxq325101.c'
    gaps = panel_gaps(read(panel))
    if gaps:
        add(a, BLOCK, 'DXQ325101 缺失或不匹配的参数为' + '、'.join(gaps) + '，暂不允许发布', panel)
    if not has(rel): return add(a, BLOCK, '没有发布用的编译设置', rel)
    if cfg.get('CONFIG_PN_ALLOW_LOCAL_ISSUER') != 'n':
        add(a, BLOCK, '还认手机自己签发的绑定', f'{rel} 写 CONFIG_PN_ALLOW_LOCAL_ISSUER=n')
    tests = test_keys()
    for k, what, level in (('CONFIG_PN_CLOUD_PUB1', '云端签发的公钥', BLOCK), ('CONFIG_PN_CLOUD_PUB2', '云端的备用公钥', WARN), ('CONFIG_PN_OTA_PUB', '升级包的公钥', BLOCK)):
        v = cfg.get(k, '').strip('"')
        if not v: add(a, level, f'{what}没填', rel)
        elif (why := key_problem(v, tests)): add(a, BLOCK, f'{what}{why}', rel)
    for k, what in (('CONFIG_PN_SLEEP_LIGHT', '浅睡'), ('CONFIG_PN_SLEEP_DEEP', '深睡')):
        if cfg.get(k) != 'y': add(a, WARN, f'{what}没开，待机费电（上板验过再开）', rel)
    ver = read('firmware/VERSION').strip()
    if not ver or ver.startswith('0.'): add(a, WARN, f'固件版本还是 {ver or "空的"}', 'firmware/VERSION')


def check_docs():
    a = '验收'
    doc = 'docs/06-验收用例.md'
    text = read(doc)
    rows = re.findall(r'^\| [A-Z]+-\d+ .*$', text, re.M)
    expected = re.search(r'一共 (\d+) 条用例', text)
    seen = set()
    pending = {'V5': 0, 'V6': 0}
    bad = missing = 0
    for r in rows:
        c = [x.strip() for x in r.strip('| ').split('|')]
        if len(c) != 9 or not re.fullmatch(r'V[1-6]( V[1-6])*', c[6]):
            return add(a, BLOCK, '验收表格式有误', doc)
        seen.add(c[0].split()[0])
        results = set(c[8].split('；'))
        bad += '没过' in c[8]
        missing += not any(v+' 过' in results for v in c[6].split())
        for level in pending:
            pending[level] += level in c[6].split() and level+' 过' not in results
    if not rows or not expected or len(seen) != len(rows) or len(rows) != int(expected[1]):
        return add(a, BLOCK, '缺少验收表、用例数不符或编号重复', doc)
    if bad: add(a, BLOCK, f'{bad} 条用例没过', doc)
    if missing: add(a, BLOCK, f'{missing} 条用例没有任何指定层级的通过记录', doc)
    for level, label in [('V5', '真实服务'), ('V6', '实板')]:
        if pending[level]:
            add(a, BLOCK, f'{pending[level]} 条要{label}的用例还没过', f'docs/06 里「{level}」那些')


def main():
    want = [x for x in sys.argv[1:] if not x.startswith('-')] or ['app', 'fw', 'docs']
    if set(want) - {'app', 'fw', 'docs'} or any(x.startswith('-') for x in sys.argv[1:]):
        print('用法：python3 tools/release_check.py [app|fw|docs …]')
        return 2
    for k, f in (('app', check_app), ('fw', check_fw), ('docs', check_docs)):
        if k in want: f()
    for area in dict.fromkeys(x[0] for x in out):
        print(f'\n{area}')
        for _, level, what, fix in sorted((x for x in out if x[0] == area), key=lambda x: x[1] != BLOCK):
            print(f'  {"✗" if level == BLOCK else "·"} {level}　{what}\n          → {fix}')
    n = sum(x[1] == BLOCK for x in out)
    print(f'\n拦住 {n} 项，留意 {len(out) - n} 项。' + ('这一版只能自己用。' if n else '所选文件检查通过，仍需核对构建与验收证据。'))
    return 1 if n else 0


if __name__ == '__main__':
    sys.exit(main())
