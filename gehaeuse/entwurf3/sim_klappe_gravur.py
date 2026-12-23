import sys, numpy as np, trimesh
from shapely.geometry import Point, Polygon, box, LineString
from shapely.ops import unary_union
from shapely import affinity
from matplotlib.textpath import TextPath
from matplotlib.font_manager import FontProperties
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
png, stl = sys.argv[1], sys.argv[2]
BX, BY, KD, R, TIEF = 36.0, 39.2, 2.0, 3.0, 0.6     # Maße wie gehaeuse_v3.py (SIM-Klappe)
HOLES = [(6.5, 34.2), (31.0, 34.2)]; RH = 1.7       # Schrauben M3
FB = FontProperties(fname='/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf')
def text(s, h, x, y, align='c', fp=FB, sp=0.0):
    geoms, cur = [], 0.0
    for ch in s:
        if ch == ' ':
            cur += 3.2 + sp; continue
        tp = TextPath((0, 0), ch, size=10, prop=fp); g = None
        for poly in sorted([Polygon(p) for p in tp.to_polygons() if len(p) >= 3], key=lambda p: -p.area):
            poly = poly.buffer(0); g = poly if g is None else g.symmetric_difference(poly)
        adv = TextPath((0, 0), ch + '|', size=10, prop=fp).get_extents().x1 - TextPath((0, 0), '|', size=10, prop=fp).get_extents().width - 0.9
        if g is not None: geoms.append(affinity.translate(g, cur, 0))
        cur += adv + sp
    g = unary_union(geoms)
    k = h / TextPath((0, 0), 'H', size=10, prop=fp).get_extents().height
    g = affinity.scale(g, k, k, origin=(0, 0)); x0, y0, x1, y1 = g.bounds
    return affinity.translate(g, {'l': x - x0, 'r': x - x1, 'c': x - (x0 + x1) / 2}[align], y)
shape = box(R, R, BX - R, BY - R).buffer(R, resolution=32).difference(unary_union([Point(*h).buffer(RH, resolution=32) for h in HOLES]))
E_ = []
# SIM-Karten-Symbol: Umriss mit schräger Ecke, darin die Kontaktfläche
cw, ch_, c0x, c0y, cut = 11.0, 15.0, 4.0, 11.5, 3.6
card = Polygon([(c0x, c0y), (c0x + cw, c0y), (c0x + cw, c0y + ch_ - cut), (c0x + cw - cut, c0y + ch_), (c0x, c0y + ch_)]).buffer(0.8, join_style=1).buffer(-0.8)
E_.append(card.difference(card.buffer(-1.0)))
chip = box(c0x + 2.7, c0y + 2.6, c0x + cw - 2.7, c0y + 9.4)
grid = unary_union([LineString([(c0x + cw/2, c0y + 2.6), (c0x + cw/2, c0y + 9.4)]).buffer(0.35), LineString([(c0x + 2.7, c0y + 6.0), (c0x + cw - 2.7, c0y + 6.0)]).buffer(0.35)])
E_.append(chip.difference(grid))
E_.append(text('SIM', 5.6, 17.6, 16.2, 'l', sp=0.5))
E_.append(LineString([(4.0, 8.6), (BX - 4.0, 8.6)]).buffer(0.4, cap_style=2))
E_.append(text('CAN-LINK', 2.9, BX / 2, 3.6, 'c', sp=1.1))
eng = unary_union(E_).intersection(shape.buffer(-1.0))
print('Gravur-Ausdehnung', [round(v, 1) for v in eng.bounds])
fig, ax = plt.subplots(figsize=(5, 5.4))
def fill(g, col, hole):
    for p in sorted(getattr(g, 'geoms', [g]), key=lambda p: -Polygon(p.exterior).area):
        x, y = p.exterior.xy; ax.fill(x, y, color=col, lw=0)
        for i in p.interiors:
            x, y = i.xy; ax.fill(x, y, color=hole, lw=0)
fill(shape, '#7f8c99', 'white'); fill(eng, '#2c3238', '#7f8c99')
for h in HOLES:
    ax.add_patch(plt.Circle(h, 2.9, fill=False, ls=':', color='k', lw=0.8))
ax.annotate('Vorderseite der Box', (BX/2, -3), ha='center', fontsize=9)
ax.set_xlim(-2, BX + 2); ax.set_ylim(-5, BY + 2)
ax.set_aspect('equal'); ax.axis('off'); ax.set_title('SIM-Klappe von oben – dunkel = 0,6 mm graviert,\ngepunktet = Schraubenkopf')
fig.savefig(png, dpi=110, bbox_inches='tight')
full = trimesh.creation.extrude_polygon(shape, KD); cuts = []
for p in getattr(eng, 'geoms', [eng]):
    p = p.simplify(0.01).buffer(0)
    for q in getattr(p, 'geoms', [p]):
        if q.area < 0.02: continue
        m = trimesh.creation.extrude_polygon(q, TIEF + 1.0); m.apply_translation([0, 0, KD - TIEF])
        if not m.is_volume: m.fix_normals()
        if not m.is_volume: print('übersprungen', q.area); continue
        cuts.append(m)
mesh = trimesh.boolean.difference([full, trimesh.boolean.union(cuts, engine='manifold')], engine='manifold')
print('Volumen', round(mesh.volume), 'Soll', round(full.volume - eng.area * TIEF), 'wasserdicht', mesh.is_watertight, 'Körper', len(mesh.split()), 'Maße', mesh.extents)
mesh.export(stl)
