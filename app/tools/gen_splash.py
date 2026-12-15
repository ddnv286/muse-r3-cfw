#!/usr/bin/env python3
# gen_splash.py : ecran de demarrage M.U.S.E. (../design/logo_boot/muse_splash.png) -> splash.h (palette de 256 couleurs, recadre)
# usage : python3 tools/gen_splash.py   (PIL requis ; le fichier genere est versionne)
# Le PNG (360x480) vient de muse_splash.svg, rendu en 4x dans un navigateur puis reduit. Le logo est entierement en traces : aucune police.
import os
from PIL import Image, ImageChops
HERE = os.path.dirname(os.path.abspath(__file__))
BG = (0x07, 0x07, 0x07)                                  # fond du logo
a = Image.open(os.path.join(HERE, "../../design/logo_boot/muse_splash.png")).convert("RGB")
assert a.size == (360, 480)
x0, y0, x1, y1 = ImageChops.difference(a, Image.new("RGB", a.size, BG)).getbbox()
c = a.crop((x0, y0, x1, y1))
w, h = c.size
q = c.quantize(256, method=Image.Quantize.MAXCOVERAGE, kmeans=4, dither=Image.Dither.NONE)
p = (q.getpalette() + [0] * 768)[:768]
pal = [tuple(p[i:i + 3]) for i in range(0, 768, 3)]
b, src = q.tobytes(), c.tobytes()
pal[b[next(i for i in range(w * h) if tuple(src[i * 3:i * 3 + 3]) == BG)]] = BG      # le fond doit se fondre avec le reste de l'ecran
err = max(abs(src[i * 3 + k] - pal[b[i]][k]) for i in range(w * h) for k in range(3))
assert err <= 24, err
out = ["/* splash.h : GENERE par tools/gen_splash.py : ne pas editer. Logo de demarrage, palette de 256 couleurs. */",
       "#ifndef SPLASH_H", "#define SPLASH_H", "#include <stdint.h>",
       "#define SPLASH_BG 0x%02X%02X%02Xu" % BG,
       f"#define SPLASH_X {x0}", f"#define SPLASH_Y {y0}", f"#define SPLASH_W {w}", f"#define SPLASH_HT {h}",
       "static const uint32_t SPLASH_PAL[256] = {"]
for i in range(0, 256, 8):
    out.append("  " + ",".join("0x%02X%02X%02X" % v for v in pal[i:i + 8]) + ",")
out += ["};", "static const uint8_t SPLASH_IDX[SPLASH_W * SPLASH_HT] = {"]
for r in range(h):
    out.append("  " + ",".join(str(v) for v in b[r * w:(r + 1) * w]) + ",")
out += ["};", "#endif"]
open(os.path.join(HERE, "../splash.h"), "w", newline="\n").write("\n".join(out) + "\n")
print("splash.h", w, "x", h, "en", x0, y0, "ecart max", err)
