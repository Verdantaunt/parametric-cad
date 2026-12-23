"""Writes src/IconData.cpp from draw.py. Run it after changing or adding an icon:

    pip install shapely
    python3 scripts/icons/build.py

The program itself needs neither Python nor shapely: the finished shapes are in the repository.
"""
import os
import re
import draw
import kit
from shapely.geometry.polygon import orient

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
header = open(os.path.join(root, 'src', 'Ui.h'), encoding='utf-8').read()
names = re.findall(r'\w+', re.sub(r'//.*', '', re.search(r'enum class Icon \{(.*?)\};', header, re.S).group(1)))
assert not set(names) ^ set(draw.I), f'not the same icons in Ui.h and draw.py: {set(names) ^ set(draw.I)}'
STEP = 100   # grid units are written as whole hundredths


def number(c):
    return -1 if c[0] == '@' else int(c, 16)


pts, rings, shapes, icons = [], [], [], []
for n in names:
    dark, light = kit.Ico('dark'), kit.Ico('light')
    draw.I[n](dark)
    draw.I[n](light)
    first = len(shapes)
    assert len(dark.items) == len(light.items), n
    for (g, a), (_, b) in zip(dark.items, light.items):
        r0 = len(rings)
        for p in (g.geoms if hasattr(g, 'geoms') else [g]):
            if p.geom_type != 'Polygon' or p.area < 0.01:
                continue
            p = orient(p.simplify(0.012))   # outside one way round, holes the other
            for r in [p.exterior, *p.interiors]:
                q = [(round(x * STEP), round(y * STEP)) for x, y in list(r.coords)[:-1]]
                rings.append(len(q))
                pts += q
        if len(rings) > r0:
            shapes.append((number(a), number(b), len(rings) - r0))
    icons.append(len(shapes) - first)


def rows(items, per):
    return ',\n'.join(','.join(items[i:i + per]) for i in range(0, len(items), per))


with open(os.path.join(root, 'src', 'IconData.cpp'), 'w', encoding='utf-8', newline='\n') as f:
    f.write('// Made by scripts/icons/build.py from scripts/icons/draw.py: change the drawing there, not here.\n#include "IconData.h"\n\nnamespace ui {\n')
    f.write('const int iconCount = %d;\n' % len(icons))
    f.write('const unsigned char iconShapes[] = {\n' + rows([str(i) for i in icons], 40) + '};\n')
    f.write('const IconShape iconShape[] = {\n' + rows(['{%d,%d,%d}' % s for s in shapes], 8) + '};\n')
    f.write('const unsigned short iconRings[] = {\n' + rows([str(r) for r in rings], 40) + '};\n')
    f.write('const short iconPoints[] = {\n' + rows(['%d,%d' % p for p in pts], 20) + '};\n}  // namespace ui\n')
assert max(icons) < 256
print(len(icons), 'icons,', len(shapes), 'shapes,', len(pts), 'points')
