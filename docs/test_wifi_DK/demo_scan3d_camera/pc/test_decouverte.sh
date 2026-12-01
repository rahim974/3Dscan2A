#!/bin/sh
# Teste sur PC le code de découverte du firmware contre le récepteur Python, sans la carte.
# Usage : sh test_decouverte.sh   (depuis ce dossier ; gcc ou clang et python3 requis)
set -e
ICI=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d)
cc -std=c99 -Wall -Wextra -O2 -I"$ICI/../firmware" "$ICI/test_decouverte.c" "$ICI/../firmware/s3d_decouverte.c" -o "$TMP/dk"

echo "1. SHA-256 et HMAC-SHA256 du firmware comparés à Python"
for t in "" "abc" "Le scanner 3D envoie des trames lidar a 30 trames par seconde, ca fait beaucoup de blocs SHA"; do
  a=$("$TMP/dk" sha "$t"); b=$(python3 -c "import hashlib,sys;print(hashlib.sha256(sys.argv[1].encode()).hexdigest())" "$t")
  [ "$a" = "$b" ] || { echo "  ECHEC sha('$t')"; exit 1; }
done
for k in "cle" "$(python3 -c 'print("k"*100)')"; do
  a=$("$TMP/dk" hmac "$k" "message"); b=$(python3 -c "import hmac,hashlib,sys;print(hmac.new(sys.argv[1].encode(),b'message',hashlib.sha256).hexdigest())" "$k")
  [ "$a" = "$b" ] || { echo "  ECHEC hmac"; exit 1; }
done
echo "  OK"

echo "2. Découverte avec le bon code secret"
python3 "$ICI/recepteur_scan3d.py" 5002 --secret bonCode > "$TMP/pc.log" 2>&1 &
PC=$!
trap 'kill $PC 2>/dev/null; rm -rf "$TMP"' EXIT
sleep 1
"$TMP/dk" dk bonCode | grep -q "OK port 5002" || { echo "  ECHEC (récepteur déjà lancé ?)"; exit 1; }; echo "  OK (le DK accepte le PC)"

echo "3. Découverte avec un mauvais code secret"
if "$TMP/dk" dk mauvaisCode | grep -q "REFUSE"; then echo "  OK (le DK refuse le PC)"; else echo "  ECHEC"; exit 1; fi
echo "Tous les tests passent."
