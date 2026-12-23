import sys, numpy as np, trimesh
from shapely.geometry import Point, box
from shapely.ops import unary_union
src, out = sys.argv[1], sys.argv[2]
m = trimesh.load(src)
print('Unterteil bounds', m.bounds)
sec = m.section(plane_origin=[0,0,0.5], plane_normal=[0,0,1]).to_2D()[0]
print('Schnitt z=0.5 Ausdehnung', sec.bounds, 'Fläche', sec.area)
AL, AB, R, T = 134.54, 72.8, 4.0, 2.0
OFF, RE, RH = 2.0, 6.5, 2.75
plate = box(R, R, AL-R, AB-R).buffer(R, resolution=32)
ears, holes = [], []
for cx, sx in ((0,-1),(AL,1)):
    for cy, sy in ((0,-1),(AB,1)):
        c = Point(cx+sx*OFF, cy+sy*OFF)
        inner = Point(cx-sx*R, cy-sy*R)   # Mittelpunkt der Eckrundung der Platte
        # Öse = Kreis, der ab seiner breitesten Stelle gerade (parallel) in die Platte läuft
        ears.append(unary_union([c.buffer(RE, resolution=32), inner.buffer(RE, resolution=32)]).convex_hull); holes.append(c.buffer(RH, resolution=32))
shape = unary_union([plate]+ears).difference(unary_union(holes))
mesh = trimesh.creation.extrude_polygon(shape, T)
print('wasserdicht', mesh.is_watertight, 'Körper', len(mesh.split()), 'Maße', mesh.extents, 'Volumen', mesh.volume)
mesh.export(out)
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
fig, ax = plt.subplots(figsize=(8,5))
x,y = shape.exterior.xy; ax.fill(x,y,color='#8899aa')
for i in shape.interiors:
    x,y = i.xy; ax.fill(x,y,color='white')
x,y = plate.exterior.xy; ax.plot(x,y,'k--',lw=0.8)
ax.set_aspect('equal'); ax.set_title('Bodenplatte 2 mm, gestrichelt = Umriss der Box'); fig.savefig(out.replace('.stl','.png'), dpi=90)
