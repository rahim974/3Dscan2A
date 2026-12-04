#!/bin/zsh
# Fabrique l'application « Scan3D » (icône) sur le Bureau de ce Mac.
# Elle lance le récepteur elle-même, sans Terminal : macOS lui demande alors, une fois,
# l'accès au « Réseau local », indispensable pour que le kit trouve le Mac (à autoriser).
# Usage : zsh creer_icone.sh [fichier wifi_secrets.h]   (défaut : ~/scan3d_build/wifi_secrets_cam.h)
set -e
ICI=${0:A:h}
SECRETS=${1:-$HOME/scan3d_build/wifi_secrets_cam.h}
APP=$HOME/Desktop/Scan3D.app
JOURNAL=$HOME/Library/Logs/scan3d_recepteur.log
T=$(mktemp -d)
cat > $T/scan3d.applescript <<FIN
-- Récepteur Scan3D : démarre le récepteur (sans Terminal) ou, s'il tourne, propose de l'ouvrir ou de l'arrêter.
set enMarche to (do shell script "lsof -nP -iTCP:8080 -sTCP:LISTEN >/dev/null 2>&1 && echo oui || echo non")
if enMarche is "oui" then
	set choix to button returned of (display dialog "Le récepteur Scan3D tourne déjà." buttons {"Arrêter", "Ouvrir l'interface"} default button 2 with title "Scan3D")
	if choix is "Arrêter" then
		do shell script "pkill -f recepteur_scan3d.py || true"
		display notification "Récepteur arrêté" with title "Scan3D"
		return
	end if
else
	do shell script "cd '$ICI'; nohup caffeinate -i /usr/bin/python3 -u '$ICI/recepteur_scan3d.py' 5002 --web --secrets '$SECRETS' > '$JOURNAL' 2>&1 < /dev/null &"
	-- Python peut mettre plusieurs secondes à démarrer (premier lancement, port qui se libère)
	repeat 15 times
		delay 1
		set enMarche to (do shell script "lsof -nP -iTCP:8080 -sTCP:LISTEN >/dev/null 2>&1 && echo oui || echo non")
		if enMarche is "oui" then exit repeat
	end repeat
	if enMarche is "non" then
		display dialog "Le récepteur n'a pas démarré. Journal : $JOURNAL" buttons {"OK"} with title "Scan3D" with icon caution
		return
	end if
end if
open location "http://127.0.0.1:8080"
FIN
rm -rf "$APP"
osacompile -o "$APP" $T/scan3d.applescript
cp "$ICI/Scan3D.icns" "$APP/Contents/Resources/applet.icns"
rm -f "$APP/Contents/Resources/Assets.car"
/usr/libexec/PlistBuddy -c "Delete :CFBundleIconName" "$APP/Contents/Info.plist" 2>/dev/null || true
/usr/libexec/PlistBuddy -c "Add :CFBundleIdentifier string fr.ensea.scan3d.recepteur" "$APP/Contents/Info.plist" 2>/dev/null || \
/usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier fr.ensea.scan3d.recepteur" "$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Add :NSLocalNetworkUsageDescription string 'Trouver le kit Scan3D sur le réseau Wi-Fi et recevoir ses données.'" "$APP/Contents/Info.plist"
codesign --force -s - "$APP" >/dev/null 2>&1
touch "$APP"
rm -rf $T
echo "Application créée : $APP (journal : $JOURNAL)"
