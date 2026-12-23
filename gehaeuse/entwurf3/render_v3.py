import os, sys, pickle
os.environ['PYOPENGL_PLATFORM'] = 'egl'
import numpy as np, trimesh, pyrender
from PIL import Image, ImageDraw, ImageFont, ImageFilter

M = pickle.load(open(sys.argv[1], 'rb')); OUT = sys.argv[2]; os.makedirs(OUT, exist_ok=True)
base, lid, comp, lidcomp = M['base'], M['lid'], M['comp'], M['lidcomp']
AL, AB, H_U, H_D = M['AL'], M['AB'], M['H_U'], M['H_D']
WI, HE, SS = 1600, 1100, 2
FONT = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 26)
FONTB = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 34)

def look_at(eye, target, up=(0, 0, 1)):
    eye, target, up = map(lambda a: np.array(a, float), (eye, target, up))
    f = target - eye; f /= np.linalg.norm(f); s = np.cross(f, up); s /= np.linalg.norm(s); u = np.cross(s, f)
    m = np.eye(4); m[:3, 0] = s; m[:3, 1] = u; m[:3, 2] = -f; m[:3, 3] = eye; return m

def mat(rgb, rough=0.6, metal=0.0, a=1.0):
    return pyrender.MetallicRoughnessMaterial(baseColorFactor=[c/255 for c in rgb] + [a], metallicFactor=metal,
                                              roughnessFactor=rough, alphaMode='BLEND' if a < 1 else 'OPAQUE')

def edges(mesh, angle=25):
    # Kanten mit Knick > angle als Linien, für CAD-Optik
    adj = mesh.face_adjacency[mesh.face_adjacency_angles > np.radians(angle)]
    e = mesh.face_adjacency_edges[mesh.face_adjacency_angles > np.radians(angle)]
    pts = mesh.vertices[e.reshape(-1)]
    return pyrender.Mesh([pyrender.Primitive(positions=pts, mode=1, color_0=np.tile([0.08, 0.08, 0.1, 1], (len(pts), 1)))])

CASE = (58, 62, 70)
def comp_mat(col):
    if col == (185, 185, 190): return mat(col, 0.3, 0.8)          # Metall
    return mat(col, 0.55)

def scene_add(sc, m, material, edge=True, T=None):
    pose = np.eye(4) if T is None else T
    sc.add(pyrender.Mesh.from_trimesh(m, material=material, smooth=False), pose=pose)
    if edge: sc.add(edges(m), pose=pose)

def render(name, eye, target, objs, title, sub, fov=0.45, shadow_boxes=((0, 0, None, None),)):
    sc = pyrender.Scene(bg_color=[0, 0, 0, 0], ambient_light=[0.22, 0.22, 0.24])
    ground = trimesh.creation.box((2000, 2000, 2)); ground.apply_translation((AL/2, AB/2, -1.01))
    for o in objs: scene_add(sc, *o)
    tgt = np.array(target, float)
    pose = look_at(tgt + np.array(eye, float), tgt)
    cam = pyrender.PerspectiveCamera(yfov=fov, aspectRatio=WI/HE, znear=5, zfar=3000)
    sc.add(cam, pose=pose)
    Pm = cam.get_projection_matrix(WI, HE); V = np.linalg.inv(pose)
    def proj(p):
        v = Pm @ V @ np.array([*p, 1.0]); v = v[:3]/v[3]; return ((v[0]+1)/2*WI, (1-v[1])/2*HE)
    key = look_at(tgt + np.array([-120, -200, 320]), tgt)
    sc.add(pyrender.DirectionalLight(intensity=3.2), pose=key)
    sc.add(pyrender.DirectionalLight(intensity=1.0), pose=look_at(tgt + np.array([250, 150, 120]), tgt))
    sc.add(pyrender.DirectionalLight(intensity=0.7), pose=look_at(tgt + np.array(eye, float), tgt))
    r = pyrender.OffscreenRenderer(WI*SS, HE*SS)
    col, _ = r.render(sc, flags=pyrender.RenderFlags.RGBA)
    r.delete()
    img = Image.fromarray(col, 'RGBA').resize((WI, HE), Image.LANCZOS)
    # weicher Verlauf als Hintergrund
    g = np.linspace(0, 1, HE)[:, None]
    bgc = (np.array([250, 250, 252]) * (1 - g) + np.array([214, 218, 226]) * g)[:, None, :].repeat(WI, 1)
    bg = Image.fromarray(bgc.astype(np.uint8).reshape(HE, WI, 3)).convert('RGBA')
    sh = Image.new('L', (WI, HE), 0); sd = ImageDraw.Draw(sh)
    for (x0, y0, x1, y1) in shadow_boxes:
        x1 = AL if x1 is None else x1; y1 = AB if y1 is None else y1
        for grow, val in ((8, 70), (3, 120), (0, 170)):
            sd.polygon([proj((x0-grow, y0-grow, 0)), proj((x1+grow, y0-grow, 0)), proj((x1+grow, y1+grow, 0)), proj((x0-grow, y1+grow, 0))], fill=val)
    sh = sh.filter(ImageFilter.GaussianBlur(22))
    dark = Image.new('RGBA', (WI, HE), (40, 45, 55, 255)); dark.putalpha(sh.point(lambda v: int(v*0.55)))
    bg.alpha_composite(dark)
    bg.alpha_composite(img)
    out = bg.convert('RGB'); dr = ImageDraw.Draw(out)
    dr.text((48, 40), title, fill=(25, 28, 35), font=FONTB)
    dr.text((48, 86), sub, fill=(80, 85, 95), font=FONT)
    dr.text((WI - 420, HE - 48), 'Škoda-Telematik · Entwurf 3', fill=(120, 125, 135), font=FONT)
    out.save(f'{OUT}/{name}.jpg', quality=93)


C = np.array([AL/2, AB/2, (H_U + H_D)/2])
cm = mat(CASE, 0.65); km = mat((95, 100, 110), 0.6)
kab = M['kab']; kl = M['klappe']; kab_mat = mat((215, 115, 30), 0.5)
inner = [(m, comp_mat(c), True) for m, c in comp]
closed = [(base, cm), (lid, cm), (kl, km), (kab, kab_mat, False)]
render('1_geschlossen_vorne', (-150, -240, 130), C, closed, 'Geschlossen, von vorne',
       'Einbuchtung mit LTE „USB“ (Strom) und „TTL“ (Software) · oben die SIM-Klappe · 135 × 73 × 52 mm')
render('2_geschlossen_hinten', (220, 200, 130), C, closed, 'Geschlossen, von hinten rechts',
       'Rechts die Buchse des USB-Sticks · hinten das orange Kabelpaar im Schlitz')
T = trimesh.transformations.rotation_matrix(np.pi, (1, 0, 0), point=(0, AB/2, H_U + H_D/2))
T = trimesh.transformations.translation_matrix((0, AB + 25, 0)) @ T
lid_f = lid.copy(); lid_f.apply_transform(T); dz = -lid_f.bounds[0][2]; lid_f.apply_translation((0, 0, dz))
lc = []
for (m, c), col in zip(lidcomp, ((205, 160, 115), (245, 245, 245))):
    mm = m.copy(); mm.apply_transform(T); mm.apply_translation((0, 0, dz)); lc.append((mm, mat(col, 0.5)))
render('3_offen', (-90, -230, 330), np.array([AL/2, AB + 12, 15]), [(base, cm), (lid_f, cm)] + lc + inner,
       'Geöffnet', 'Vorne das Unterteil mit allen Bauteilen · hinten der Deckel von innen mit GPS- und LTE-Antenne',
       fov=0.5, shadow_boxes=((0, 0, None, None), (0, AB + 25, AL, 2*AB + 25)))
render('4_innen_leer', (-70, -150, 190), np.array([AL/2, AB/2, 15]), [(base, cm)], 'Unterteil leer',
       'Eck-Auflagen fürs LTE-Modul · Konsole für den USB-Stick · Steg für den Kabelbinder', fov=0.55)
render('5_innen_bestueckt', (-70, -150, 190), np.array([AL/2, AB/2, 15]), [(base, cm)] + inner, 'Unterteil bestückt',
       'LTE-Modul vorne · USB-Stick hinten rechts · Transceiver liegt links hinten am Boden', fov=0.55)
render('6_zugentlastung', (60, -60, 35), np.array([M['kx'], M['yb'] - 4, M['zsh']]), [(base, cm), (kab, kab_mat, False)], 'Zugentlastung',
       'Kabel liegt oben auf dem Steg · Kabelbinder durch das Loch im Steg und ums Kabel', fov=0.6)
kl_up = kl.copy(); kl_up.apply_translation((0, 0, 28))
render('7_sim_klappe', (-70, -150, 170), np.array([M['sim'][0], M['sim'][1], H_U]), [(base, cm), (lid, cm), (kl_up, km)] + inner,
       'SIM-Klappe', 'Zwei Schrauben lösen, Platte abnehmen · darunter liegt der SIM-Halter', fov=0.55)
d = M['dent']
render('8_buchsen_vorne', (-50, -150, 45), np.array([d[0], 0, d[1]]), [(base, cm), (lid, cm), (kl, km)] + inner, 'Buchsen vorne',
       'Links „USB“ (Strom), rechts „TTL“ · die Buchsen sitzen bündig in der Einbuchtung, der Winkelstecker hat Platz', fov=0.5)
c = M['can']
render('9_buchse_usbstick', (150, -60, 40), np.array([AL, c[1], c[2]]), [(base, cm), (lid, cm), (kl, km)] + inner + [(kab, kab_mat, False)], 'Buchse des USB-Sticks',
       'Rechte Seite: hier kommt der Laptop zum Mitschneiden an', fov=0.5)
print('fertig')
