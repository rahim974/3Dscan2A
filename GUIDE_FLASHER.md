# Flasher et utiliser le kit Scan3D (Mac et Windows)

Pour n'importe quel kit **STM32N6570-DK** équipé de la carte Wi-Fi **X-NUCLEO-67W61M1**.
Aucune compilation : le firmware est prêt dans `kit_wifi/firmware_pret/scan3d_kit-trusted.bin`.

Le kit crée son propre Wi-Fi, **Scan3D-DK**. L'ordinateur s'y connecte, reçoit les trames
(30 par seconde, 54×42 zones, simulées pour l'instant) et les photos, et les affiche dans
une page web locale.

Mot de passe du Wi-Fi et code secret : valeurs **de démonstration**, publiques, dans
`kit_wifi/firmware/wifi_secrets_demo.h` (Wi-Fi **Scan3D-DK**, mot de passe **scan3d2026**). Ne pas les réutiliser ailleurs.

## 1. Installer (une fois)

- **STM32CubeProgrammer** (gratuit, compte st.com) :
  https://www.st.com/en/development-tools/stm32cubeprog.html
- **Python 3** : déjà présent sur Mac (sinon : `xcode-select --install`) ; sous Windows,
  https://www.python.org/downloads/ (cocher « Add python.exe to PATH »).
- Ce dépôt, branche `module-wifi` (bouton *Code → Download ZIP* sur GitHub, ou `git clone`).

## 2. Flasher

Le kit ne se flashe que dans ce mode :

1. Capuchon **JP2 sur 1-2** (5V_STLK). JP2 est sur la face des connecteurs Arduino, près
   du port ST-LINK.
2. Câble USB-C sur le port **ST-LINK** (CN6), relié à l'ordinateur.
3. Interrupteur **BOOT1 sur H**, puis débrancher et rebrancher l'USB.
4. Lancer la commande (adapter le chemin si STM32CubeProgrammer est installé ailleurs).

**Mac** (Terminal, depuis le dossier du dépôt) :

```bash
B="/Applications/STMicroelectronics/STM32Cube/STM32CubeProgrammer/STM32CubeProgrammer.app/Contents/MacOs/bin"
"$B/STM32_Programmer_CLI" -c port=SWD mode=HOTPLUG -el "$B/ExternalLoader/MX66UW1G45G_STM32N6570-DK.stldr" -w kit_wifi/firmware_pret/scan3d_kit-trusted.bin 0x70000000 -v
```

**Windows** (Invite de commandes, depuis le dossier du dépôt) :

```bat
set B=C:\Program Files\STMicroelectronics\STM32Cube\STM32CubeProgrammer\bin
"%B%\STM32_Programmer_CLI.exe" -c port=SWD mode=HOTPLUG -el "%B%\ExternalLoader\MX66UW1G45G_STM32N6570-DK.stldr" -w kit_wifi\firmware_pret\scan3d_kit-trusted.bin 0x70000000 -v
```

Succès : la commande se termine par « Download verified successfully ».

5. **BOOT0 et BOOT1 sur L**, puis débrancher et rebrancher l'USB. L'écran du kit affiche
   la caméra et un bandeau « AP Scan3D-DK ».

Sans ligne de commande : dans STM32CubeProgrammer, onglet *External loaders*, cocher
`MX66UW1G45G_STM32N6570-DK` ; connexion ST-LINK en mode *Hot plug* ; *Erasing &
programming* : fichier `scan3d_kit-trusted.bin`, adresse `0x70000000`, cocher *Verify*.

## 3. Utiliser

1. Alimenter le kit : par le ST-LINK, ou par une batterie sur **USB1** (CN18) avec le
   capuchon **JP2 sur 3-4**. Ne pas débrancher le câble ST-LINK pendant que le kit tourne :
   cela le bloque.
2. Sur l'ordinateur, se connecter au Wi-Fi **Scan3D-DK** (mot de passe : **scan3d2026**). Il n'y a pas d'Internet sur ce réseau.
   Sous Windows : s'il demande un code PIN, cliquer sur « Se connecter à l'aide d'une clé de
   sécurité à la place » ; s'il repart sur un autre réseau, décocher « Se connecter
   automatiquement » sur les autres réseaux.
3. Lancer le récepteur, dans le dossier `kit_wifi/pc/` :
   - **Mac** : double-clic sur `Scan3D.command` (la première fois : clic droit → Ouvrir).
     Accepter si macOS demande l'accès au « Réseau local ».
   - **Windows** : extraire d'abord le ZIP (clic droit → *Extraire tout*),
     puis double-clic sur `Scan3D_Windows.py`. S'il s'ouvre dans un éditeur :
     clic droit → *Ouvrir avec* → *Python*. Ou, dans l'Invite de commandes, depuis le
     dossier du dépôt : `py kit_wifi\pc\Scan3D_Windows.py`. Accepter si le pare-feu demande
     l'autorisation pour Python (réseaux privés et publics).
     Commande validée sur un PC Windows le 07/12, depuis le dossier `pc` :
     `py recepteur_scan3d.py 5002 --web --secret scan3d-code-yigkap`
4. La page http://127.0.0.1:8080 s'ouvre : carte de profondeur, débit, photos. Un appui
   long (0,8 s) sur le bouton USER1 du kit prend une photo, enregistrée dans
   `scan3d_photos` (dossier personnel).

**Si l'interface reste sur « déconnecté »** plus de 30 s alors que l'ordinateur est bien sur
Scan3D-DK : fermer le récepteur et le relancer.

## 4. Remettre un autre firmware

Même procédure (étape 2) avec le fichier voulu. Pour modifier le firmware et le recompiler : `kit_wifi/DEVELOPPER.md`. Une démo ST qui met à jour le firmware du
module Wi-Fi lui-même n'est pas concernée par ce guide.
