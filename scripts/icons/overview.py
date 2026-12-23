"""Writes an HTML page with every icon, big and small, to look over a change: python3 overview.py out.html [light]"""
import sys
import draw, kit
st = 'light' if 'light' in sys.argv else 'dark'
bg, ink = ('3c4652', 'eef0f2') if st == 'dark' else ('f1f2f4', '2c333b')
h = f'<body style="margin:0;background:#{bg};color:#{ink};font:12px sans-serif;width:1350px"><div style="display:flex;flex-wrap:wrap">'
for n, f in draw.I.items():
    i = kit.Ico(st); f(i)
    h += f'<div style="width:96px;height:94px;text-align:center">{i.svg(52, ink=ink)}{i.svg(20, ink=ink)}<br>{n}</div>'
open(sys.argv[1], 'w').write(h)
