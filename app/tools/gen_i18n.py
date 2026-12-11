#!/usr/bin/env python3
# gen_i18n.py : i18n/strings.txt -> i18n_data.h, avec controles. Une ligne : francais|en|de|es|it|nl|zh|ja
# (les textes sont ecrits comme dans le code C : \n, \" ; lignes vides et « # » ignorees).
# Controles : 8 champs, memes formats printf, et tout tr("…"), trn(…) ou N_("…") du code a sa ligne.
import glob, os, re, sys
APP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FMT = re.compile(r"%(?:(\d+)\$)?([-+ #0]*\d*(?:\.\d+)?(?:ll|l|z|h)?[diouxXfFeEgGcs]|\.\*s)|%%")
def specs(s):
    got = [(m.group(1), m.group(2)) for m in FMT.finditer(s) if m.group(2)]
    if got and all(p for p, _ in got):               # positionnels : on remet dans l'ordre des arguments
        got.sort(key=lambda x: int(x[0]))
    elif any(p for p, _ in got):
        return None
    return [t for _, t in got]
rows, err = {}, []
for no, line in enumerate(open(os.path.join(APP, "i18n/strings.txt"), encoding="utf-8"), 1):
    line = line.rstrip("\n")
    if not line or line.startswith("# "): continue
    f = line.split("|")
    if len(f) != 8: err.append(f"ligne {no} : {len(f)} champs"); continue
    if f[0] in rows: err.append(f"ligne {no} : cle en double « {f[0]} »")
    for k, v in enumerate(f[1:], 1):
        if specs(v) != specs(f[0]): err.append(f"ligne {no} champ {k} : formats differents « {f[0]} » / « {v} »")
        if re.search(r'(?<!\\)"', v): err.append(f"ligne {no} champ {k} : guillemet non echappe")
    rows[f[0]] = f[1:]
# textes marques dans le code
STR = r'"((?:[^"\\\n]|\\.)*)"'
SEQ = r'(?:%s\s*)+' % STR
def join(s): return "".join(re.findall(STR, s))
used = set()
for path in glob.glob(os.path.join(APP, "*.c")) + glob.glob(os.path.join(APP, "*.inc")):
    if os.path.basename(path) == "i18n.c": continue
    src = open(path, encoding="utf-8").read()
    for m in re.finditer(r'(?<![A-Za-z0-9_])(?:tr|N_)\(\s*(%s)\)' % SEQ, src): used.add(join(m.group(1)))
    for m in re.finditer(r'(?<![A-Za-z0-9_])tr[nc]\([^;"]*?,\s*"((?:[^"\\\n]|\\.)*)",\s*"((?:[^"\\\n]|\\.)*)"\)', src):
        used.update(m.groups())
# noms de themes integres (generes ailleurs)
for m in re.finditer(r'\{"[a-z_]+", "([^"]+)", 0x', open(os.path.join(APP, "themes.h"), encoding="utf-8").read()): used.add(m.group(1))
miss = sorted(k for k in used if k not in rows)
for k in miss: err.append(f"manque dans strings.txt : « {k} »")
for k in sorted(set(rows) - used): print(f"(inutilise : « {k} »)")
if err:
    print("\n".join(err[:60]), file=sys.stderr); sys.exit(f"{len(err)} erreur(s)")
def cbytes(s):                       # ordre de strcmp sur la chaine telle que compilee
    return bytes(s, "utf-8").decode("unicode_escape").encode("latin-1") if "\\" in s else s.encode()
def key_bytes(s):
    out, i, b = bytearray(), 0, s.encode()
    esc = {ord("n"): 10, ord("t"): 9, ord('"'): 34, ord("\\"): 92}
    while i < len(b):
        if b[i] == 92 and i + 1 < len(b) and b[i+1] in esc: out.append(esc[b[i+1]]); i += 2
        elif b[i] == 92 and i + 3 < len(b) and b[i+1] in b"01234567": out.append(int(b[i+1:i+4], 8)); i += 4
        else: out.append(b[i]); i += 1
    return bytes(out)
L = ["/* i18n_data.h : GENERE par tools/gen_i18n.py depuis i18n/strings.txt : ne pas editer. */",
     "typedef struct { const char *k, *v[7]; } i18n_row_t;      /* v : en, de, es, it, nl, zh, ja */",
     f"#define I18N_N {len(rows)}", "static const i18n_row_t I18N[I18N_N] = {"]
for k in sorted(rows, key=key_bytes):
    L.append('  {"%s", {%s}},' % (k, ", ".join('"%s"' % v for v in rows[k])))
L.append("};")
open(os.path.join(APP, "i18n_data.h"), "w", encoding="utf-8").write("\n".join(L) + "\n")
print(f"i18n_data.h : {len(rows)} textes, 8 langues")
