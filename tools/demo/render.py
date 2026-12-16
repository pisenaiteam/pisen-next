"""Produce one offline HTML from captured simulator frames."""
import base64
import json
from pathlib import Path
import sys

source = Path(sys.argv[1])
template = Path(__file__).with_name('replay.html').read_text()
names = 'home agenda actions done records meet rec marked minutes call ended'.split()
frames = {}
for name in names:
    data = (source/(name+'.png')).read_bytes()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise ValueError(name)
    frames[name] = 'data:image/png;base64,'+base64.b64encode(data).decode()
Path(sys.argv[2]).write_text(template.replace('__SHOTS__',json.dumps(frames)))
