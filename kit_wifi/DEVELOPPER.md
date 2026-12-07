# Kit Wi-Fi Scan3D : modifier et recompiler le firmware

Pour seulement flasher et utiliser le kit : [`../GUIDE_FLASHER.md`](../GUIDE_FLASHER.md).

## Ce que fait le firmware

- Le kit crée le Wi-Fi **Scan3D-DK** : point d'accès WPA2, canal 6, IP du kit `10.19.96.1`.
- Il trouve le PC connecté grâce à un code secret, puis ouvre une connexion TCP vers lui (port 5002).
- Il envoie 30 trames lidar **simulées** par seconde (54×42 zones, 4 octets par zone, environ 9 Ko par trame).
- Il envoie une photo de la caméra IMX335 sur appui long (0,8 s) sur USER1.
- L'écran affiche l'image de la caméra en plein écran, avec un bandeau d'état en bas. Un appui court sur USER1 ouvre les menus Connexion et Caméra.
- En cas d'échec d'envoi, il se reconnecte. Si le PC reste introuvable 30 s alors qu'un ordinateur est connecté au Wi-Fi, il redémarre. Il ne redémarre pas tant qu'aucun ordinateur n'est connecté.

Le firmware du module Wi-Fi (2.0.89) n'est pas modifié.

## Fichiers

| Fichier | Rôle |
|---|---|
| `firmware/scan3d_demo.c/.h` | Logique : point d'accès, découverte, TCP, trames, photo, bouton. Lancée par `Scan3D_Start()` dans `main_app()`. |
| `firmware/s3d_decouverte.c/.h` | Découverte du PC : messages UDP, SHA-256, HMAC. Ne dépend ni de la HAL ni du Wi-Fi. |
| `firmware/lcd_status.c/.h` | Écran : fond plein écran, bandeau, menus. |
| `firmware/scan3d_camera.h`, `scan3d_camera_imx335.c` | Caméra IMX335 vers le fond d'écran (pipe DCMIPP 800×480 RGB565 à `0x34200000`). |
| `firmware/s3d_boite_noire.c/.h` | Boîte noire : cause d’un plantage gardée dans les registres TAMP, écrite sur la console au démarrage suivant. |
| `firmware/stm32n6570_discovery_conf.h` | Configuration BSP : adresses des framebuffers. |
| `firmware/wifi_secrets_demo.h` | Valeurs **de démo, publiques** : Wi-Fi, mot de passe, code secret. |
| `firmware/wifi_secrets_template.h` | Modèle pour vos propres valeurs : copier hors du dépôt, ne jamais committer. |
| `firmware_pret/scan3d_kit-trusted.bin` | Firmware compilé et signé avec les valeurs de démo. |
| `outils/port_STM32N6570-DK.py` | Porte le projet ST `ST67W6X_CLI` (NUCLEO-N657X0-Q) au DK (`ST67W6X_CLI_DK.patch` : le diff obtenu). |
| `outils/creer_projet_scan3d.py` | Crée le projet `ST67W6X_Scan3D_Cam_DK` à partir du projet porté. |
| `pc/recepteur_scan3d.py`, `pc/interface_scan3d.py` | Récepteur (découverte, trames, photos) et interface web `http://127.0.0.1:8080`. |
| `pc/creer_icone.sh` | Mac : crée l'application « Scan3D » sur le Bureau. |
| `pc/test_decouverte.sh` | Test sur PC, sans la carte, du code de découverte C contre le récepteur Python. |

## Compiler

```bash
git clone https://github.com/STMicroelectronics/x-cube-st67w61   # v1.3.0
cd x-cube-st67w61
python3 <dépôt>/kit_wifi/outils/port_STM32N6570-DK.py Projects/NUCLEO-N657X0-Q/Applications/ST67W6X/ST67W6X_CLI
python3 <dépôt>/kit_wifi/outils/creer_projet_scan3d.py . <dépôt>/kit_wifi/firmware/wifi_secrets_demo.h
```

Pour un autre Wi-Fi ou un autre code, passer à la place une copie remplie de `wifi_secrets_template.h`, gardée hors du dépôt. Le récepteur prend alors `--secret "<code>"` ou `--secrets <fichier>`.

Compiler ensuite dans STM32CubeIDE (2.2.0) le projet `ST67W6X_Scan3D_Cam_FSBL`, en Release. Puis signer :

```bash
STM32_SigningTool_CLI -bin ST67W6X_Scan3D_Cam_FSBL.bin -nk -of 0x80000000 -t fsbl -o scan3d-trusted.bin -hv 2.3 --align
```

Flasher `scan3d-trusted.bin` comme dans le guide, à `0x70000000`. Après BOOT1 sur H, un simple RESET ne suffit pas : il faut couper l'USB. Sinon on obtient `DEV_AP_ACCESS_ERROR`.

## Découverte du PC (UDP 5003)

| Sens | Message | Contenu |
|---|---|---|
| PC vers kit, toutes les 2 s tant que le flux ne tourne pas | `S3DB` + port TCP | balise, envoyée directement à `10.19.96.1` |
| kit vers PC | `S3DQ` + nonce (16 octets) | question |
| PC vers kit | `S3DA` + port + preuve | preuve = HMAC-SHA256(code, `S3DA` + nonce + port), tronquée à 16 octets |
| kit vers PC | connexion TCP 5002 | seulement si la preuve est bonne |

Les trames passent en clair sur le Wi-Fi WPA2 du kit. Avec le pilote W6X 1.3.0, une socket UDP liée n'émet que vers un pair qui lui a déjà écrit : c'est pour cela que le PC parle en premier. `SCAN3D_PC_IP` dans le fichier de secrets donne une IP fixe en secours.

## Mémoire et broches

- **Framebuffers** en AXISRAM3-6 : couche 0 (RGB565) à `0x34200000`, couche 1 (ARGB4444) à `0x342C0000`, 768 000 octets chacune. Si l'IA ou le NPU ont besoin de cette RAM, déplacer les couches en PSRAM (`LCD_LAYER_*_ADDRESS`).
- **Écran** (interne au DK) : PA0 PA1 PA2 PA7 PA8 PA15, PB2 PB4 PB11-PB15, PD8 PD9 PD15, PE1 PE11, PG0 PG1 PG6 PG8 PG11-PG13, PH3 PH4 PH6, PQ3 PQ4 PQ6. PB4 et PA15 (JTAG) étant pris, on débogue en SWD seulement.
- **Wi-Fi (carte A)** : SPI5 sur PA3, PG2, PH8 et PE15 ; SPI_RDY sur D2 (PD0) ; CHIP_EN sur D7 (PD6). Le bouton USER1 est sur PC13. Aucun conflit avec l'écran.
- **Console** : ST-LINK VCP à 921600 bauds. Commandes : `s3d_cadence <ms>`, `s3d_bloc <octets>`, `s3d_motif 0/1/2`, `s3d_ecran 0/1`.

## Limites connues

- Les envois se font par blocs de 1 520 octets au plus. Au-delà, des trames entières arrivaient à zéro.
- Une erreur SPI entre le STM32 et le module, ou un « Timeout waiting for tx », coupe l'envoi. La reconnexion échoue alors souvent, et la coupure dure environ 45 s, jusqu'au redémarrage. Cause probable : la fiche du câble ST-LINK appuie sur la carte Wi-Fi. Sur batterie seule (USB1, JP2 sur 3-4), on a mesuré 34 min avec une seule reconnexion.
- Débrancher le câble ST-LINK pendant que le kit tourne bloque le kit.
