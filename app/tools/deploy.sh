#!/bin/bash
# deploy.sh : pousse hibyui vers /data/dev/hibyui_v3 et le lance a la main (jamais /ui_data ni l'init) ; arrete la version installee.
# Pas de -S ici : ce delai serait enregistre et remplacerait le reglage de l'utilisateur.
# -A 0 : un essai ne doit pas lancer de musique tout seul (securite auditive).
# Le Wi-Fi de l'appareil tombe en economie d'energie : chaque etape est rejouee jusqu'a 5 fois.
H=${HIBY_HOST:?set HIBY_HOST=root@<device address>}
BIN=$(dirname "$0")/../hibyui
retry() { for i in 1 2 3 4 5; do "$@" && return 0; sleep 3; done; return 1; }
q() { timeout 60 ssh -n -o ConnectTimeout=30 $H "$1"; }
# Ordre : copier d'abord, arreter ensuite. L'arret et le lancement partent en une seule commande detachee sur
# l'appareil : une coupure du Wi-Fi ne doit pas le laisser sans interface.
SUM=$(md5sum "$BIN" | cut -d' ' -f1)
have() { q "md5sum /data/dev/hibyui_v3" | grep -q "$SUM"; }
push() { q "for p in \$(ps w | grep '[c]at > /data/dev/hibyui_v3.new' | awk '{print \$1}'); do kill \$p; done; true" >/dev/null 2>&1; timeout 120 ssh -o ConnectTimeout=30 $H 'cat > /data/dev/hibyui_v3.new && chmod +x /data/dev/hibyui_v3.new && mv /data/dev/hibyui_v3.new /data/dev/hibyui_v3' < "$BIN"; have; }
have || retry push || { echo "copie echouee (l'interface en cours n'a pas ete touchee)"; exit 1; }
echo "binaire en place ($SUM)"
retry q "(nohup sh -c 'pidof hibyui_v3 hibyui >/dev/null && [ -p /tmp/hibyui.ctl ] && timeout 3 sh -c \"echo quit > /tmp/hibyui.ctl\"; sleep 2; killall hibyui_v3 2>/dev/null; sleep 1; cd /data/dev && exec ./hibyui_v3 -T 3600 -A 0 ${*:-} -l /tmp/hibyui.log' >/dev/null 2>&1 </dev/null &); echo relance" || exit 1
sleep 8
retry q "ps | grep '[h]ibyui_v3'; tail -4 /tmp/hibyui.log"
