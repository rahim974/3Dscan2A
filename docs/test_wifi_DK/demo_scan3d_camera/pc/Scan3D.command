#!/bin/zsh
# Lanceur du récepteur Scan3D (double-clic dans le Finder). Code secret : variable SCAN3D_SECRET,
# sinon fichier ~/scan3d_build/wifi_secrets_cam.h (à changer ci-dessous si besoin).
SECRETS=~/scan3d_build/wifi_secrets_cam.h
ICI=${0:A:h}
if lsof -nP -iTCP:8080 -sTCP:LISTEN >/dev/null 2>&1; then
  echo "Le récepteur tourne déjà : ouverture de l'interface."
  open http://127.0.0.1:8080
  exit 0
fi
( sleep 3; open http://127.0.0.1:8080 ) &
if [[ -n "$SCAN3D_SECRET" ]]; then
  exec python3 -u "$ICI/recepteur_scan3d.py" 5002 --web
fi
exec python3 -u "$ICI/recepteur_scan3d.py" 5002 --web --secrets "$SECRETS"
