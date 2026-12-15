#!/bin/bash
# One command: build tools, libraries, official HiBy firmware, M.U.S.E. image. Debian (also Debian under Windows WSL).
# usage: ./scripts/build.sh [path/to/official/r3.upt] [--yes]
set -euo pipefail
START=$PWD
cd "$(dirname "$(readlink -f "$0")")/.."; ROOT=$PWD

SHA=38f646749055c640f65c959770dbf8b0244623a9d5f677cf3b552e20fae46dd1
FW_URL='https://drive.usercontent.google.com/download?id=10TmLucSXDyXq773CorGljw8RhHj-CdGN&export=download&confirm=t'
PKGS="git build-essential gcc-mipsel-linux-gnu libc6-dev-mipsel-cross mtd-utils genisoimage fakeroot python3-venv wget patch xz-utils bzip2 ca-certificates"

say() { printf '\n\033[1;33m== %s\033[0m\n' "$*"; }
die() { printf '\n\033[1;31mERROR:\033[0m %s\n' "$*" >&2; exit 1; }

FW=; YES=
for a in "$@"; do
    case $a in
        --yes) YES=1 ;;
        -h|--help) sed -n '2,3p' "$0"; exit 0 ;;
        *) case $a in /*) FW=$a ;; *) FW=$START/$a ;; esac ;;
    esac
done

case $ROOT in
    /mnt/[a-z]/*) die "Do not build on a Windows drive. Run: cd ~ && git clone <repository> muse-r3-cfw, then try again from there." ;;
    *\ *) die "The folder path must not contain spaces: $ROOT" ;;
esac

# --- 0. which R3 --------------------------------------------------------------------------------
if [ -z "$YES" ]; then
    cat <<'EOF'

M.U.S.E. is ONLY for the first-generation HiBy R3, "Bar" version.
On the HiBy "About" screen, the Capacity line shows a vertical bar:   16.4 GB | 29.7 GB
If it shows a slash (/), STOP: this firmware could brick your player.
EOF
    ans=
    read -r -p "Is your R3 the Bar version? Type yes to continue: " ans || true
    [ "$ans" = yes ] || die "stopped, nothing was changed."
fi

# --- 1. build tools -----------------------------------------------------------------------------
export PATH="$PATH:/usr/sbin:/sbin"
missing=
for c in git make gcc mipsel-linux-gnu-gcc mkfs.ubifs genisoimage isoinfo fakeroot python3 wget patch xz bzip2; do
    command -v "$c" >/dev/null || missing="$missing $c"
done
python3 -c 'import ensurepip' 2>/dev/null || missing="$missing python3-venv"
[ -e /usr/mipsel-linux-gnu/include/stdio.h ] || missing="$missing libc6-dev-mipsel-cross"
[ -e /etc/ssl/certs/ca-certificates.crt ] || missing="$missing ca-certificates"
if [ -n "$missing" ]; then
    command -v apt-get >/dev/null || die "missing:$missing. This script can only install them on Debian."
    say "Installing build tools (missing:$missing). Your password may be asked."
    SUDO=; [ "$(id -u)" = 0 ] || SUDO=sudo
    $SUDO apt-get update
    # shellcheck disable=SC2086
    $SUDO apt-get install -y $PKGS
fi

# --- 2. official firmware -----------------------------------------------------------------------
mkdir -p out
if [ -z "$FW" ]; then
    FW=$ROOT/out/official-r3.upt
    if [ ! -f "$FW" ] || [ "$(sha256sum "$FW" | cut -d' ' -f1)" != $SHA ]; then
        say "Downloading the official firmware 3.7 (Bar version) from HiBy's Google Drive, 48 MB"
        wget -q --show-progress -O "$FW.part" "$FW_URL" && mv "$FW.part" "$FW" \
            || die "download failed. Download r3.upt from the 'Bar version' folder (see README), then run: ./scripts/build.sh /path/to/r3.upt"
    fi
fi
[ -f "$FW" ] || die "no such file: $FW"
[ "$(sha256sum "$FW" | cut -d' ' -f1)" = $SHA ] \
    || die "$FW is not the official 3.7 'Bar version' r3.upt. Download it by hand (see README) and pass its path."

# --- 3. libraries and Python tool ----------------------------------------------------------------
if [ ! -f deps/.done ]; then
    say "Downloading and building the libraries (several minutes, only the first time)"
    ./scripts/get_deps.sh
    touch deps/.done
fi
if [ ! -d deps/wireguard-lwip ]; then      # added in 3.9.0
    ./scripts/get_deps.sh wg
fi
if [ ! -x .venv/bin/ubireader_extract_files ]; then
    say "Installing the firmware reading tool (ubi_reader)"
    rm -rf .venv
    python3 -m venv .venv
    .venv/bin/pip install -q ubi_reader==0.8.16
fi

# --- 4. firmware image ---------------------------------------------------------------------------
say "Building the M.U.S.E. image"
W=$(mktemp -d -p "$ROOT/out" work.XXXXXX)
trap 'rm -rf "$W"' EXIT
./tools/build_upt.sh "$FW" - out/r3.upt "$W"

# manifest: what exactly is in this image
def() { sed -n "s/^#define $1 *\"\(.*\)\"/\1/p" app/app.h; }
REV=$(git rev-parse HEAD 2>/dev/null || echo unknown)
[ "$REV" = unknown ] || git diff --quiet HEAD -- app boot scripts tools 2>/dev/null || REV="$REV (modified)"
cat > out/build-manifest.txt <<EOF
project:         $(def HIBYUI_NAME)
version:         $(def HIBYUI_VERSION)
build:           $(def HIBYUI_BUILD_NO)
source revision: $REV
upstream base:   $(def HIBYUI_UPSTREAM)
stock base:      HiBy 3.7 (Bar), sha256 $SHA
build date:      $(date +%F)
image sha256:    $(sha256sum out/r3.upt | cut -d' ' -f1)
image size:      $(stat -c %s out/r3.upt) bytes
device test:     not tested
EOF

say "Done: $ROOT/out/r3.upt"
if grep -qi microsoft /proc/version 2>/dev/null; then
    # WSL: put the files where Windows users will find them
    PROFILE=$(cd /mnt/c 2>/dev/null && cmd.exe /c 'echo %USERPROFILE%' 2>/dev/null | tr -d '\r' || true)
    if [ -n "$PROFILE" ] && DL="$(wslpath "$PROFILE")/Downloads/MUSE" && mkdir -p "$DL/original-HiBy"; then
        cp out/r3.upt out/build-manifest.txt "$DL/"
        cp "$FW" "$DL/original-HiBy/r3.upt"
        echo "In Windows, open Downloads > MUSE."
        echo "  r3.upt                 M.U.S.E."
        echo "  original-HiBy\\r3.upt   keep it, to go back"
    else
        echo "In Windows, the file is at: $(wslpath -w "$ROOT/out/r3.upt")"
    fi
fi
cat <<'EOF'

Next: copy r3.upt to the root of the SD card, then start the firmware update from the HiBy menu.
Battery at 50 % or more, headphones off your ears, and do not touch anything until it reboots.
EOF
