# Démo « Scanner 3D », version caméra : écran discret et découverte du PC

> **Pour flasher un kit et l'utiliser sans compiler (Mac et Windows) : [GUIDE_FLASHER.md](GUIDE_FLASHER.md).** Firmware prêt dans `firmware_pret/`, valeurs de démo dans `firmware/wifi_secrets_demo.h`.

Cette version part de la v7 (`../demo_scan3d/`, qui n'est pas modifiée). Le flux Wi-Fi est identique : 30 trames lidar simulées par seconde en TCP, envoi continu, blocs de 1 520 octets, relance du module en cas d'échec. Trois changements :

1. **Découverte du PC.** L'IP du PC n'est plus compilée. Le DK la trouve sur le réseau, et ne se connecte qu'à un PC qui connaît le code secret de `wifi_secrets.h`. Si l'IP du Mac change, il n'y a plus besoin de recompiler.
2. **Écran discret.** L'image occupe tout l'écran, avec une seule ligne en bas. Le bouton USER1 ouvre deux menus : Connexion et Caméra.
3. **Prise caméra.** Le fond d'écran est prévu pour l'image de la caméra IMX335. Le module caméra (code de Seb) s'y branche avec `scan3d_camera.h`. Tant qu'il n'est pas branché, le fond est la carte de profondeur simulée, agrandie en plein écran.

| Fichier | Rôle |
|---|---|
| `firmware/scan3d_demo.c/.h` | Logique de la démo : Wi-Fi, découverte, TCP, trames simulées, écran et bouton. Lancée par `Scan3D_Start()` dans `main_app()`. |
| `firmware/s3d_decouverte.c/.h` | Découverte du PC : messages UDP, SHA-256 et HMAC. Ne dépend ni de la HAL ni du Wi-Fi. |
| `firmware/lcd_status.c/.h` | Affichage : fond plein écran, bandeau, menus Connexion et Caméra. |
| `firmware/scan3d_camera.h` | **Prise caméra** : ce que le module caméra doit faire pour s'afficher. |
| `firmware/stm32n6570_discovery_conf.h` | Configuration BSP : adresses des framebuffers. |
| `firmware/wifi_secrets_template.h` | Modèle : à copier en `wifi_secrets.h`, qui n'est **jamais** versionné. |
| `creer_projet_scan3d.py` | Crée le projet `ST67W6X_Scan3D_Cam_DK` à partir de `ST67W6X_CLI_DK`. Il coexiste avec celui de la v7. |
| `pc/recepteur_scan3d.py` | Récepteur PC : répond à la découverte, puis reçoit et vérifie les trames. |
| `pc/test_decouverte.sh` | Test sur PC, sans la carte, du code de découverte du firmware contre le récepteur. |

## Construire et flasher

```bash
cd x-cube-st67w61      # v1.3.0, déjà porté au DK par port_STM32N6570-DK.py
cp <repo>/docs/test_wifi_DK/demo_scan3d_camera/firmware/wifi_secrets_template.h ~/wifi_secrets_cam.h
# remplir le mot de passe du réseau Scan3D-DK et SCAN3D_SECRET (au moins 8 caractères chacun)
python3 <repo>/docs/test_wifi_DK/demo_scan3d_camera/creer_projet_scan3d.py . ~/wifi_secrets_cam.h
```

Ensuite, compiler `Projects/.../ST67W6X_Scan3D_Cam_DK/STM32CubeIDE/FSBL`, dont le nom Eclipse est `ST67W6X_Scan3D_Cam_FSBL`, en Release. Signer et flasher comme pour la v7 : fichier `ST67W6X_Scan3D_Cam_FSBL-trusted.bin` à `0x70000000`, voir `../RESULTATS_test_wifi_DK.md`.

Côté PC, sur le même réseau :

```bash
python3 pc/recepteur_scan3d.py 5002 --secret "<le code de wifi_secrets.h>"
# ou : export SCAN3D_SECRET="<code>" ; python3 pc/recepteur_scan3d.py
```

Sur Mac, `zsh pc/creer_icone.sh` crée l'application « Scan3D » sur le Bureau : elle lance le récepteur
sans Terminal et ouvre l'interface (ou propose de l'arrêter s'il tourne). Au premier lancement, **autoriser
l'accès au réseau local** : sans cette autorisation macOS bloque les réponses du kit, qui ne trouve pas le Mac
(constaté avec le Terminal, qui n'avait pas l'autorisation). `pc/Scan3D.command` (double-clic) reste
utilisable si le Terminal a l'autorisation « Réseau local ».

Sur macOS, le pare-feu peut demander d'autoriser Python à recevoir des connexions. Il faut accepter, pour l'UDP 5003 comme pour le TCP 5002.

## Découverte du PC

Tout passe par le port UDP 5003, avec quatre messages :

| Sens | Message | Contenu |
|---|---|---|
| PC vers DK, toutes les 2 s (arrêt pendant le flux) | `S3DB` + port TCP | balise : envoyée en diffusion et, si le sous-réseau est privé et petit (/24 ou moins), en direct à chaque adresse |
| DK vers PC | `S3DQ` + nonce (16 octets) | la question, en direct au PC dont la balise est arrivée |
| PC vers DK | `S3DA` + port TCP + preuve (16 octets) | preuve = HMAC-SHA256(code, `S3DA` + nonce + port), tronquée |
| DK vers PC | connexion TCP | seulement si la preuve est bonne |

- **Sécurité.** Avoir le script ne suffit pas : sans le bon code, le DK refuse la réponse. Il affiche alors « Un PC repond avec un mauvais code secret ». Le nonce change à chaque recherche, donc rejouer une ancienne réponse ne marche pas. Il faut aussi déjà être sur le réseau Wi-Fi Scan3D-DK, créé par le kit et protégé en WPA2.
- **Limite.** Les trames lidar passent en clair. Quelqu'un connecté au même réseau peut les lire, comme avec la v7.
- **Pourquoi le Mac balaie.** Le DK ne diffuse rien : avec le pilote W6X 1.3.0, une socket UDP liée n'émet que vers un pair qui lui a déjà écrit. À l'essai, une balise diffusée n'a pas eu de réponse, une balise directe si. L'option `--dk IP` du récepteur ajoute une adresse précise.
- **Sockets.** `W6X_Net_Close` ne ferme pas une socket UDP en écoute : le firmware vide la socket puis appelle `W6X_Net_Shutdown`. Sans cela, il n'y avait plus de socket libre et la carte redémarrait au bout d'environ 75 s.
- **Balises collées.** Le pilote peut réunir plusieurs datagrammes en une seule lecture : le firmware redécoupe les messages avant de les analyser.
- **Secours.** Si la découverte ne marche pas sur un réseau, on peut revenir à l'IP fixe : il suffit de décommenter `SCAN3D_PC_IP` dans `wifi_secrets.h`.
- **Retrouver le PC.** Le DK cherche pendant 10 s, puis recommence. Si la connexion TCP échoue, il recherche à nouveau le PC, dont l'IP a pu changer.

## Écran

```
+--------------------------------------------------------------+
|                                         +------------------+ |
|                                         | CONNEXION    7 s | |
|          image plein écran              | Wi-Fi  connecte  | |
|   (caméra, ou carte lidar simulée)      | IP DK  10.62...  | |
|                                         | ...              | |
|                                         +------------------+ |
| o -52 dBm  2.21 Mb/s  29.8 t/s  Cam 30.0 i/s      USER:menus |
+--------------------------------------------------------------+
```

- **Bandeau, toujours visible.** Il montre une pastille Wi-Fi (verte si connecté, orange pendant la connexion, rouge en erreur), le RSSI, le débit, les trames/s et les images/s de la caméra. Tant que la liaison avec le PC n'est pas établie, le message en cours s'affiche à la place.
- **Bouton USER1 (B2, PC13).** Chaque appui fait passer du bandeau seul au menu Connexion, puis au menu Caméra, puis de nouveau au bandeau seul. Un menu se referme seul au bout de 10 s.
- **Menu Connexion.** Wi-Fi, SSID, IP du DK, RSSI, PC trouvé, état de la liaison, trames envoyées et sautées, débit, cadence, erreurs et reconnexions, temps depuis le démarrage.
- **Menu Caméra.** État, résolution, images/s, images perdues, erreurs CSI/DCMIPP, lumière (OK ou faible). L'exposition et le gain n'y sont pas affichés.

Le bouton est lu toutes les 20 ms par une tâche à part, sans interruption, avec anti-rebond et pull-down sur PC13. Le `USER_BUTTON` du projet CLI est sur PE7, une broche Arduino (D8) qui n'a pas de bouton sur le DK, et il n'est pas utilisé.

## Brancher la caméra

Tout est dans `firmware/scan3d_camera.h`. En résumé, le module caméra doit :

1. écrire ses images RGB565 800×480 à `Scan3D_CameraFond()` (`0x34200000`), ce que fait déjà le pipe 1 de Seb ;
2. appeler `Scan3D_CameraBranchee(800, 480)` une fois le flux lancé ;
3. incrémenter `s3d_camera.images` à chaque image, et remplir `perdues`, `erreurs` et `lumiere`.

Les contraintes du projet Wi-Fi (priorités, interruptions, horloges, temps HAL) sont listées dans le même fichier. Elles sont à voir avec Seb, qui adapte son module.

## Mémoire et broches

Rien ne change par rapport à la v7 : framebuffers en AXISRAM3-6, mêmes broches d'écran (voir `../demo_scan3d/README.md`). On ajoute seulement PC13 (bouton USER1), qui n'entre en conflit ni avec la carte A ni avec l'écran.

## État de validation (01/12/2026)

- **Testé sur PC.** `sh pc/test_decouverte.sh` : SHA-256 et HMAC comparés à Python, bon code accepté, mauvais code refusé. Les trois essais passent.
- **Compilé.** STM32CubeIDE 2.2.0 en ligne de commande, x-cube-st67w61 v1.3.0, Release : 0 erreur, 0 avertissement.
- **Réseau (02/12).** Le kit crée son propre Wi-Fi « Scan3D-DK » (point d'accès, WPA2, canal 6) : le Mac s'y connecte, sans box ni partage. Mesuré au même endroit : environ 88 trames/s régulières et 0 trame abîmée, contre environ 31 trames/s en rafales via le partage d'un iPhone. Alimenter le kit par USB1 (capuchon JP2 sur 3-4) pour que la fiche du câble ST-LINK ne gêne pas la carte Wi-Fi ; capuchon sur 1-2 pour flasher.
- **Essayé sur la carte (partage iPhone, 172.20.10.0/28, avant le point d'accès).** Le DK trouve le Mac sans IP compilée et le flux démarre : environ 24 à 29 trames/s, 1,75 à 2,1 Mbit/s. Le bouton USER1 compte tous les appuis depuis que PC13 est en pull-down, comme dans le BSP ST (avant, un seul appui était vu).

### Défauts ouverts

1. **Gel du firmware.** Au premier essai, toute la carte s'est figée après environ 325 s (7 842 trames, 0 désalignement), console muette. Cause inconnue. Un chien de garde matériel (IWDG, 8 s) a été ajouté : il doit redémarrer la carte, mais n'enlève pas la cause et n'a pas été vu agir. Le module Wi-Fi est coupé 200 ms à chaque démarrage (`main_app.c`).
2. **Trames abîmées.** Ensuite, environ une fois par minute, une trame a été perdue par désalignement (9 092 octets jetés, dont environ 1 520 nuls). Cause inconnue.

Pas encore testé : plus de 5 min 25 s d'affilée, batterie, changement d'IP pendant le flux, mauvais code secret sur la carte.

## Commandes console de diagnostic (921600 bauds)

Ce sont les mêmes que pour la v7 : `s3d_ecran 0/1`, `s3d_bloc <octets>`, `s3d_cadence <ms>`, `s3d_motif 0/1/2`.
