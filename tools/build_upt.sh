#!/bin/bash
# Builds r3.upt = official firmware 3.7 + hibyui as the default interface (+ sshd if a key is given).
# usage: build_upt.sh <official r3.upt> <public_key.pub | -> <output.upt> <empty working folder>
#         "-": image without any remote access (no key, sshd not started).
# Without root: relaunches itself under fakeroot (owners and modes of the rootfs kept). Modifies no input file,
# writes nothing to the device. Only adds: /usr/bin/hibyui, /usr/bin/keyheld, /ui_data/player,
# /ui_data/authorized_keys, /var/empty. Fails if anything else differs from the original.
# Tools: mtd-utils, genisoimage, fakeroot, gcc, mipsel-linux-gnu-gcc, ubi_reader (.venv/, see README).
set -euo pipefail
umask 022

HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(cd "$HERE/.." && pwd)
[ $# = 4 ] || { sed -n '2,4p' "$0" >&2; exit 2; }
SRC_UPT=$(readlink -f "$1"); PUBKEY=$2; [ "$PUBKEY" = - ] || PUBKEY=$(readlink -f "$PUBKEY"); OUT=$(readlink -m "$3"); WORK=$(readlink -m "$4")
PATH="$PATH:/usr/sbin:/sbin"
PY=${PY:-$ROOT/.venv/bin/python}
UBIX=${UBIX:-$ROOT/.venv/bin/ubireader_extract_files}

if [ -z "${HBY_STAGE2:-}" ]; then
    # --- 0. compilation and checks, outside fakeroot -----------------------------------------
    # only the official firmware 3.7 "Bar" is accepted: the "Slash" variant has another kernel
    SUM=$(sha256sum "$SRC_UPT" | cut -d' ' -f1)
    [ "$SUM" = 38f646749055c640f65c959770dbf8b0244623a9d5f677cf3b552e20fae46dd1 ] || {
        echo "This is not the official HiBy R3 3.7 'Bar version' r3.upt (sha256 $SUM). Refusing." >&2
        echo "Ce n'est pas le r3.upt officiel 3.7 « Bar » attendu : abandon." >&2; exit 1; }
    [ -e "$WORK" ] && [ -n "$(ls -A "$WORK")" ] && { echo "$WORK doit etre vide" >&2; exit 1; }
    if [ "$PUBKEY" != - ]; then
        [ "$(grep -c . "$PUBKEY")" = 1 ] || { echo "la cle doit tenir sur UNE ligne" >&2; exit 1; }
        grep -Eq '^(ssh-ed25519|ssh-rsa|ecdsa-sha2-nistp(256|384|521)) [A-Za-z0-9+/=]+( .*)?$' "$PUBKEY" \
            || { echo "type de cle non accepte" >&2; exit 1; }
        ssh-keygen -l -f "$PUBKEY"
    fi
    for t in mkfs.ubifs genisoimage isoinfo fakeroot; do command -v $t >/dev/null || { echo "outil manquant : $t" >&2; exit 1; }; done
    mkdir -p "$WORK"/{orig,iso,tools}
    make -C "$ROOT/app" -j4 >"$WORK/make.log" 2>&1 || { tail -20 "$WORK/make.log" >&2; exit 1; }
    mipsel-linux-gnu-gcc -march=mips32r2 -static -O2 -s "$ROOT/boot/keyheld.c" -o "$WORK/tools/keyheld"
    gcc -O2 -Wall -I"$ROOT/app" "$HERE/fwcheck.c" "$ROOT/app/fwupd.c" -lpthread -o "$WORK/tools/fwcheck"
    sh -n "$ROOT/boot/player"
    HBY_STAGE2=1 exec fakeroot -- "$0" "$SRC_UPT" "$PUBKEY" "$OUT" "$WORK"
fi

# --- 1. files of the official .upt (copies) ---------------------------------------------------
for f in SYSTEM.UBI UIMAGE.BIN UPDATE.TXT VERSION.TXT _GITIGNO.; do
    isoinfo -i "$SRC_UPT" -x "/$f;1" > "$WORK/orig/$f"
    [ -s "$WORK/orig/$f" ] || [ "$f" = _GITIGNO. ] || { echo "$f absent du .upt" >&2; exit 1; }
done

# --- 2. rootfs: extraction of the SAME file, modes and owners kept ------------------------------
"$UBIX" -k -o "$WORK/stage" "$WORK/orig/SYSTEM.UBI" >"$WORK/extract.log" 2>&1 || { tail "$WORK/extract.log" >&2; exit 1; }
S="$WORK/stage"
[ -x "$S/usr/bin/hiby_player.sh" ] || { echo "extraction inattendue dans $S" >&2; exit 1; }
for f in usr/bin/hibyui usr/bin/keyheld ui_data/player ui_data/authorized_keys; do
    [ -e "$S/$f" ] && { echo "$f existe deja dans l'original : abandon" >&2; exit 1; }
done

# --- 3. additions only --------------------------------------------------------------------------
[ -d "$S/ui_data" ] || install -d -m 0755 -o 0 -g 0 "$S/ui_data"
[ -d "$S/var/empty" ] || install -d -m 0755 -o 0 -g 0 "$S/var/empty"          # required by sshd
install -m 0755 -o 0 -g 0 "$ROOT/app/hibyui"      "$S/usr/bin/hibyui"
install -m 0755 -o 0 -g 0 "$WORK/tools/keyheld"   "$S/usr/bin/keyheld"
install -m 0755 -o 0 -g 0 "$ROOT/boot/player"     "$S/ui_data/player"
[ "$PUBKEY" = - ] || install -m 0600 -o 0 -g 0 "$PUBKEY" "$S/ui_data/authorized_keys"

# --- 4. UBIFS: same parameters as the original --------------------------------------------------
mkfs.ubifs -r "$S" -m 2048 -e 126976 -c 480 -o "$WORK/iso/SYSTEM.UBI"

# --- 5. unchanged files + UPDATE.TXT (only the MD5 of the rootfs changes) -----------------------
for f in UIMAGE.BIN VERSION.TXT _GITIGNO.; do cp -p "$WORK/orig/$f" "$WORK/iso/$f"; done
NEWMD5=$(md5sum "$WORK/iso/SYSTEM.UBI" | cut -d' ' -f1)
python3 -I - "$WORK/orig/UPDATE.TXT" "$WORK/iso/UPDATE.TXT" "$NEWMD5" <<'EOF'
import re, sys
src, dst, md5 = sys.argv[1:4]
t = open(src, 'rb').read().decode()
m = re.search(r'(rootfs=\{[^}]*?md5=)([0-9a-f]{32})', t, flags=re.S)
assert m, 'bloc rootfs introuvable'
open(dst, 'wb').write((t[:m.start(2)] + md5 + t[m.end(2):]).encode())
EOF
genisoimage -quiet -V CDROM -sysid LINUX -o "$WORK/r3.upt" "$WORK/iso"

# --- 6. checks on the produced file -------------------------------------------------------------
mkdir "$WORK/back"
for f in SYSTEM.UBI UIMAGE.BIN UPDATE.TXT VERSION.TXT; do
    isoinfo -i "$WORK/r3.upt" -x "/$f;1" > "$WORK/back/$f"
    cmp "$WORK/back/$f" "$WORK/iso/$f"
done
cmp "$WORK/back/UIMAGE.BIN" "$WORK/orig/UIMAGE.BIN"
"$PY" -I "$HERE/ubifs_manifest.py" "$WORK/orig/SYSTEM.UBI" > "$WORK/manifest.orig"
"$PY" -I "$HERE/ubifs_manifest.py" "$WORK/back/SYSTEM.UBI" > "$WORK/manifest.new"
python3 -I "$HERE/manifest_diff.py" "$WORK/manifest.orig" "$WORK/manifest.new" $([ "$PUBKEY" = - ] && echo --sans-cle || true)
"$WORK/tools/fwcheck" "$WORK/r3.upt"           # the check the device will do before restarting
mkdir -p "$(dirname "$OUT")"
mv "$WORK/r3.upt" "$OUT"
sha256sum "$OUT"
