#!/usr/bin/env python3
"""从 Noto Sans CJK SC 裁出固件用的字体（方案见 调研 07 §5.4）。

  reg.otf   常规体：国标一二级 6763 字 + 国标符号 + 拉丁字母 + 人名里常见的国标外用字
  bold.otf  粗体：  国标一级 3755 字 + 拉丁字母和标点。二级字由程序退到常规体
  num.otf   细体：  只有数字和几个符号，给时间、计时、金额用
  icon.ttf  图标，由 gen_icons.py 生成
  ../src/pn_adv.h  每个字多宽。程序排版只查它，不去解字形（为什么见 src/pn_font.c）

用法：
  tools/gen_fonts.py                  生成上面三个到 fonts/
  tools/gen_fonts.py --gbk <输出.otf>  另外生成录音盘上的生僻字后备（GBK 全集，约 4.8 MB），不进仓库

原字体要先装在 ~/Library/Fonts 或用 NOTO_DIR 指过去。授权是 SIL OFL 1.1，全文在 fonts/OFL.txt。
"""
import os
import sys

from fontTools import subset
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.environ.get('NOTO_DIR', os.path.expanduser('~/Library/Fonts'))


def table(enc, his, los):
    out = set()
    for hi in his:
        for lo in los:
            try:
                out.add(bytes([hi, lo]).decode(enc))
            except UnicodeDecodeError:
                pass
    return out


GB_LO = range(0xA1, 0xFF)
LATIN = {chr(c) for c in list(range(0x20, 0x7F)) + list(range(0xA0, 0x100))}
PUNCT = set('·…—–‘’“”、。〈〉《》「」『』【】〔〕（）！，．：；？～￥°℃％‰×÷±−←↑→↓↔⇄▶›‹•✓√⋯〓①②③④⑤⑥⑦⑧⑨⑩')
SYM = table('gb2312', range(0xA1, 0xAA), GB_LO)
L1 = table('gb2312', range(0xB0, 0xD8), GB_LO)
L2 = table('gb2312', range(0xD8, 0xF8), GB_LO)
# 国标里没有、但人名和地名里常碰到的字。凭常识挑的，不是统计出来的；放不下时先砍这里
NAMES = set('喆堃珺玥祎昇淏翀旸晞暐炘烜焱燚犇珝琀琎琤瑀瑄瑨璟璠甯矞祐禛竑翯翙芃荺莀袆谞赟辀铖锜锳镕镠雩霈頔颋飏骉骎鱻龑濛沄涢湉溍潆澂炆煊燊爔'
            '嫄婍婳媖媞嬅妘妧姮姞寀寗崚嵂嶒崟帡彧惇慜扆昉晅曈朤栐梽棪橦洺浛珅玢琇琨琰琳瑆璇璈璘瓛畯皞睍砚祊禤稑笪筱紘絜綝翚翾芈芮茜荍菂萱蒨蓥薇藴蘭'
            '曌昶旼晙晳暻曦枫柷桉桤桯梣棻楒榅槃槊樨橒檑櫆欻沅沨沺泂泠泯洢洣浟浡浥涴淯渌渟溁溦漼潇潞潽澴濠瀛灵烔烺焜煐煒熇燏燨爚牁犨狁玎玏玕玙玚玜玠玥玭玹珂珃珈珉珣珧珪珮珽琄琅琊琚琛琟琡琪琬琭琯琮琲琼瑅瑗瑛瑜瑝瑞瑢瑧瑱瑾璁璂璆璇璋璐璕璜璞璥璧璨璩璪璱璿')


def narrow_dot(f, width=340, k=0.72):
    """思源黑体的「·」占一整格、点也大，「18:20 · 出发」中间会空出一大块。照原型收窄、缩小"""
    name, gs, cff = f.getBestCmap()[0xB7], f.getGlyphSet(), f['CFF '].cff
    box = BoundsPen(gs)
    gs[name].draw(box)
    cx, cy = (box.bounds[0] + box.bounds[2]) / 2, (box.bounds[1] + box.bounds[3]) / 2
    pen = T2CharStringPen(width, gs)
    gs[name].draw(TransformPen(pen, (k, 0, 0, k, width / 2 - k * cx, cy - k * cy)))
    cs = cff.topDictIndex[0].CharStrings
    cs[name] = pen.getCharString(cs[name].private, cff.GlobalSubrs)
    f['hmtx'][name] = (width, round(width / 2 - k * (cx - box.bounds[0])))


def make(weight, chars, out):
    f = TTFont(os.path.join(SRC, 'NotoSansCJKsc-%s.otf' % weight))
    o = subset.Options()
    o.layout_features = []                 # 没有连字和异体切换，FreeType 那条路也用不上
    o.hinting = False
    o.notdef_outline = True
    o.name_IDs = [0, 1, 2, 7, 13, 14]      # 版权、商标、授权说明必须留在字体里
    o.drop_tables += ['vhea', 'vmtx', 'VORG', 'BASE', 'DSIG']
    f.recalcTimestamp = False
    s = subset.Subsetter(o)
    s.populate(unicodes=[ord(c) for c in chars])
    s.subset(f)
    if '·' in chars:
        narrow_dot(f)
    f.save(out)
    got = set(f.getBestCmap())
    lack = sorted(c for c in chars if ord(c) not in got)
    print('%-9s %5d 字 %8d 字节（%.2f MiB）%s' % (os.path.basename(out), len(got), os.path.getsize(out), os.path.getsize(out) / 1048576,
                                              '  原字体里没有：' + ' '.join('U+%04X' % ord(c) for c in lack) if lack else ''))


def advances(d):
    """汉字、假名、全角符号一律一个字宽，不用记；别的全部记下来，常规、粗、细数字各一列。
    哪一套里没有这个字，记的就是它会退到的那一套的宽度"""
    adv = []
    for n in ('reg.otf', 'bold.otf', 'num.otf'):
        f = TTFont(os.path.join(d, n))
        adv.append({c: f['hmtx'][g][0] for c, g in f.getBestCmap().items()})
    reg = adv[0]
    assert all(set(a) <= set(reg) for a in adv)
    keep = [c for c in sorted(reg) if not 0x3000 <= c < 0xA000 or any(a.get(c, 1000) != 1000 for a in adv)]
    rows = ['{ 0x%04X, %4d, %4d, %4d },' % (c, reg[c], adv[1].get(c, reg[c]), adv[2].get(c, reg[c])) for c in keep]
    with open(os.path.join(UI, 'src', 'pn_adv.h'), 'w', encoding='utf-8') as o:
        o.write('/* tools/gen_fonts.py 生成，别手改。码位、常规、粗、细数字；宽度是一个字宽的千分之几。按码位排好。\n'
                ' * 0x3000–0x9FFF 里不在表上的都是 1000 */\n#pragma once\n#include <stdint.h>\n\nstatic const uint16_t PN_ADV[][4] = {\n')
        for i in range(0, len(rows), 4):
            o.write('    ' + ' '.join(rows[i:i + 4]) + '\n')
        o.write('};\n')
    print('pn_adv.h  %5d 个不是一个字宽的' % len(rows))


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--gbk':
        gbk = table('gbk', range(0x81, 0xFF), [c for c in range(0x40, 0xFF) if c != 0x7F])
        make('Regular', gbk | LATIN | PUNCT, sys.argv[2])
        return
    d = os.path.join(UI, 'fonts')
    make('Regular', LATIN | PUNCT | SYM | L1 | L2 | NAMES, os.path.join(d, 'reg.otf'))
    make('Bold', LATIN | PUNCT | L1, os.path.join(d, 'bold.otf'))
    make('Light', set('0123456789:.,-–+%/¥￥ '), os.path.join(d, 'num.otf'))
    advances(d)
    print('合计 %.2f MiB（资源分区 3 MiB）' % (sum(os.path.getsize(os.path.join(d, n)) for n in ('reg.otf', 'bold.otf', 'num.otf', 'icon.ttf')) / 1048576))


main()
