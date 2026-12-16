#!/usr/bin/env python3
"""把 icons/*.svg 合成一个图标字体 fonts/icon.ttf。

编号跟着 pn_model.h 的 pn_icon_t 走：图标 n 的码位 = U+E000 + n；带 .fill 的实心版 = U+E100 + n。
枚举里有、icons/ 里没有的会直接报错，所以加了枚举就必须补图。

用法：tools/gen_icons.py            只要 fontTools 和 shapely，都是本机已有的
"""
import math
import os
import re
import sys
import xml.etree.ElementTree as ET

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.basePen import BasePen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path
from shapely.geometry import LineString, MultiPolygon, Point, Polygon
from shapely.geometry.polygon import orient
from shapely.ops import unary_union

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODEL = os.path.join(UI, '..', 'core', 'include', 'pn_model.h')
K = 100                  # SVG 的 24 格 → 字体的 2400 单位
TOL = 0.006              # 折线近似允许的误差（格）。最大的图标 96 像素，合 0.02 像素
SVG = '{http://www.w3.org/2000/svg}'


class Flat(BasePen):
    """把路径压成折线"""
    def __init__(self):
        super().__init__(None)
        self.subs = []

    def _moveTo(self, p): self.subs.append(([p], False))
    def _lineTo(self, p): self.subs[-1][0].append(p)

    def _curveToOne(self, a, b, c):
        p = self._getCurrentPoint()
        n = max(4, int(math.sqrt(math.dist(p, a) + math.dist(a, b) + math.dist(b, c)) * 8))
        for i in range(1, n + 1):
            t = i / n
            u = 1 - t
            self.subs[-1][0].append(tuple(u**3 * p[k] + 3 * u*u*t * a[k] + 3 * u*t*t * b[k] + t**3 * c[k] for k in (0, 1)))

    def _closePath(self):
        pts, _ = self.subs[-1]
        self.subs[-1] = (pts, True)


def shape_subs(e):
    """一个 SVG 元素 → [(点列, 是否闭合)]"""
    g = lambda k, d=0.0: float(e.get(k, d))
    tag = e.tag.replace(SVG, '')
    if tag == 'path':
        pen = Flat()
        parse_path(e.get('d'), pen)
        return pen.subs
    if tag == 'circle':
        return [(list(Point(g('cx'), g('cy')).buffer(g('r'), 48).exterior.coords)[:-1], True)]
    if tag == 'rect':
        x, y, w, h, r = g('x'), g('y'), g('width'), g('height'), g('rx')
        box = Polygon([(x + r, y + r), (x + w - r, y + r), (x + w - r, y + h - r), (x + r, y + h - r)])
        return [(list((box.buffer(r, 24) if r else box).exterior.coords)[:-1], True)]
    sys.exit('没写这种元素：' + tag)


def walk(e, st):
    st = dict(st, **{k: e.get(k) for k in ('fill', 'stroke', 'stroke-width', 'fill-rule') if e.get(k)})
    if e.tag.replace(SVG, '') in ('svg', 'g'):
        return [s for c in e for s in walk(c, st)]
    out, subs = [], shape_subs(e)
    if st['fill'] != 'none':
        area = Polygon()
        for pts, _ in subs:
            if len(pts) < 3:
                continue
            p = Polygon(pts).buffer(0)
            area = area.symmetric_difference(p) if st['fill-rule'] == 'evenodd' else area.union(p)
        out.append(area)
    if st['stroke'] != 'none':
        w = float(st['stroke-width']) / 2
        for pts, closed in subs:
            line = pts + [pts[0]] if closed else pts
            if all(math.dist(p, pts[0]) < 0.05 for p in line):
                out.append(Point(pts[0]).buffer(w, 24))       # 「h.01」那种：就是一个圆点
            else:
                out.append(LineString(line).buffer(w, 24, cap_style=1, join_style=1))
    return out


def glyph(path):
    root = ET.parse(path).getroot()
    area = unary_union(walk(root, {'fill': '#000', 'stroke': 'none', 'stroke-width': '1', 'fill-rule': 'nonzero'}))
    area = area.simplify(TOL)
    pen = TTGlyphPen(None)
    for poly in (area.geoms if isinstance(area, MultiPolygon) else [area]):
        poly = orient(poly, 1.0)       # y 轴翻过来以后正好外圈顺时针、内圈逆时针，TrueType 的规矩
        for ring in [poly.exterior, *poly.interiors]:
            pts = [(round(x * K), round((24 - y) * K)) for x, y in ring.coords[:-1]]
            pen.moveTo(pts[0])
            for p in pts[1:]:
                pen.lineTo(p)
            pen.closePath()
    return pen.glyph()


def main():
    src = open(MODEL, encoding='utf-8').read()
    body = re.search(r'PN_IC_NONE = 0,(.*?)PN_IC_COUNT', src, re.S).group(1)
    names = [n.lower() for n in re.findall(r'PN_IC_(\w+)', body)]
    files = set(os.listdir(os.path.join(UI, 'icons')))
    miss = [n for n in names if n + '.svg' not in files]
    extra = [f for f in files if f.endswith('.svg') and f.split('.')[0] not in names]
    if miss or extra:
        sys.exit('缺图：%s  多余：%s' % (miss, extra))
    order, cmap, glyphs = ['.notdef'], {}, {'.notdef': TTGlyphPen(None).glyph()}
    for i, n in enumerate(names, 1):
        for suffix, base in (('', 0xE000), ('.fill', 0xE100)):
            if n + suffix + '.svg' not in files:
                continue
            g = n + suffix
            order.append(g)
            cmap[base + i] = g
            glyphs[g] = glyph(os.path.join(UI, 'icons', g + '.svg'))
    fb = FontBuilder(24 * K, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap(cmap)
    fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics({g: (24 * K if g != '.notdef' else 0, getattr(glyphs[g], 'xMin', 0) or 0) for g in order})
    fb.setupHorizontalHeader(ascent=24 * K, descent=0)
    fb.setupNameTable({'familyName': 'PISEN Next Icons', 'styleName': 'Regular'})
    fb.setupOS2(sTypoAscender=24 * K, usWinAscent=24 * K)
    fb.setupPost(keepGlyphNames=False)
    out = os.path.join(UI, 'fonts', 'icon.ttf')
    fb.save(out)
    print('%d 个图标（含 %d 个实心版）→ %s，%d 字节' % (len(order) - 1, sum(g.endswith('.fill') for g in order), out, os.path.getsize(out)))


main()
