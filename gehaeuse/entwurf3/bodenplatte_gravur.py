import sys, os, numpy as np
NAME = os.environ.get('NAME', 'CAN-LINK')
from shapely.geometry import Point, Polygon, box, LineString
from shapely.ops import unary_union
from shapely import affinity
from matplotlib.textpath import TextPath
from matplotlib.font_manager import FontProperties
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
out = sys.argv[1]; STL = len(sys.argv) > 2
AL, AB, R, T = 134.54, 72.8, 4.0, 2.0
OFF, RE, RH = 2.0, 6.5, 2.75
TIEF = 0.6
# Lage der Buchsen im Gehäuse (von oben gesehen), aus gehaeuse_v3.py
X_USB, X_TTL, Y_CAN, X_KABEL = 12.0 + 51.05, 12.0 + 60.96, 62.0, 38.0
mx = lambda x: AL - x          # Platte wird von unten betrachtet -> x gespiegelt
FB = FontProperties(fname='/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf')
def text(s, h, x, y, align='c', fp=FB, sp=0.0):
    geoms, cur = [], 0.0
    for ch in s:
        if ch == ' ':
            cur += 3.2 + sp; continue
        tp = TextPath((0, 0), ch, size=10, prop=fp)
        g = None
        for poly in sorted([Polygon(p) for p in tp.to_polygons() if len(p) >= 3], key=lambda p: -p.area):
            poly = poly.buffer(0); g = poly if g is None else g.symmetric_difference(poly)
        adv = TextPath((0, 0), ch + '|', size=10, prop=fp).get_extents().x1 - TextPath((0, 0), '|', size=10, prop=fp).get_extents().width - 0.9
        if g is not None: geoms.append(affinity.translate(g, cur, 0))
        cur += adv + sp
    g = unary_union(geoms)
    capH = TextPath((0, 0), 'H', size=10, prop=fp).get_extents().height
    k = h / capH
    g = affinity.scale(g, k, k, origin=(0, 0))
    x0, y0, x1, y1 = g.bounds
    dx = {'l': x - x0, 'r': x - x1, 'c': x - (x0 + x1) / 2}[align]
    return affinity.translate(g, dx, y - 0)
def tri(x, y, d, s=2.2):      # Pfeil, Spitze bei (x, y), zeigt in Richtung d
    dx, dy = d
    return Polygon([(x, y), (x - dx*s - dy*s*0.8, y - dy*s - dx*s*0.8), (x - dx*s + dy*s*0.8, y - dy*s + dx*s*0.8)])
plate = box(R, R, AL - R, AB - R).buffer(R, resolution=32)
ears, holes = [], []
for cx, sx in ((0, -1), (AL, 1)):
    for cy, sy in ((0, -1), (AB, 1)):
        c = Point(cx + sx*OFF, cy + sy*OFF); inner = Point(cx - sx*R, cy - sy*R)
        ears.append(unary_union([c.buffer(RE, resolution=32), inner.buffer(RE, resolution=32)]).convex_hull); holes.append(c.buffer(RH, resolution=32))
shape = unary_union([plate] + ears).difference(unary_union(holes))
E_ = []
# Buchsen vorne (Kante y = 0)
E_ += [tri(mx(X_USB), 1.2, (0, -1)), tri(mx(X_TTL), 1.2, (0, -1))]
E_ += [text('USB', 4.5, mx(X_USB) - 2.2, 5.0, 'l'), text('TTL', 4.5, mx(X_TTL) + 2.2, 5.0, 'r')]
# Buchse des USB-Sticks (rechte Wand = von unten gesehen links)
E_ += [tri(1.2, Y_CAN, (-1, 0)), text('CAN', 4.5, 5.0, Y_CAN - 2.25, 'l')]
# Kabel zum Auto (Rückwand)
E_ += [tri(mx(X_KABEL), AB - 1.2, (0, 1)), text('AUTO', 4.5, mx(X_KABEL), AB - 9.5, 'c')]
# Logo in der Mitte
cxm, cym = AL / 2, AB / 2
sup = text(NAME, 11.0, cxm + 11, cym - 1.0, 'c', sp=1.2)
sx0, _, sx1, _ = sup.bounds
if os.environ.get('LINK', '1') == '1':
    lnk = text('LINK', 5.0, cxm + 11, cym - 10.5, 'c', sp=7.3)
    E_ += [sup, lnk]
    kx0, _, kx1, _ = lnk.bounds
    E_ += [LineString([(sx0, cym - 8.0), (kx0 - 4, cym - 8.0)]).buffer(0.5, cap_style=2), LineString([(kx1 + 4, cym - 8.0), (sx1, cym - 8.0)]).buffer(0.5, cap_style=2)]
    YS = cym - 16.5
else:
    E_ += [sup, LineString([(sx0, cym - 5.5), (sx1, cym - 5.5)]).buffer(0.5, cap_style=2)]
    YS = cym - 11.5
# Funkwellen-Symbol links vom Namen
ox, oy = sx0 - 15, cym - (5.0 if os.environ.get('LINK', '1') == '1' else 3.5)
wedge = Polygon([(ox, oy), (ox - 30, oy + 30), (ox + 30, oy + 30)])
for r in (5.5, 9.5, 13.5):
    E_.append(Point(ox, oy).buffer(r + 1.0, resolution=48).difference(Point(ox, oy).buffer(r - 1.0, resolution=48)).intersection(wedge))
E_.append(Point(ox, oy).buffer(2.2, resolution=32))
E_.append(text('LTE · GPS · CAN-BUS', 2.6, cxm + 11, YS, 'c', sp=0.5))
eng = unary_union(E_).intersection(plate.buffer(-0.8))
fig, ax = plt.subplots(figsize=(11, 6.6))
def fill(g, col):
    for p in getattr(g, 'geoms', [g]):
        x, y = p.exterior.xy; ax.fill(x, y, color=col, lw=0)
        for i in p.interiors:
            x, y = i.xy; ax.fill(x, y, color='#7f8c99' if col != '#7f8c99' else 'white', lw=0)
fill(shape, '#7f8c99'); fill(eng, '#2c3238')
for h in holes:
    x, y = h.exterior.xy; ax.fill(x, y, color='white')
ax.annotate('Vorderseite der Box (Buchsen USB/TTL)', (AL/2, -11), ha='center', fontsize=9)
ax.annotate('Rückseite (Kabel zum Auto)', (AL/2, AB + 9), ha='center', fontsize=9)
ax.set_aspect('equal'); ax.axis('off'); ax.set_title(os.environ.get('TITEL', 'Bodenplatte von unten gesehen – dunkel = 0,6 mm tief graviert'))
fig.savefig(out, dpi=110, bbox_inches='tight')
if STL:
    import trimesh
    full = trimesh.creation.extrude_polygon(shape, T)
    cuts = []
    for p in getattr(eng, 'geoms', [eng]):
        p = p.simplify(0.01).buffer(0)
        for q in getattr(p, 'geoms', [p]):
            if q.area < 0.02: continue
            m = trimesh.creation.extrude_polygon(q, TIEF + 1.0); m.apply_translation([0, 0, T - TIEF])
            if not m.is_volume: m.fix_normals()
            if not m.is_volume: print('übersprungen', q.area, q.bounds); continue
            cuts.append(m)
    mesh = trimesh.boolean.difference([full, trimesh.boolean.union(cuts, engine='manifold')], engine='manifold')
    print('Gravurteile', len(cuts), 'Volumen voll', round(full.volume), 'graviert', round(mesh.volume), 'Soll', round(full.volume - eng.area*TIEF))
    print('wasserdicht', mesh.is_watertight, 'Körper', len(mesh.split()), 'Maße', mesh.extents)
    mesh.export(sys.argv[2])
