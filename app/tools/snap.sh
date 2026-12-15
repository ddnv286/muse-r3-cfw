#!/bin/bash
# snap.sh <name> [ctl command ...]: sends the ctl commands (FIFO /tmp/hibyui.ctl), captures the real screen (LVGL rendering,
# ctl command `snap`), compresses on the device (gzip), converts to PNG in snaps/<name>.png.
# usage: tools/snap.sh home "page home" "tap 60 456"
H=${HIBY_HOST:?set HIBY_HOST=root@<device address>}
D=$(dirname "$0")/../snaps
N=$1; shift
cmds=""
for c in "$@"; do cmds="$cmds echo '$c' > /tmp/hibyui.ctl; sleep 0.7;"; done
for t in 1 2 3 4; do
  timeout 60 ssh -n -o ConnectTimeout=30 $H "$cmds echo 'snap /tmp/s_$N.raw' > /tmp/hibyui.ctl; sleep 1; gzip -1 -c /tmp/s_$N.raw; rm -f /tmp/s_$N.raw" > "$D/$N.raw.gz" 2>/dev/null
  if gzip -dc "$D/$N.raw.gz" 2>/dev/null | wc -c | grep -q '^691200$'; then break; fi
  cmds=""    # the commands have already been sent: do not replay them
  sleep 2
done
python3 -I - "$D/$N" <<'PY'
import sys, gzip
from PIL import Image
p = sys.argv[1]
d = gzip.open(p + ".raw.gz").read()
Image.frombytes("RGBA", (360, 480), d, "raw", "BGRA").convert("RGB").save(p + ".png")
PY
rm -f "$D/$N.raw.gz"
echo "$D/$N.png"
