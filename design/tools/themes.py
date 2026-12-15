#!/usr/bin/env python3
"""Générateur de thèmes hibyui (méthode de THEMES.md). Usage : themes.py [--out DIR]

1. gris d'abord : une valeur de gris sRGB (0-255) par jeton et par thème (GREY) ;
2. familles HSB : S fixe par famille, B contraint pour les jetons « accent » ; seule la teinte varie ;
3. ajustement tonal : B est résolu pour que la luminance de la couleur retombe sur son gris de l'étape 1 ;
4. contrastes WCAG vérifiés ; un thème qui échoue est REFUSÉ (absent de themes.h, code retour 1) ;
5. aplats seulement.
Sorties : themes.h (couleurs + variante niveaux de gris), THEMES_report.md (tableau et résultats).
"""
import colorsys, sys, os

TOKENS = ["bg", "surface", "surface_hi", "text", "text2", "accent", "accent_pressed", "sep", "error"]
ACCENT_CLASS = {"accent", "accent_pressed"}   # B contraint à la plage de la famille (thèmes sombres seulement, voir THEMES.md §2)
# error : S fixe par famille, B libre (lisibilité d'un message d'erreur prioritaire : un rouge à B<=76 n'atteint pas 4,5:1 sur fond sombre)
TEXT_CLASS = {"text", "text2"}                          # teinte très faible (lisibilité)

# S, B en % (HSB). « Neutres », « Jewel », « Fluo » : plages de la spécification.
# « Earth » : B « modérée » = 35-75 ; « Pastel » : S faible 10-30, B haute 88-100 (valeurs choisies, non imposées).
FAMILIES = {
    "neutre": dict(S=(1, 4),    B=(58, 99),  s_tone=2,  s_text=1,  s_acc=3),
    "jewel":  dict(S=(73, 83),  B=(56, 76),  s_tone=76, s_text=8,  s_acc=78),
    "earth":  dict(S=(26, 41),  B=(35, 75),  s_tone=32, s_text=8,  s_acc=34),
    "fluo":   dict(S=(63, 100), B=(82, 100), s_tone=70, s_text=8,  s_acc=90),
    "pastel": dict(S=(10, 30),  B=(88, 100), s_tone=7,  s_text=4,  s_acc=26),
}
ERR_S = {"neutre": 58, "jewel": 62, "earth": 55, "fluo": 62, "pastel": 70}   # saturation du rouge d'erreur par famille

# gris cibles (sRGB 0-255) : étape 1, à valider sur la dalle réelle.
LIGHT = dict(bg=240, surface=252, surface_hi=225, sep=202, text=26, text2=84)

THEMES = [
 dict(id="sombre", polarity="dark", name="Sombre", family="neutre", hue_tone=220, hue_acc=220, err_hue=2,
      grey=dict(bg=16, surface=28, surface_hi=44, sep=58, text=240, text2=172, accent=232, accent_pressed=186, error=150)),
 dict(id="clair", polarity="light", name="Clair", family="neutre", hue_tone=40, hue_acc=40, err_hue=2,
      grey=dict(bg=242, surface=254, surface_hi=226, sep=205, text=22, text2=84, accent=40, accent_pressed=80, error=96)),
 dict(id="noir", polarity="dark", name="Noir pur", family="neutre", hue_tone=0, hue_acc=0, err_hue=2,
      grey=dict(bg=0, surface=14, surface_hi=30, sep=52, text=245, text2=165, accent=245, accent_pressed=196, error=150)),
 dict(id="neon", polarity="dark", name="Néon", family="fluo", hue_tone=265, hue_acc=160, err_hue=345,
      grey=dict(bg=10, surface=22, surface_hi=40, sep=64, text=240, text2=176, accent=214, accent_pressed=186, error=150)),
 dict(id="jewel", polarity="dark", name="Jewel", family="jewel", hue_tone=235, hue_acc=160, err_hue=350,
      grey=dict(bg=14, surface=26, surface_hi=44, sep=66, text=238, text2=176, accent=158, accent_pressed=132, error=150)),
 dict(id="earth", polarity="dark", name="Earth", family="earth", hue_tone=28, hue_acc=36, err_hue=8,
      grey=dict(bg=24, surface=38, surface_hi=52, sep=74, text=236, text2=174, accent=170, accent_pressed=136, error=164)),
 dict(id="pastel", polarity="light", name="Pastel", family="pastel", hue_tone=330, hue_acc=262, err_hue=350,
      grey=dict(bg=230, surface=243, surface_hi=216, sep=196, text=42, text2=92, accent=96, accent_pressed=70, error=92)),
 # 10 retenus le 2026-12-10 : fond et accent peuvent venir de deux familles (acc_family), voir THEMES.md E6
 # clairs
 dict(id="cerise", name="Cerise", polarity="light", family="neutre", acc_family="jewel", hue_tone=20, hue_acc=355, err_hue=330,
      grey=dict(LIGHT, accent=84, accent_pressed=60, error=86)),
 dict(id="lie", name="Lie de vin", polarity="light", family="pastel", acc_family="jewel", hue_tone=36, hue_acc=336, err_hue=8, s_tone=12,
      grey=dict(bg=232, surface=245, surface_hi=218, sep=196, text=36, text2=84, accent=68, accent_pressed=46, error=86)),
 dict(id="abricot", name="Abricot", polarity="light", family="pastel", acc_family="fluo", hue_tone=24, hue_acc=18, err_hue=345, s_tone=14,
      grey=dict(bg=228, surface=237, surface_hi=214, sep=192, text=34, text2=80, accent=100, accent_pressed=80, error=84)),
 dict(id="sable", name="Sable", polarity="light", family="earth", acc_family="jewel", hue_tone=36, hue_acc=14, err_hue=345,
      grey=dict(bg=210, surface=223, surface_hi=197, sep=174, text=28, text2=70, accent=86, accent_pressed=62, error=72)),
 dict(id="bonbon", name="Bonbon", polarity="light", family="pastel", acc_family="fluo", hue_tone=335, hue_acc=322, err_hue=8, s_tone=10,
      grey=dict(bg=224, surface=235, surface_hi=210, sep=188, text=34, text2=80, accent=98, accent_pressed=76, error=82)),
 dict(id="sorbet", name="Sorbet citron", polarity="light", family="pastel", acc_family="fluo", hue_tone=55, hue_acc=262, err_hue=350, s_tone=22,
      grey=dict(bg=238, surface=247, surface_hi=223, sep=200, text=28, text2=84, accent=90, accent_pressed=66, error=86)),
 # sombres colorés
 dict(id="sunset", name="Sunset", polarity="dark", family="fluo", acc_family="fluo", hue_tone=325, hue_acc=27, err_hue=350, s_acc=80,
      grey=dict(bg=26, surface=36, surface_hi=48, sep=72, text=240, text2=184, accent=170, accent_pressed=150, error=151)),
 dict(id="grenat", name="Grenat", polarity="dark", family="jewel", acc_family="jewel", hue_tone=348, hue_acc=40, err_hue=20,
      grey=dict(bg=26, surface=36, surface_hi=48, sep=74, text=237, text2=182, accent=151, accent_pressed=135, error=153)),
 dict(id="acide", name="Acidulé", polarity="dark", family="earth", acc_family="fluo", hue_tone=255, hue_acc=72, err_hue=345,
      grey=dict(bg=32, surface=42, surface_hi=54, sep=80, text=236, text2=190, accent=221, accent_pressed=197, error=159)),
 dict(id="corail", name="Corail", polarity="dark", family="neutre", acc_family="fluo", hue_tone=220, hue_acc=8, err_hue=345, s_acc=63,
      grey=dict(bg=30, surface=40, surface_hi=52, sep=78, text=240, text2=184, accent=159, accent_pressed=140, error=156)),

 # 3 de plus (2026-12-10), colores
 dict(id="lagon", name="Lagon", polarity="light", family="pastel", acc_family="fluo", hue_tone=178, hue_acc=345, err_hue=12, s_tone=18,
      grey=dict(bg=232, surface=243, surface_hi=218, sep=194, text=30, text2=80, accent=100, accent_pressed=78, error=86)),
 dict(id="cobalt", name="Cobalt", polarity="dark", family="jewel", acc_family="fluo", hue_tone=226, hue_acc=48, err_hue=10,
      grey=dict(bg=30, surface=40, surface_hi=52, sep=80, text=238, text2=188, accent=208, accent_pressed=184, error=158)),
 dict(id="flamant", name="Flamant", polarity="dark", family="jewel", acc_family="fluo", hue_tone=188, hue_acc=325, err_hue=28, s_acc=66,
      grey=dict(bg=26, surface=36, surface_hi=48, sep=76, text=238, text2=184, accent=154, accent_pressed=136, error=160)),

 # Tierce (2026-12-11) : couleurs fixes, au jaune du logo. Ajoutes A LA FIN (le theme choisi est enregistre par son numero),
 # affiches en tete de liste. « fill » : couleur des aplats (boutons, pastilles) ; en clair, le jaune est illisible en texte,
 # « accent » (texte et icones) y est un or fonce.
 dict(id="tierce", name="Tierce", polarity="light", family="fixe",
      fixed=dict(bg="F4F2EC", surface="FFFEF9", surface_hi="E6E3DA", text="161614", text2="55534D", accent="865F00", accent_pressed="624500",
                 sep="CFCCC2", error="9C3B36", on_accent="161614", fill="F3C62B", fill_pressed="DCB01C")),
 dict(id="tierce_dark", name="Dark Tierce", polarity="dark", family="fixe",
      fixed=dict(bg="0B0B0A", surface="171612", surface_hi="26241D", text="F4F1E6", text2="B0AB9C", accent="F3C62B", accent_pressed="D2AA22",
                 sep="39362B", error="F36B66", on_accent="0B0B0A", fill="F3C62B", fill_pressed="D2AA22")),
 # M.U.S.E. (2026-12-15) : Obsidian, argent, or champagne. L'argent porte les aplats (boutons, pastilles), l'or est reserve
 # aux petits reperes (texte et icones d'accent) : il ne doit pas dominer. Toujours A LA FIN, pour la meme raison.
 dict(id="muse", name="M.U.S.E.", polarity="dark", family="fixe",
      fixed=dict(bg="171717", surface="212122", surface_hi="2F3031", text="F1F2F3", text2="A9ACB0", accent="C6A16C", accent_pressed="A88755",
                 sep="3F4042", error="F3766F", on_accent="171717", fill="BFC2C5", fill_pressed="9CA0A4")),
]
DEFAULT_ID = "tierce"

def lin(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
def lum(rgb):
    r, g, b = rgb
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b)
def grey_of(rgb):               # gris sRGB de même luminance relative
    y = lum(rgb); v = 12.92 * y if y <= 0.0031308 else 1.055 * y ** (1 / 2.4) - 0.055
    return round(255 * v)
def y_of_grey(g): return lin(g)
def hsb(h, s, b):
    r, g, bl = colorsys.hsv_to_rgb((h % 360) / 360.0, s / 100.0, b / 100.0)
    return (round(r * 255), round(g * 255), round(bl * 255))
def contrast(a, b):
    la, lb = lum(a), lum(b)
    if la < lb: la, lb = lb, la
    return (la + 0.05) / (lb + 0.05)
def hexs(rgb): return "#%02X%02X%02X" % rgb
def to_hsb(rgb):
    h, s, v = colorsys.rgb_to_hsv(*[c / 255.0 for c in rgb]); return round(h * 360), round(s * 100), round(v * 100)

def solve_b(h, s, ytarget, brange=None):
    """B (0..100, pas 0,05) dont la luminance est la plus proche de ytarget ; borné à brange si donné."""
    lo, hi = (0.0, 100.0) if brange is None else (float(brange[0]), float(brange[1]))
    best = None
    steps = int((hi - lo) / 0.05) + 1
    for i in range(steps):
        b = lo + i * 0.05
        rgb = hsb(h, s, b)
        d = abs(lum(rgb) - ytarget)
        if best is None or d < best[0]: best = (d, b, rgb)
    return best[1], best[2]

def build(theme):
    if "fixed" in theme:
        return {k: tuple(bytes.fromhex(v)) for k, v in theme["fixed"].items()}, []
    fam = FAMILIES[theme["family"]]; acc = FAMILIES[theme.get("acc_family", theme["family"])]; out = {}; notes = []
    for t in TOKENS:
        g = theme["grey"][t]; y = y_of_grey(g)
        if t == "error":
            h, s, br = theme["err_hue"], ERR_S[theme["family"]], None
        elif t in ACCENT_CLASS:
            h, s, br = theme["hue_acc"], theme.get("s_acc", acc["s_acc"]), (acc["B"] if theme["polarity"] == "dark" else None)
            assert acc["S"][0] <= s <= acc["S"][1], (theme["id"], "S accent hors de sa famille")
        elif t in TEXT_CLASS:
            h, s, br = theme["hue_tone"], fam["s_text"], None
        else:
            h, s, br = theme["hue_tone"], theme.get("s_tone", fam["s_tone"]), None
        b, rgb = solve_b(h, s, y, br)
        ga = grey_of(rgb)
        if abs(ga - g) > 3:
            notes.append(f"{t}: gris visé {g}, atteint {ga} (B={b:.1f} borné à {br}) -> hors tolérance ±3")
        out[t] = rgb
    # texte sur accent : dérivé (bg ou text selon le meilleur contraste), non libre
    cand = [out["bg"], out["text"]]
    on = max(cand, key=lambda c: min(contrast(c, out["accent"]), contrast(c, out["accent_pressed"])))
    out["on_accent"] = on
    out["fill"], out["fill_pressed"] = out["accent"], out["accent_pressed"]
    return out, notes

def checks(c, label=""):
    """(nom, valeur, seuil) ; échec si valeur < seuil."""
    R = []
    for bgn in ("bg", "surface", "surface_hi"):
        R.append((f"texte/{bgn}", contrast(c["text"], c[bgn]), 4.5))
        R.append((f"texte2/{bgn}", contrast(c["text2"], c[bgn]), 4.5))
        R.append((f"accent/{bgn}", contrast(c["accent"], c[bgn]), 3.0))
        R.append((f"erreur/{bgn}", contrast(c["error"], c[bgn]), 4.5))
    for bgn in ("bg", "surface"):
        R.append((f"accent_pressé/{bgn}", contrast(c["accent_pressed"], c[bgn]), 3.0))
        R.append((f"séparateur/{bgn}", contrast(c["sep"], c[bgn]), 1.1))
    R.append(("surface/bg", contrast(c["surface"], c["bg"]), 1.05))
    R.append(("surface_hi/surface", contrast(c["surface_hi"], c["surface"]), 1.05))
    R.append(("sur-accent/aplat", contrast(c["on_accent"], c["fill"]), 4.5))
    R.append(("sur-accent/aplat_pressé", contrast(c["on_accent"], c["fill_pressed"]), 4.5))
    R.append(("accent/accent_pressé", contrast(c["accent"], c["accent_pressed"]), 1.2))
    return R

def gray_variant(c): return {k: (lambda g: (g, g, g))(grey_of(v)) for k, v in c.items()}

def main():
    out = "."
    if "--out" in sys.argv: out = sys.argv[sys.argv.index("--out") + 1]
    ok_themes, rep, failed = [], [], 0
    rep.append("# THEMES_report (généré par tools/themes.py : ne pas éditer)\n")
    for th in THEMES:
        c, notes = build(th); res = checks(c); resg = checks(gray_variant(c))
        bad = [r for r in res if r[1] < r[2]] + [("gris:" + r[0], r[1], r[2]) for r in resg if r[1] < r[2]]
        rep.append(f"\n## {th['name']} (`{th['id']}`, famille {th['family']}) : {'OK' if not bad and not notes else 'REFUSÉ'}\n")
        rep.append("| jeton | gris visé | couleur | H S B | gris atteint |\n|---|---|---|---|---|")
        for t in TOKENS + ["on_accent", "fill", "fill_pressed"]:
            h, s, b = to_hsb(c[t]); g = th.get("grey", {}).get(t, "dérivé")
            rep.append(f"| {t} | {g} | `{hexs(c[t])}` | {h}° {s} {b} | {grey_of(c[t])} |")
        rep.append("\nContrastes (couleur) :  " + " · ".join(f"{n} {v:.2f}{'' if v >= s else ' ✗(min ' + str(s) + ')'}" for n, v, s in res))
        rep.append("\nContrastes (niveaux de gris) : min " + f"{min(v / s for _, v, s in resg):.2f}× le seuil")
        for n in notes: rep.append("- ✗ " + n)
        for n, v, s in bad: rep.append(f"- ✗ {n} = {v:.2f} < {s}")
        if bad or notes:
            failed += 1; print(f"REFUSÉ {th['id']}: " + "; ".join(notes + [f"{n} {v:.2f}<{s}" for n, v, s in bad]))
        else:
            ok_themes.append((th, c)); print(f"OK     {th['id']}: contraste min {min(v / s for _, v, s in res):.2f}× seuil")
    if ok_themes:
        L = ["/* themes.h : GÉNÉRÉ par design/tools/themes.py : ne pas éditer. Aplats 0x00RRGGBB. */",
             "#ifndef THEMES_H", "#define THEMES_H", "#include <stdint.h>",
             "typedef struct { const char *id, *name; uint32_t bg, surface, surface_hi, text, text2, accent, accent_pressed, sep, error, on_accent, fill, fill_pressed; } hb_theme_t;",
             f"#define HB_NTHEMES {len(ok_themes)}",
             f"#define HB_DEFAULT {[th['id'] for th, _ in ok_themes].index(DEFAULT_ID)}      /* theme d'un appareil neuf */",
             "#define HB_NFEATURED 3          /* les 3 derniers (Tierce, Dark Tierce, M.U.S.E.) s'affichent en tete de liste, le dernier d'abord */", "static const hb_theme_t HB_THEMES[HB_NTHEMES] = {"]
        def row(c): return ", ".join("0x%02X%02X%02X" % c[k] for k in TOKENS + ["on_accent", "fill", "fill_pressed"])
        for th, c in ok_themes: L.append(f'  {{"{th["id"]}", "{th["name"]}", {row(c)}}},')
        L += ["};", "/* variante de débogage : mêmes jetons convertis en niveaux de gris (même luminance) */",
              "static const hb_theme_t HB_THEMES_GRAY[HB_NTHEMES] = {"]
        for th, c in ok_themes: L.append(f'  {{"{th["id"]}", "{th["name"]}", {row(gray_variant(c))}}},')
        L += ["};", "#endif", ""]
        open(os.path.join(out, "themes.h"), "w").write("\n".join(L))
    open(os.path.join(out, "THEMES_report.md"), "w").write("\n".join(rep) + "\n")
    print(f"{len(ok_themes)} thème(s) retenu(s), {failed} refusé(s)")
    sys.exit(1 if failed else 0)

if __name__ == "__main__":
    main()
