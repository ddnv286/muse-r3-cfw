#!/usr/bin/env python3
# gen_icons.py : icones 40x40 (A8) du menu de la bibliotheque et des titres des Reglages -> icons.h ; apercu : snaps/icones_biblio.png
# usage : python3 tools/gen_icons.py   (PIL requis ; le fichier genere est versionne)
import math
from PIL import Image, ImageDraw, ImageFilter
S = 8; N = 40; W = 2.4
def new(): return Image.new("L", (N * S, N * S), 0)
def P(*v): return [int(round(x * S)) for x in v]
def line(d, pts, w=W):
    q = [tuple(P(*p)) for p in pts]
    d.line(q, fill=255, width=int(w * S), joint="curve")
    for (x, y) in q: d.ellipse((x - w * S / 2, y - w * S / 2, x + w * S / 2, y + w * S / 2), fill=255)
def circ(d, cx, cy, r, w=W, fill=False):
    b = P(cx - r, cy - r, cx + r, cy + r)
    if fill: d.ellipse(b, fill=255)
    else: d.ellipse(b, outline=255, width=int(w * S))
def ell(d, cx, cy, rx, ry, w=W): d.ellipse(P(cx - rx, cy - ry, cx + rx, cy + ry), outline=255, width=int(w * S))
def poly(d, pts, closed=True, w=W): line(d, pts + ([pts[0]] if closed else []), w)

def artist(d):
    circ(d, 20, 14.5, 5.2); d.arc(P(9.5, 23.5, 30.5, 44), 180, 360, fill=255, width=int(W * S))
def album(d):
    circ(d, 20, 20, 11); circ(d, 20, 20, 3.4, fill=True)
def genre(d):
    for x, h in ((11.5, 8), (17.5, 17), (23.5, 12), (29.5, 21)):
        line(d, [(x, 30), (x, 30 - h)], 3.2)
def titre(d):
    line(d, [(24, 10), (24, 27)], 2.6)
    d.ellipse(P(14.5, 24, 24.5, 31), fill=255)
    line(d, [(24, 10), (27, 14), (29.5, 18)], 2.6)
def playlist(d):
    for y in (12, 20, 28):
        line(d, [(16, y), (31, y)], 2.6); circ(d, 10.5, y, 1.9, fill=True)
def added(d):
    pts = []
    for k in range(8):
        r = 12 if k % 2 == 0 else 3.8
        a = math.pi / 2 + k * math.pi / 4
        pts.append((20 + r * math.cos(a), 20 - r * math.sin(a)))
    poly(d, pts, True, 2.2)
def played(d):
    circ(d, 20, 20, 11); line(d, [(20, 12.5), (20, 20), (26, 23.5)])
def folder(d):
    poly(d, [(9, 12.5), (17, 12.5), (20, 16), (31, 16), (31, 29), (9, 29)])
def wave(d):
    for x, h in ((9, 6), (14, 14), (19, 22), (24, 12), (29, 18), (34, 7)):
        line(d, [(x, 20 - h / 2), (x, 20 + h / 2)], 3.0)
def network(d):
    poly(d, [(10, 9), (30, 9), (30, 18), (10, 18)], True, 2.2); poly(d, [(10, 22), (30, 22), (30, 31), (10, 31)], True, 2.2)
    circ(d, 25.5, 13.5, 1.3, 1.0, True); circ(d, 25.5, 26.5, 1.3, 1.0, True)
def home_server(d):                      # Navidrome : la musique de la maison
    poly(d, [(8, 19), (20, 8.5), (32, 19)], False); line(d, [(11, 17), (11, 31), (29, 31), (29, 17)])
    line(d, [(23, 17.5), (23, 25.5)], 2.2); d.ellipse(P(16.5, 23, 23.5, 28.5), fill=255); line(d, [(23, 17.5), (26, 20)], 2.2)
def globe(d):
    circ(d, 20, 20, 11); ell(d, 20, 20, 4.6, 11, 2.0); line(d, [(9, 20), (31, 20)], 2.0)

# titres des Reglages
def wifi(d):
    for r in (15, 9.5): d.arc(P(20 - r, 28 - r, 20 + r, 28 + r), 225, 315, fill=255, width=int(2.8 * S))
    circ(d, 20, 28, 2.6, fill=True)
def sun(d):
    circ(d, 20, 20, 5.6)
    for k in range(8):
        a = k * math.pi / 4
        line(d, [(20 + 9.6 * math.cos(a), 20 + 9.6 * math.sin(a)), (20 + 12 * math.cos(a), 20 + 12 * math.sin(a))])
def headphones(d):
    d.arc(P(9, 9, 31, 33), 180, 360, fill=255, width=int(W * S))
    for x in (10.5, 29.5): line(d, [(x, 22.5), (x, 28.5)], 5.0)
def books(d):
    for x in (11.5, 18.5): line(d, [(x, 10.5), (x, 29.5)], 3.4)
    line(d, [(24.5, 11.5), (30.5, 29)], 3.4)
def power(d):
    d.arc(P(9.5, 10.5, 30.5, 31.5), -55, 235, fill=255, width=int(2.8 * S))
    line(d, [(20, 8.5), (20, 19)], 2.8)
def gear(d):
    circ(d, 20, 20, 9.2, 3.6)
    for k in range(8):
        a = k * math.pi / 4 + math.pi / 8
        line(d, [(20 + 9 * math.cos(a), 20 + 9 * math.sin(a)), (20 + 11.8 * math.cos(a), 20 + 11.8 * math.sin(a))], 4.2)
def battery(d):
    poly(d, [(8.5, 13.5), (28.5, 13.5), (28.5, 26.5), (8.5, 26.5)], True, 2.2)
    line(d, [(32, 17.5), (32, 22.5)], 2.8)
    for x in (13.5, 18.5): line(d, [(x, 17.5), (x, 22.5)], 2.8)
def device(d):
    poly(d, [(12, 8), (28, 8), (28, 32), (12, 32)], True, 2.4)
    poly(d, [(16, 12.5), (24, 12.5), (24, 20.5), (16, 20.5)], True, 1.8)
    circ(d, 20, 26.5, 2.4, fill=True)
def flask(d):
    line(d, [(14.5, 9), (25.5, 9)])
    line(d, [(17, 9), (17, 17), (10, 30), (30, 30), (23, 17), (23, 9)])
    line(d, [(14, 25), (26, 25)])
def chip(d):
    poly(d, [(12.5, 12.5), (27.5, 12.5), (27.5, 27.5), (12.5, 27.5)], True, 2.4)
    for v in (16.5, 23.5):
        for a, b in (((v, 8), (v, 11)), ((v, 29), (v, 32)), ((8, v), (11, v)), ((29, v), (32, v))): line(d, [a, b], 2.2)

# Reglages > Lecture : lignes (sortie, filtre, ReplayGain, egaliseur) et choix des ecrans Sortie et Filtre
def output(d):                           # un signal qui sort d'un boitier
    line(d, [(19, 9.5), (9.5, 9.5), (9.5, 30.5), (19, 30.5)])
    line(d, [(16, 20), (31, 20)]); line(d, [(25.5, 14.5), (31, 20), (25.5, 25.5)])
def funnel(d):
    poly(d, [(9, 10.5), (31, 10.5), (23, 20.5), (23, 31), (17, 27.5), (17, 20.5)])
def levels(d):                           # titres ramenes au meme niveau
    line(d, [(8, 10), (32, 10)], 2.2)
    for x in (11.5, 20, 28.5): line(d, [(x, 17), (x, 30)], 3.6)
def sliders(d):
    for x, k in ((10.5, 15), (20, 25), (29.5, 17)):
        line(d, [(x, 9), (x, 31)], 1.8); circ(d, x, k, 3.6, fill=True)
def speaker(d):
    poly(d, [(8.5, 16), (13.5, 16), (20, 10), (20, 30), (13.5, 24), (8.5, 24)])
    for r in (6.5, 12): d.arc(P(21 - r, 20 - r, 21 + r, 20 + r), -48, 48, fill=255, width=int(W * S))
def rca(d):                              # fiche coaxiale : cable, corps, broche et collerette
    line(d, [(5, 20), (11, 20)], 2.6)
    poly(d, [(12, 14), (21, 14), (21, 26), (12, 26)])
    line(d, [(22, 20), (34, 20)], 3.2)
    for y in (12.5, 27.5): line(d, [(22, y), (29, y)], 2.4)
def curve_sharp(d):                      # filtre net : plat jusqu'au bout puis chute
    line(d, [(7, 12), (24, 12), (27, 14), (29.5, 30), (33, 30)])
def curve_soft(d):                       # filtre doux : descente progressive
    line(d, [(7, 12), (13, 12)] + [(13 + 20 * k / 12, 12 + 18 * (1 - math.cos(math.pi * k / 12)) / 2) for k in range(13)])
def impulse(d):                          # phase minimale : rien avant le coup, l'echo vient apres
    line(d, [(5, 22), (11, 22), (14, 8), (18, 31), (22, 15), (25.5, 26.5), (29, 19.5), (32, 23), (35.5, 22)], 2.0)

# une icone par ligne de la page des Reglages
def bluetooth(d): line(d, [(13, 14), (27, 26), (20, 32), (20, 8), (27, 14), (13, 26)])
def palette(d):
    circ(d, 20, 20, 12)
    for x, y in ((14.5, 16), (21, 13.5), (26.5, 19)): circ(d, x, y, 2.3, fill=True)
    circ(d, 19, 26.5, 3.0, 2.0)
def volcap(d):                           # son arrete par une butee
    poly(d, [(7.5, 16), (12, 16), (18.5, 10), (18.5, 30), (12, 24), (7.5, 24)])
    d.arc(P(15, 14, 27, 26), -50, 50, fill=255, width=int(W * S)); line(d, [(32, 10), (32, 30)], 3.2)
def sortaz(d):
    line(d, [(11, 9), (11, 30)]); line(d, [(6.5, 25.5), (11, 30), (15.5, 25.5)])
    for y, x in ((12, 33), (20, 29), (28, 25)): line(d, [(19.5, y), (x, y)])
def tower(d):                            # emetteur
    circ(d, 20, 15, 2.6, fill=True); line(d, [(14, 32), (20, 16), (26, 32)]); line(d, [(16.5, 26), (23.5, 26)], 2.0)
    for r in (6.5, 11.5):
        for a, b in ((140, 220), (-40, 40)): d.arc(P(20 - r, 15 - r, 20 + r, 15 + r), a, b, fill=255, width=int(2.2 * S))
def hourglass(d):
    line(d, [(11, 9), (29, 9)]); line(d, [(11, 31), (29, 31)])
    line(d, [(14, 9), (14, 13), (26, 27), (26, 31)]); line(d, [(26, 9), (26, 13), (14, 27), (14, 31)])
def picture(d):
    poly(d, [(8, 11), (32, 11), (32, 29), (8, 29)]); circ(d, 14.5, 16.5, 2.3, fill=True)
    line(d, [(10, 27), (18, 20), (23, 25), (26.5, 21.5), (31, 26)], 2.2)
def trash(d):
    line(d, [(9, 12.5), (31, 12.5)]); line(d, [(16, 12), (17, 8.5), (23, 8.5), (24, 12)])
    line(d, [(12.5, 13), (14, 31.5), (26, 31.5), (27.5, 13)])
    for x in (17.5, 22.5): line(d, [(x, 18), (x, 26)], 2.0)
def resume(d):                           # reprendre : fleche qui boucle autour d'un triangle
    d.arc(P(8, 8, 32, 32), -35, 260, fill=255, width=int(W * S)); line(d, [(12.5, 6.5), (18, 8.3), (15, 13.5)])
    d.polygon([tuple(P(*p)) for p in ((17, 14.5), (27, 20), (17, 25.5))], fill=255)
def moon(d):
    d.ellipse(P(9, 9, 31, 31), fill=255); d.ellipse(P(16, 4, 38, 26), fill=0)
def wifioff(d):
    wifi(d); d.line(P(8, 8, 31, 31), fill=0, width=int(6.4 * S)); line(d, [(9.5, 9.5), (31, 31)])
def refresh(d):
    d.arc(P(9, 9, 31, 31), 195, 335, fill=255, width=int(W * S)); line(d, [(30.8, 9.5), (30, 16), (23.5, 15)])
    d.arc(P(9, 9, 31, 31), 15, 155, fill=255, width=int(W * S)); line(d, [(9.2, 30.5), (10, 24), (16.5, 25)])
def info(d):
    circ(d, 20, 20, 12); circ(d, 20, 14, 1.9, fill=True); line(d, [(20, 19.5), (20, 27)], 3.0)
def bolt(d): poly(d, [(22.5, 7), (11.5, 22), (19, 22), (17, 33), (28.5, 17.5), (21, 17.5)])
def sheet_(d):
    poly(d, [(11, 8), (23, 8), (29, 14), (29, 32), (11, 32)])
    for y, x in ((17, 24), (22, 24), (27, 21)): line(d, [(16, y), (x, y)], 2.0)
def gauge(d):
    d.arc(P(7, 12, 33, 38), 180, 360, fill=255, width=int(W * S)); line(d, [(20, 25), (13.5, 18)]); circ(d, 20, 25, 2.6, fill=True)
    line(d, [(8, 29), (32, 29)])
def upload(d):
    line(d, [(9, 24), (9, 31), (31, 31), (31, 24)]); line(d, [(20, 24), (20, 9)]); line(d, [(14, 15), (20, 9), (26, 15)])
def uturn(d):
    line(d, [(15, 9), (9, 15), (15, 21)]); line(d, [(9.5, 15), (23, 15)])
    d.arc(P(15, 15, 31, 31), -90, 90, fill=255, width=int(W * S)); line(d, [(23, 30), (15, 30)])

def eye(d):
    line(d, [(6 + 28 * k / 16, 20 - 9 * math.sin(math.pi * k / 16)) for k in range(17)])
    line(d, [(6 + 28 * k / 16, 20 + 9 * math.sin(math.pi * k / 16)) for k in range(17)])
    circ(d, 20, 20, 4.2, fill=True)

def bubble(d):                           # langue : une bulle avec une lettre
    poly(d, [(7, 8), (33, 8), (33, 27), (18, 27), (11, 33), (11, 27), (7, 27)])
    line(d, [(14.5, 23), (20, 12), (25.5, 23)], 2.4); line(d, [(16.6, 19.5), (23.4, 19.5)], 2.4)

def star(d):                             # radios les plus ecoutees
    pts = []
    for k in range(10):
        r = 12.5 if k % 2 == 0 else 5.4
        a = math.pi / 2 + k * math.pi / 5
        pts.append((20 + r * math.cos(a), 21 - r * math.sin(a)))
    poly(d, pts, True, 2.4)

ICONS = [("R_JAM", globe), ("R_AU", wave), ("R_NET", network), ("R_ART", artist), ("R_ALB", album), ("R_GEN", genre), ("R_TIT", titre),
         ("R_PL", playlist), ("R_NEW", added), ("R_HIST", played), ("R_DIR", folder), ("R_NAVI", home_server), ("RL_TOP", star)]
SN = 30                                                  # titres des Reglages : plus petites, traits un peu epaissis
SICONS = [("SI_GLOBE", globe), ("SI_WIFI", wifi), ("SI_SUN", sun), ("SI_HEAD", headphones), ("SI_BOOKS", books), ("SI_POWER", power),
          ("SI_GEAR", gear), ("SI_BATT", battery), ("SI_DEVICE", device), ("SI_FLASK", flask), ("SI_CHIP", chip),
          ("SI_OUT", output), ("SI_FILTER", funnel), ("SI_LEVELS", levels), ("SI_EQ", sliders), ("SI_LINE", speaker), ("SI_COAX", rca),
          ("SI_SHARP", curve_sharp), ("SI_SOFT", curve_soft), ("SI_MINPH", impulse),
          ("SI_BT", bluetooth), ("SI_THEME", palette), ("SI_CAP", volcap), ("SI_SORT", sortaz), ("SI_USER", artist), ("SI_RADIO", tower),
          ("SI_WAIT", hourglass), ("SI_PICTURE", picture), ("SI_TRASH", trash), ("SI_FOLDER", folder), ("SI_RESUME", resume), ("SI_MOON", moon),
          ("SI_WIFIOFF", wifioff), ("SI_CLOCK", played), ("SI_REFRESH", refresh), ("SI_INFO", info), ("SI_BOLT", bolt), ("SI_SHEET", sheet_),
          ("SI_GAUGE", gauge), ("SI_UPLOAD", upload), ("SI_UTURN", uturn), ("SI_EYE", eye), ("SI_LANG", bubble)]
out = ["/* icons.h : GENERE par tools/gen_icons.py : ne pas editer. Icones en A8 (couverture), teintees par image_recolor. */",
       "#ifndef ICONS_H", "#define ICONS_H", "#include <stdint.h>"]
sheet = Image.new("RGB", (max(len(ICONS), len(SICONS)) * 48 * 3 + 8, 2 * 48 * 3 + 24), (0x1C, 0x1C, 0x1C))
for row, (prefix, n, icons, thick, comment) in enumerate((
        ("ICON", N, ICONS, 0, "menu de la bibliotheque : jamendo, audius, reseau, artistes, albums, genres, titres, playlists, ajoutes, joues, dossiers, navidrome, radios les plus ecoutees"),
        ("SICON", SN, SICONS, 5, "titres des Reglages, dans l'ordre des SI_* de ui.c"))):
    out += [f"#define {prefix}_PX {n}", f"#define {prefix}_N {len(icons)}", f"/* {comment} */",
            f"static const uint8_t {prefix}_DATA[{prefix}_N][{prefix}_PX * {prefix}_PX] = {{"]
    for i, (name, fn) in enumerate(icons):
        im = new(); fn(ImageDraw.Draw(im))
        if thick: im = im.filter(ImageFilter.MaxFilter(thick))
        im = im.resize((n, n), Image.LANCZOS)
        b = im.tobytes()
        out.append("  { /* %s */" % name)
        for r in range(n): out.append("    " + ",".join(str(v) for v in b[r * n:(r + 1) * n]) + ",")
        out.append("  },")
        tile = Image.new("RGB", (n, n), (0x2C, 0x2C, 0x2C)); col = Image.new("RGB", (n, n), (0xE6, 0xE8, 0xED))
        tile.paste(col, (0, 0), im)
        sheet.paste(tile.resize((n * 3, n * 3), Image.NEAREST), (8 + i * 48 * 3, 12 + row * 48 * 3))
    out.append("};")
out.append("#endif")
open("icons.h", "w").write("\n".join(out) + "\n")
sheet.save("snaps/icones_biblio.png")
print("icons.h", len(ICONS), "+", len(SICONS), "icones")
