#!/usr/bin/env python3
# gen_splash.py : ecran de demarrage Tierce (../design/logo_boot/logo_4.png, jaune sur noir) -> splash.h (couverture A8, recadree)
# usage : python3 tools/gen_splash.py   (PIL requis ; le fichier genere est versionne)
import os
from PIL import Image
HERE = os.path.dirname(os.path.abspath(__file__))
a = Image.open(os.path.join(HERE, "../../design/logo_boot/logo_4.png")).convert("RGB").getchannel("R").point(lambda v: min(255, (v * 255 + 121) // 0xF3))
assert a.size == (360, 480)
x0, y0, x1, y1 = a.getbbox()
c = a.crop((x0, y0, x1, y1))
w, h = c.size
b = c.tobytes()
out = ["/* splash.h : GENERE par tools/gen_splash.py : ne pas editer. Logo de demarrage, couverture A8. */",
       "#ifndef SPLASH_H", "#define SPLASH_H", "#include <stdint.h>",
       f"#define SPLASH_X {x0}", f"#define SPLASH_Y {y0}", f"#define SPLASH_W {w}", f"#define SPLASH_HT {h}",
       "static const uint8_t SPLASH_A[SPLASH_W * SPLASH_HT] = {"]
for r in range(h):
    out.append("  " + ",".join(str(v) for v in b[r * w:(r + 1) * w]) + ",")
out += ["};", "#endif"]
open(os.path.join(HERE, "../splash.h"), "w").write("\n".join(out) + "\n")
print("splash.h", w, "x", h, "en", x0, y0)
