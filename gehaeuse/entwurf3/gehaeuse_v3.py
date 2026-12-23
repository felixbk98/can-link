# Gehäuse Škoda-Telematik, Entwurf 3. Maße in mm.
# x = Länge, y = Tiefe (vorne = USB-Seite des LTE-Moduls), z = Höhe.
import os, sys, json, pickle
import numpy as np, trimesh
from shapely.geometry import Polygon

OUT = sys.argv[1]
os.makedirs(OUT, exist_ok=True)
U = lambda parts: trimesh.boolean.union(parts, engine='manifold')
Dm = lambda parts: trimesh.boolean.difference(parts, engine='manifold')
I = lambda parts: trimesh.boolean.intersection(parts, engine='manifold')

def box(x0, x1, y0, y1, z0, z1):
    m = trimesh.creation.box((x1-x0, y1-y0, z1-z0)); m.apply_translation(((x0+x1)/2, (y0+y1)/2, (z0+z1)/2)); return m

def cyl(r, x, y, z0, z1, axis='z'):
    c = trimesh.creation.cylinder(radius=r, height=z1-z0, sections=48)
    if axis == 'x': c.apply_transform(trimesh.transformations.rotation_matrix(np.pi/2, (0, 1, 0))); c.apply_translation(((z0+z1)/2, x, y))
    elif axis == 'y': c.apply_transform(trimesh.transformations.rotation_matrix(np.pi/2, (1, 0, 0))); c.apply_translation((x, (z0+z1)/2, y))
    else: c.apply_translation((x, y, (z0+z1)/2))
    return c

def rbox(x0, x1, y0, y1, z0, z1, r):
    parts = [box(x0+r, x1-r, y0, y1, z0, z1), box(x0, x1, y0+r, y1-r, z0, z1)]
    parts += [cyl(r, cx, cy, z0, z1) for cx in (x0+r, x1-r) for cy in (y0+r, y1-r)]
    return U(parts)

def prism(pts, a0, a1, along):
    # Profil pts extrudiert: along='x' -> pts sind (y,z); along='y' -> pts sind (x,z)
    m = trimesh.creation.extrude_polygon(Polygon(pts), a1 - a0)
    T = np.eye(4)
    if along == 'x': T[:3, :3] = [[0, 0, 1], [1, 0, 0], [0, 1, 0]]; T[0, 3] = a0
    else: T[:3, :3] = [[1, 0, 0], [0, 0, 1], [0, 1, 0]]; T[1, 3] = a0
    m.apply_transform(T)
    if m.volume < 0: m.invert()
    return m

# ---------------- Grundmaße ----------------
W, B, R = 2.4, 2.4, 4.0            # Wand, Boden, Eckradius
LID = 3.2                          # Deckelplatte
# LTE-Modul LilyGO T-SIM7600E (Herstellerzeichnung, nachgemessen)
L_L, L_B, L_D = 110.54, 32.89, 1.6
L_UNTEN = 32.0                     # Luft unter der Platine: Stecker 27 mm + 5 mm für die Kabelbiegung
L_KOPF = 10.5                      # Luft über der Platine (höchstes Bauteil 5,6; GPS-Antenne 6,9 unter dem Deckel)
SPIEL = 0.3
G_VORN = 2.3                       # Abstand Platinenkante – Innenwand (blauer Schrumpfschlauch steht ~2 mm über)
USB_U = (51.05, 60.96)             # Buchsenmitten "USB", "TTL" ab Antennen-Ende
USB_BREIT, USB_HOCH, USB_MITTE_Z = 8.95, 3.16, 1.58
# USB-Stick MKS CANable 2.0
C_L, C_B = 45.0, 16.2
C_KLEMME_H, C_GES = 10.3, 73.2     # gemessen
# Antennen (gemessen)
GPS_S, GPS_H = 25.1, 6.9
ANT_L, ANT_B = 110.2, 19.9
# Transceiver mit Stecker (gemessen)
T_L, T_B, T_H = 39.5, 16.1, 14.5

lx0 = W + 9.6
ly0 = W + G_VORN
IL = 9.6 + L_L + 9.6
IB = 68.0
IH = L_UNTEN + L_D + L_KOPF
AL, AB = IL + 2*W, IB + 2*W
TOP = B + IH                       # Oberkante Unterteil = Unterseite Deckelplatte
yb = W + IB                        # Innenfläche Rückwand
xr = W + IL                        # Innenfläche rechte Wand
lz0 = B + L_UNTEN                  # Unterseite LTE-Platine
ltop = lz0 + L_D
P = lambda u, v: (lx0 + u, ly0 + v)
zs = ltop + USB_MITTE_Z            # Buchsenmitte LTE
# USB-Stick: hinten rechts, auf gleicher Höhe wie das LTE-Modul, Buchse an der rechten Wand
cx1 = xr - 0.2; cx0 = cx1 - C_L
cy1 = yb - SPIEL; cy0 = cy1 - C_B
cz0 = lz0 - 3.0; ctop = cz0 + 1.6
zcs = ctop + USB_MITTE_Z
cyc = (cy0 + cy1) / 2
crimp_end = cx1 - C_GES
kx = 38.0                          # Kabelschlitz in der Rückwand
SCHLITZ_B, SCHLITZ_T, KABEL_LOCH = 5.0, 12.0, 4.6

# ---------------- Unterteil ----------------
base = Dm([rbox(0, AL, 0, AB, 0, TOP, R), rbox(W, xr, W, yb, B, TOP + 5, R - W)])
adds, cuts = [], []

# (1) Einbuchtung vorne: Wand springt nach innen, damit die LTE-Buchsen außen bündig sitzen
xd0, xd1 = lx0 + 22, lx0 + 82
zd0 = zs - 8.0
PL0, PL1 = ly0 - 1.2, ly0 - 0.2    # Platte 1,0 mm, 0,2 mm vor der Platinenkante
cuts.append(box(xd0, xd1, -1, PL0, zd0, TOP + 1))
adds.append(box(xd0 - 1.6, xd1 + 1.6, W - 0.01, PL1, zd0 - 1.6, TOP))              # Platte + Seiten + Boden (massiv, Öffnung wird ausgeschnitten)
adds.append(prism([(W - 0.01, zd0 - 1.6 - (PL1 - W)), (PL1, zd0 - 1.6), (W - 0.01, zd0 - 1.6)], xd0 - 1.6, xd1 + 1.6, 'x'))  # 45°-Schräge darunter
xs0, xs1 = lx0 + USB_U[0] - USB_BREIT/2 - 0.8, lx0 + USB_U[1] + USB_BREIT/2 + 0.8
slot_lte = box(xs0, xs1, PL0 - 1, PL1 + 1, ltop - 0.4, TOP + 1)                     # U-Schlitz, nach oben offen

# (2) LTE-Modul: vier Eck-Auflagen mit Anschlägen (kein Schrauben nötig)
PAD = 4.8; FH = 3.5
for ux0, ux1, fx0, fx1 in ((0, PAD, -SPIEL - 2.2, -SPIEL), (L_L - PAD, L_L, L_L + SPIEL, L_L + SPIEL + 2.2)):
    x0, x1 = lx0 + ux0, lx0 + ux1; ex0, ex1 = lx0 + fx0, lx0 + fx1
    # vorne: Rippe aus der Vorderwand
    adds.append(box(min(x0, ex0), max(x1, ex1), W - 0.01, ly0 + PAD, B - 0.01, lz0))
    adds.append(box(ex0, ex1, W - 0.01, ly0 + PAD, lz0 - 0.01, ltop + FH))                  # Endanschlag
    adds.append(box(min(x0, ex0), max(x1, ex1), W - 0.01, ly0 - SPIEL, lz0 - 0.01, ltop + FH))  # Anschlag vorne
    # hinten: Säule mit Anschlag hinten und Steg zur Seitenwand
    yr = ly0 + L_B
    adds.append(box(min(x0, ex0), max(x1, ex1), yr - PAD, yr + SPIEL + 2.2, B - 0.01, lz0))
    adds.append(box(min(x0, ex0), max(x1, ex1), yr + SPIEL, yr + SPIEL + 2.2, lz0 - 0.01, ltop + FH))
    adds.append(box(ex0, ex1, yr - PAD, yr + SPIEL + 2.2, lz0 - 0.01, ltop + FH))
    wx0, wx1 = (W - 0.01, ex0 + 0.01) if ux0 == 0 else (ex1 - 0.01, xr + 0.01)
    adds.append(box(wx0, wx1, yr - 3.4, yr - 1.4, B - 0.01, lz0))

# (3) USB-Stick: Konsole an der Rückwand mit zwei Auflageleisten, Anschlägen und 45°-Stütze
KX0 = cx0 - 2.6
yf = cy0 - SPIEL - 2.0                                      # Vorderkante der Konsole
prof = [(yb + 0.01, cz0 - 5 - (yb - yf)), (yf, cz0 - 5), (yf, ctop + 1.2), (cy0 - SPIEL, ctop + 1.2), (cy0 - SPIEL, cz0),
        (cy0 + 1.5, cz0), (cy0 + 1.5, cz0 - 3), (cy1 - 1.5, cz0 - 3), (cy1 - 1.5, cz0), (yb + 0.01, cz0)]
adds.append(prism(prof, KX0, xr + 0.01, 'x'))
for y0_, y1_ in ((cy0 - SPIEL, cy0 + 2.3), (cy1 - 2.3, yb + 0.01)):                 # Anschlag am Klemmen-Ende, links und rechts der Klemme
    adds.append(box(KX0, cx0 - SPIEL, y0_, y1_, cz0 - 3.01, ctop + 1.2))
NI = 0.8                                                    # Restwand an der Buchse des USB-Sticks
ny0, ny1 = cyc - 16, cyc + 5.6
cuts.append(box(xr + NI, AL + 1, ny0, ny1, zcs - 8, TOP + 1))
slot_can = box(xr - 1, AL + 1, cyc - USB_BREIT/2 - 0.8, cyc + USB_BREIT/2 + 0.8, ctop - 0.4, TOP + 1)

# (4) Kabelschlitz hinten (von oben einlegen) + Zugentlastung: Ablage mit zwei Schlitzen für einen Kabelbinder
z_loch = TOP - SCHLITZ_T
slot_kab = U([box(kx - SCHLITZ_B/2, kx + SCHLITZ_B/2, yb - 1, AB + 1, z_loch + SCHLITZ_B/2, TOP + 1),
              cyl(SCHLITZ_B/2, kx, z_loch + SCHLITZ_B/2, yb - 1, AB + 1, 'y')])
ZS_T, FIN = 12.0, 5.0                                       # Steg: 12 mm aus der Wand, 5 mm dick, Unterseite 45°
zsh = z_loch                                                # Oberkante Steg = Unterkante Kabelloch
fin = prism([(yb + 0.01, zsh - ZS_T - 7), (yb - ZS_T, zsh - 7), (yb - ZS_T, zsh), (yb + 0.01, zsh)], kx - FIN/2, kx + FIN/2, 'x')
yt = yb - 6.5                                               # Durchlass für den Kabelbinder quer durch den Steg, Decke angeschrägt
tun = prism([(yt - 2.6, zsh - 5.2), (yt + 2.6, zsh - 5.2), (yt + 2.6, zsh - 3.6), (yt + 1.2, zsh - 2.2), (yt - 1.2, zsh - 2.2), (yt - 2.6, zsh - 3.6)], kx - FIN, kx + FIN, 'x')
adds.append(Dm([fin, tun]))

# (5) Schraubdome für den Deckel: Einschmelzgewinde M3 x 5 x 4,2
DR = 4.6
DOMES = [(W + 4.3, W + 4.3), (xr - 4.3, W + 4.3), (W + 4.3, yb - 4.3), (xr - 4.3, ly0 + L_B + SPIEL + DR + 0.2)]
for x, y in DOMES:
    adds.append(cyl(DR, x, y, B - 0.01, TOP))
    adds.append(box(min(x, W if x < AL/2 else xr), max(x, W if x < AL/2 else xr), y - DR, y + DR, B - 0.01, TOP))
    if (x, y) != DOMES[3]:
        adds.append(box(x - DR, x + DR, min(y, W if y < AB/2 else yb), max(y, W if y < AB/2 else yb), B - 0.01, TOP))

base = Dm([base] + cuts)
base = U([base] + adds)
base = Dm([base, slot_lte, slot_can, slot_kab]
          + [box(xd0, xd1, -1, PL0, zd0, TOP + 1)]                                   # Einbuchtung außen wieder frei
          + [cyl(2.0, x, y, TOP - 7.0, TOP + 1) for x, y in DOMES]
          + [box(xr - 1.7, xr, yb - 1.7, yb, cz0, TOP + 1)])          # Innenecke eckig für die Platinenecke des USB-Sticks

# ---------------- Deckel (flache Platte mit Innenrand) ----------------
lid = rbox(0, AL, 0, AB, TOP, TOP + LID, R)
LIP_H = 2.5
lip = Dm([rbox(W + SPIEL, xr - SPIEL, W + SPIEL, yb - SPIEL, TOP - LIP_H, TOP + 0.01, R - W),
          rbox(W + SPIEL + 1.6, xr - SPIEL - 1.6, W + SPIEL + 1.6, yb - SPIEL - 1.6, TOP - LIP_H - 1, TOP + 1, 0.6)])
lipcuts = [cyl(DR + 0.5, x, y, TOP - LIP_H - 1, TOP) for x, y in DOMES]
lipcuts += [box(x - DR - 0.5, x + DR + 0.5, y - DR - 0.5, y + DR + 0.5, TOP - LIP_H - 1, TOP) for x, y in DOMES]
lipcuts.append(box(xd0 - 2.2, xd1 + 2.2, 0, PL1 + 0.4, TOP - LIP_H - 1, TOP))                  # Einbuchtung
lipcuts.append(box(xr - 4, xr, yf - 0.6, yb, TOP - LIP_H - 1, TOP))                           # Konsole USB-Stick rechts
lipcuts.append(box(KX0 - 0.5, xr, yb - 4, yb, TOP - LIP_H - 1, TOP))                          # Konsole hinten
lipcuts.append(box(kx - 5, kx + 5, yb - 4, yb, TOP - LIP_H - 1, TOP))                         # Kabel
lip = Dm([lip] + lipcuts)
ladd = [lip]
# Zunge LTE-Schlitz (mit Versteifung innen)
zt = ltop + USB_HOCH + 0.5
ladd.append(box(xs0 + 0.3, xs1 - 0.3, PL0, PL1, zt, TOP + 0.01))
ladd.append(prism([(PL1 - 0.01, TOP + 0.01), (PL1 - 0.01, TOP - 6), (PL1 + 2.5, TOP + 0.01)], xs0 + 0.3, xs1 - 0.3, 'x'))
# Zunge USB-Stick-Schlitz
zt2 = ctop + USB_HOCH + 0.5
ladd.append(box(xr + 0.0, xr + NI, cyc - USB_BREIT/2 - 0.5, cyc + USB_BREIT/2 + 0.5, zt2, TOP + 0.01))
ladd.append(box(xr + NI - 0.01, AL, cyc - USB_BREIT/2 - 0.5, cyc + USB_BREIT/2 + 0.5, TOP - 0.01, TOP + 0.01))
ladd.append(prism([(xr + 0.01, TOP + 0.01), (xr + 0.01, TOP - 5), (xr - 2.0, TOP + 0.01)], cyc - USB_BREIT/2 - 0.5, cyc + USB_BREIT/2 + 0.5, 'y'))
# Zunge Kabelschlitz: lässt unten ein rundes Loch frei
ladd.append(Dm([box(kx - SCHLITZ_B/2 + 0.2, kx + SCHLITZ_B/2 - 0.2, yb, AB, z_loch + KABEL_LOCH - 1.5, TOP + 0.01),
                cyl(KABEL_LOCH/2, kx, z_loch + KABEL_LOCH/2, yb - 1, AB + 1, 'y')]))
# Niederhalter LTE (auf die vier Befestigungslöcher) und USB-Stick (zwei Ecken am Buchsen-Ende)
L_HOLES = [P(u, v) for u in (2.29, 107.88) for v in (2.59, 30.30)]
ladd += [cyl(1.4 if x < AL/2 else 1.75, x, y, ltop + 0.3, TOP + 0.01) for x, y in L_HOLES]
ladd += [box(cx1 - 2.8, cx1 - 0.3, y0_, y1_, ctop + 0.3, TOP + 0.01) for y0_, y1_ in ((cy0 + 0.4, cy0 + 2.9), (cy1 - 2.9, cy1 - 0.4))]
# Antennenrahmen: GPS über dem LTE-Chip, LTE-Folie über dem hinteren Bereich
def rahmen(x0, x1, y0, y1, h):
    return Dm([box(x0 - 1.9, x1 + 1.9, y0 - 1.9, y1 + 1.9, TOP - h, TOP + 0.01), box(x0 - 0.3, x1 + 0.3, y0 - 0.3, y1 + 0.3, TOP - h - 1, TOP)])
gx0, gy0 = lx0 + 6.0, ly0 + (L_B - GPS_S)/2
ax0, ay0 = (AL - ANT_L)/2, yb - 2.4 - ANT_B
ladd.append(rahmen(gx0, gx0 + GPS_S, gy0, gy0 + GPS_S, 1.5))
ladd.append(Dm([rahmen(ax0, ax0 + ANT_L, ay0, ay0 + ANT_B, 1.0)] + [box(x - DR - 0.6, x + DR + 0.6, y - DR - 0.6, y + DR + 6, TOP - 3, TOP) for x, y in DOMES]))
# SIM-Fenster und Gewindedome für die Klappe (Einschmelzgewinde M3 x 3 x 4,5)
wx0, wx1 = lx0 + 34.0, lx0 + 63.0
wy0, wy1 = ly0 + 3.0, ly0 + 30.0
KS = [(lx0 + 37.0, ly0 + 34.2), (lx0 + 61.5, ly0 + 34.2)]
ladd += [cyl(4.25, x, y, TOP - 4.0, TOP + 0.01) for x, y in KS]
lid = U([lid] + ladd)
lid = Dm([lid, box(wx0, wx1, wy0, wy1, TOP - 3, TOP + LID + 1)]
         + [cyl(2.1, x, y, TOP - 5, TOP + LID + 1) for x, y in KS]
         + [cyl(1.7, x, y, TOP - 1, TOP + LID + 1) for x, y in DOMES]
         + [box(AL - (W - NI), AL + 1, ny0, ny1, TOP - 20, TOP - 0.0)])               # Nische: Zunge außen bündig halten
# SIM-Klappe: flache Platte, liegt auf dem Deckel, zwei Schrauben M3 x 8
KD = 2.0
klappe = rbox(wx0 - 3.5, wx1 + 3.5, wy0 - 3.0, KS[0][1] + 5.0, TOP + LID, TOP + LID + KD, 3.0)
klappe = Dm([klappe] + [cyl(1.7, x, y, TOP + LID - 1, TOP + LID + KD + 1) for x, y in KS])

# ---------------- Platzhalter der Bauteile (Kollisionsprüfung und Bilder) ----------------
comp = {}
def pb(name, u0, u1, v0, v1, z0, z1, col):
    comp[name] = (box(lx0 + u0, lx0 + u1, ly0 + v0, ly0 + v1, z0, z1), col)
MET = (185, 185, 190); BLK = (35, 35, 35)
pb('lte_platine', 0, L_L, 0, L_B, lz0, ltop, (25, 25, 30))
pb('akkuhalter', 19.4, 96.1, 5.8, 26.5, lz0 - 14.9, lz0, BLK)
pb('lte_chip', 5, 35, 1.4, 31.4, ltop, ltop + 2.6, (235, 235, 235))
pb('esp32', 77, 108.5, 7.4, 25.4, ltop, ltop + 3.1, MET)
pb('usb_usb', USB_U[0] - USB_BREIT/2, USB_U[0] + USB_BREIT/2, -1.2, 6.2, ltop, ltop + USB_HOCH, MET)
pb('usb_ttl', USB_U[1] - USB_BREIT/2, USB_U[1] + USB_BREIT/2, -1.2, 6.2, ltop, ltop + USB_HOCH, MET)
pb('sim_halter', 41.9, 53.8, 8.0, 23.1, ltop, ltop + 1.6, (205, 205, 210))
pb('jst', 48.4, 54.5, L_B - 5.5, L_B, ltop, ltop + 5.6, (240, 240, 225))
pb('stiftleiste', 66.4, 104.6, 0.0, 2.5, lz0 - 8.5, lz0, BLK)
pb('stecker_blau', 87.5, 101.0, -2.0, 5.5, lz0 - 27.0, lz0, (30, 80, 200))
comp['can_platine'] = (box(cx0, cx1, cy0, cy1, cz0, ctop), (40, 40, 160))
comp['can_usb'] = (box(cx1 - 6.4, cx1 + 1.0, cyc - USB_BREIT/2, cyc + USB_BREIT/2, ctop, ctop + USB_HOCH), MET)
comp['can_klemme'] = (box(cx0, cx0 + 7.5, cyc - 5.5, cyc + 5.5, ctop, cz0 + C_KLEMME_H), (40, 160, 70))
comp['can_huelsen'] = (box(crimp_end, cx0, cyc - 4.5, cyc + 4.5, ctop + 1.5, ctop + 6.5), (200, 30, 30))
comp['transceiver'] = (box(W + 12, W + 12 + T_L, yb - 3 - T_B, yb - 3, B, B + T_H), (30, 90, 170))
kab = cyl(1.9, kx, z_loch + KABEL_LOCH/2 + 0.1, yb - ZS_T - 6, AB + 25, 'y')
comp['kabel'] = (kab, (215, 115, 30))
lidcomp = {'gps': (box(gx0, gx0 + GPS_S, gy0, gy0 + GPS_S, TOP - GPS_H, TOP), (200, 150, 100)),
           'lte_antenne': (box(ax0, ax0 + ANT_L, ay0, ay0 + ANT_B, TOP - 0.5, TOP), (240, 240, 240))}

def vol(a, b):
    try:
        m = I([a, b]); return 0.0 if m.is_empty else round(float(abs(m.volume)), 2)
    except Exception:
        return 0.0
koll = {}
allc = {**comp, **lidcomp}
for n, (m, _) in allc.items():
    for pn, part in (('unterteil', base), ('deckel', lid)):
        if n in lidcomp and pn == 'deckel': continue
        v = vol(part, m)
        if v > 0.05: koll[f'{pn}/{n}'] = v
for a in comp:
    for b in lidcomp:
        v = vol(comp[a][0], lidcomp[b][0])
        if v > 0.05: koll[f'{a}/{b}'] = v
v = vol(base, lid)
if v > 0.05: koll['unterteil/deckel'] = v
v = vol(lid, klappe)
if v > 0.05: koll['deckel/klappe'] = v

for nm, m in (('unterteil', base), ('deckel', lid), ('sim_klappe', klappe)):
    p = m.copy()
    if nm == 'deckel': p.apply_transform(trimesh.transformations.rotation_matrix(np.pi, (1, 0, 0)))
    p.apply_translation(-p.bounds[0]); p.export(f'{OUT}/gehaeuse_{nm}.stl')

info = {'aussen_mm': [round(AL, 1), round(AB, 1), round(TOP + LID, 1)], 'innen_mm': [round(IL, 1), round(IB, 1), round(IH, 1)],
        'wasserdicht': [bool(base.is_watertight), bool(lid.is_watertight), bool(klappe.is_watertight)],
        'koerper': [len(base.split(only_watertight=False)), len(lid.split(only_watertight=False))],
        'kollisionen_mm3': koll,
        'luft': {'gps_ueber_lte_chip': round(TOP - GPS_H - (ltop + 2.6), 1), 'folie_ueber_klemme': round(TOP - 1.0 - (cz0 + C_KLEMME_H), 1),
                 'stecker_ueber_boden': round(lz0 - 27 - B, 1), 'klappendom_ueber_jst': round(TOP - 4.0 - (ltop + 5.6), 1),
                 'luecke_lte_usbstick': round(cy0 - (ly0 + L_B), 1), 'kabelloch_z': round(z_loch + KABEL_LOCH/2, 1), 'buchsen_z': round(zs, 1)}}
json.dump(info, open(f'{OUT}/info.json', 'w'), indent=1)
pickle.dump(dict(base=base, lid=lid, klappe=klappe, comp=list(comp.values()), lidcomp=list(lidcomp.values()), AL=AL, AB=AB, H_U=TOP, H_D=LID,
                 DECKE=TOP, lusb=[P(u, 0) for u in USB_U], zl=zs, kab=kab, kx=kx, yb=yb, zsh=zsh, sim=((wx0 + wx1)/2, (wy0 + wy1)/2),
                 can=(xr, cyc, zcs), dent=((xd0 + xd1)/2, zs)), open(f'{OUT}/model.pkl', 'wb'))
print(json.dumps(info, indent=1))
