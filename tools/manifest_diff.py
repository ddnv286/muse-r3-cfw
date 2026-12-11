#!/usr/bin/env python3
"""Compare deux sorties de ubifs_manifest.py : echoue si autre chose que les ajouts prevus differe.
usage: python3 -I manifest_diff.py <original> <nouveau>"""
import sys

ADDED = {'/usr/bin/hibyui': ('0o100755', '0', '0'), '/usr/bin/keyheld': ('0o100755', '0', '0'),
         '/ui_data/player': ('0o100755', '0', '0'), '/ui_data/authorized_keys': ('0o100600', '0', '0'),
         '/var/empty': ('0o40755', '0', '0')}
OPTIONAL_DIRS = {'/ui_data', '/var/empty'}            # peuvent deja exister dans l'original

def load(path):
    sb, files = {}, {}
    for line in open(path, encoding='utf-8', errors='surrogateescape'):
        w = line.rstrip('\n')
        if w.startswith('SB '):
            _, k, v = w.split(' ', 2)
            sb[k] = v
        elif w.startswith('F '):
            head, tail = w[2:].split(' 0o', 1)          # le chemin peut contenir des espaces
            f = ('0o' + tail).split(' ', 7)
            mode, uid, gid, size, nlink, xattr, mtime = f[:7]
            extra = f[7] if len(f) > 7 else ''
            isdir = mode.startswith('0o4')
            files[head] = (mode, uid, gid, '' if isdir else size, '' if isdir else nlink, xattr, extra)
    return sb, files

if '--sans-cle' in sys.argv[3:]:                          # image sans acces a distance : le fichier de cle ne doit pas y etre
    del ADDED['/ui_data/authorized_keys']
sb0, a = load(sys.argv[1])
sb1, b = load(sys.argv[2])
bad = []
for k in ('fmt_version', 'default_compr', 'flags', 'min_io_size', 'leb_size', 'max_leb_cnt', 'fanout', 'ro_compat_version'):
    if sb0.get(k) != sb1.get(k):
        bad.append('superbloc %s : %s -> %s' % (k, sb0.get(k), sb1.get(k)))
if sb1.get('bad_blocks') != '0':
    bad.append('blocs illisibles : %s' % sb1.get('bad_blocks'))
for p in sorted(set(a) - set(b)):
    bad.append('disparu : ' + p)
for p in sorted(set(a) & set(b)):
    if a[p] != b[p]:
        bad.append('modifie : %s %s -> %s' % (p, a[p], b[p]))
new = sorted(set(b) - set(a))
for p in new:
    if p not in ADDED and p not in OPTIONAL_DIRS:
        bad.append('ajout imprevu : ' + p)
    elif p in ADDED and b[p][:3] != ADDED[p]:
        bad.append('droits inattendus : %s %s' % (p, b[p][:3]))
for p in ADDED:
    if p not in b:
        bad.append('manquant : ' + p)
print('rootfs : %d entrees dans l\'original, %d dans le nouveau ; ajouts : %s' % (len(a), len(b), ' '.join(new)))
if bad:
    print('\n'.join(bad[:40]))
    sys.exit('ECHEC : %d difference(s) imprevue(s)' % len(bad))
print('aucun fichier d\'origine modifie ni retire')
