#!/bin/bash
# Double click: shows the code and keeps the Mac waiting for the Vita. "prova" = generated pictures, without the game.
cd "$(dirname "$0")" || exit 1
H=.build/release/dgr-host
[ -x "$H" ] || swift build -c release || exit 1
echo; "$H" --code || exit 1
echo "Serve solo la prima volta. Non darlo a nessuno: chi lo ha può vedere e comandare il gioco."
echo "Lascia aperta questa finestra e il Mac acceso. Ctrl+C per fermare."; echo
if [ "${1:-}" = prova ]; then exec "$H" --internet --synthetic; fi
"$H" --request-permissions
echo "Se una voce qui sopra è false, attivala per Terminale in Impostazioni di Sistema > Privacy e sicurezza, poi riapri."; echo
exec "$H" --internet
