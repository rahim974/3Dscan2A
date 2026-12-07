#!/bin/zsh
# Lanceur du récepteur Scan3D pour Mac (double-clic dans le Finder).
# Code secret : variable SCAN3D_SECRET, sinon le code de démo du dépôt
# (firmware/wifi_secrets_demo.h, le même que dans firmware_pret/).
ICI=${0:A:h}
if lsof -nP -iTCP:8080 -sTCP:LISTEN >/dev/null 2>&1; then
  echo "Le récepteur tourne déjà : ouverture de l'interface."
  open http://127.0.0.1:8080
  exit 0
fi
( sleep 3; open http://127.0.0.1:8080 ) &
exec python3 -u "$ICI/recepteur_scan3d.py" 5002 --web
