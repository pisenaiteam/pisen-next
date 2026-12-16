#!/usr/bin/env python3
"""把原型截图和我们的截图并排拼成一张，方便用眼睛对。
用法：tools/side.py 原型.png 我们.png 输出.png      原型 480×600 或 768×960 都行，按宽度对齐、顶边对齐
"""
import sys
from PIL import Image

a, b = (Image.open(p).convert('RGB') for p in sys.argv[1:3])
a = a.resize((b.width, round(a.height * b.width / a.width)), Image.LANCZOS)
o = Image.new('RGB', (a.width + b.width + 24, max(a.height, b.height)), (90, 90, 90))
o.paste(a, (0, 0))
o.paste(b, (a.width + 24, 0))
o.save(sys.argv[3])
