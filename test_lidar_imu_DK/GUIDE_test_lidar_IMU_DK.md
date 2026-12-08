# Tester le câblage du lidar et de l'IMU sur le STM32N6570-DK

Montage : carte Wi-Fi X-NUCLEO-67W61M1 enfichée sur l'Arduino du kit, caméra IMX335 sur sa nappe, lidar STEVAL-VL53L9 et IMU STEVAL-MKI227KA en fils sur une petite breadboard.

Ce test vérifie le **câblage** (alimentation, bus, XSHUT) et lit l'IMU. Il ne fait pas encore mesurer le lidar : pour ça, il faut le driver ST, qui charge le firmware dans le capteur (voir §5).

## 1. Câblage

Cavalier **J3 du lidar sur 3V3** (entrées-sorties côté kit en 3,3 V).

Sur la breadboard, 4 lignes communes : **3V3, GND, SDA, SCL**.

| Ligne / signal | Kit (connecteurs du dessus de la carte Wi-Fi) | Lidar (barrette J2) | IMU (DIL24) |
|---|---|---|---|
| 3V3 | 3V3 | P3V3 | VDD (1), VDDIO (2), CS (23) |
| GND | GND | GND | GND (13), SDO/SA0 (22) |
| SCL | **D15** (PH9) | SCL | SCL (20) |
| SDA | **D14** (PC1) | SDA | SDA (21) |
| XSHUT | **D7** (PD6) | XSHUT | — |
| INTR | **D4** (PH5) | INTR | — |
| — | rien | SYNC IN, AP CLK | INT1, INT2 |

- Pas de résistances de pull-up à ajouter : le kit a déjà 1,5 kΩ sur D14/D15.
- D3, D5, D6, D8 et D10 à D13 sont pris par la carte Wi-Fi : ne pas s'en servir.
- Le lidar n'a **aucune LED** : c'est normal qu'il n'y ait rien d'allumé.

Contrôle au multimètre avant de flasher, par rapport à GND : P3V3 ≈ 3,3 V, et en sortie des régulateurs U5, U6, U7 du lidar ≈ 2,8 V, 1,8 V, 1,2 V.

## 2. Ajouter les tests au projet du kit

Les tests s'ajoutent au projet `ST67W6X_Scan3D_Cam_DK` (celui de la démo caméra, créé par `../test_wifi_67W61M1/demo_scan3d_camera/creer_projet_scan3d.py`). Ils tournent au démarrage, puis la démo Wi-Fi démarre normalement.

```bash
# test de câblage seul
python3 ajouter_test_capteurs.py <x-cube-st67w61>/Projects/.../ST67W6X_Scan3D_Cam_DK
# test de câblage + essai du lidar avec le driver ST (paquet X-CUBE-53L9A1 téléchargé sur st.com)
python3 ajouter_test_capteurs.py <x-cube-st67w61>/Projects/.../ST67W6X_Scan3D_Cam_DK ~/Documents/GitHub/3Dscan2A/STM32CubeExpansion_53L9A1_V1.1.0
```

Puis, dans STM32CubeIDE : clic droit sur le projet > **Refresh**, compiler en Release, signer et flasher comme d'habitude (`ST67W6X_Scan3D_Cam_FSBL-trusted.bin` à `0x70000000`).

Ce que fait le script :

- il copie `firmware/bus_i2c1.c/.h` et `firmware/capteurs_test.c/.h` ;
- avec le paquet ST, il copie aussi le driver ST (`vl53l9.c/.h`, `vl53l9_patch.h`, `vl53l9_utils.c/.h`…) et nos fichiers `firmware/lidar/` ;
- il active le module HAL I2C, ajoute les fichiers au projet et appelle `Capteurs_Test()`, puis `Lidar_Test(10)`, avant `Scan3D_Start()` dans `main_app.c`.

On peut le relancer sans risque. Les fichiers ST sont pris dans ton paquet : ils ne sont pas copiés dans le dossier du projet.

## 3. Lire le résultat

Console série du ST-LINK à **921600 bauds**, 8N1 (comme pour la démo Wi-Fi), puis bouton RESET. Sortie attendue :

```
Capteurs: === test cablage lidar + IMU (I2C1 D14/D15, XSHUT D7, INTR D4) ===
Capteurs: horloge I2C1 ... Hz, TIMINGR 0x........
Capteurs: scan I2C1 (XSHUT a 0, lidar arrete)
Capteurs:   0x6A <- IMU LSM6DSV16X
Capteurs:   ...                       (autres puces du kit éventuelles)
Capteurs: scan I2C1 (XSHUT a 1, lidar demarre)
Capteurs:   0x29 <- lidar VL53L9CX
Capteurs:   0x6A <- IMU LSM6DSV16X
Capteurs: IMU WHO_AM_I = 0x70, OK
Capteurs: IMU accel mg  x    12  y   -25  z  1003  |a| 1003
...
Capteurs: --- bilan ---
Capteurs: lidar repond a 0x29 ........ OK
Capteurs: lidar s'eteint par XSHUT ... OK
Capteurs: IMU repond ................. OK
Capteurs: IMU WHO_AM_I 0x70 .......... OK
Capteurs: IMU mesure 1 g au repos .... OK
```

## 4. Dépannage

| Symptôme | À vérifier |
|---|---|
| « aucun peripherique » | SDA et SCL inversés, fils sur D14/D15 débranchés |
| L'IMU répond, pas le lidar | P3V3 et GND du lidar, cavalier J3 sur 3V3, XSHUT bien sur D7 |
| Lidar présent même avec XSHUT à 0 | XSHUT n'est pas sur D7 (ou fil débranché) |
| IMU à 0x6B au lieu de 0x6A | SDO/SA0 n'est pas à GND : ça marche quand même |
| IMU absente | CS pas à 3V3, VDD/VDDIO non alimentés, barrettes mal soudées |
| Le kit redémarre en boucle | le 3V3 de l'Arduino est trop chargé (lidar + Wi-Fi) |

## 5. Essai du lidar (driver ST)

`Lidar_Test(10)` redémarre le capteur par XSHUT, charge son firmware, lit 10 trames 54 × 42 et les affiche. Sortie attendue :

```
Lidar: === essai VL53L9CX en I2C (D14/D15, XSHUT D7, INTR D4) ===
I2C1: 400000 Hz demandes, horloge ... Hz, TIMINGR 0x........
Lidar: identifiant 0x........
Lidar: firmware charge et demarre en ... ms
Lidar: profil 1, 54 x 42 zones, trame brute 14842 octets, I2C 400000 Hz
Lidar: trame 1  54x42  temp ..  statut 0  erreur 0x0000 | centre 512 | min .. max .. (.. zones sans drapeau) | lecture ... ms
...
Lidar: 10 trames en .... ms, soit 2.x trames/s. Essai OK.
```

- Les distances sont **brutes**, avant l'étalonnage fait par la bibliothèque de post-traitement de ST (`vl53l9-transform-c`, pas encore intégrée). Ce qui compte pour cet essai : les trames arrivent, et la valeur du centre change quand on approche la main.
- En cas d'échec, la ligne `Lidar: ECHEC etape N` dit où ça bloque : 2 = le capteur ne répond pas (câblage, voir §4), 3 = firmware (alimentation, horloge), 7 = pas de trame (fil INTR ou mesure).
- Débit attendu : environ 2 trames/s à 400 kHz. C'est normal en I2C. Le passage en I3C ne change que `vl53l9_platform_n6.c`.

Ce qui a été adapté par rapport à l'exemple ST pour NUCLEO-H563ZI :

| Fichier ST | Remplacé par | Changement |
|---|---|---|
| `vl53l9_platform.c` + `platform_utils.c` | `lidar/vl53l9_platform_n6.c` | I2C au lieu d'I3C, INTR lue sans interruption (pas de conflit avec les EXTI de la démo Wi-Fi) |
| `vl53l9_device.c` | `lidar/vl53l9_device.c` | Bus I2C1, XSHUT PD6, INTR PH5, horloge 12 MHz |
| `vl53l9_app.c` | `lidar/lidar_test.c` | Lecture synchrone, sans post-traitement, 10 trames |

Pour la carte fille A : XSHUT sur D8 (`GPIOE`, `GPIO_PIN_7`) et horloge 24 MHz, dans `lidar_test.h`.

## 6. Points à surveiller

- **Bus partagé avec la caméra.** La caméra IMX335 est pilotée par l'I2C1 du kit (PH9/PC1), c'est-à-dire les mêmes broches que D14/D15. En I3C, le lidar ne peut pas partager ce bus avec le module caméra : voir §7, où il passe sur son propre bus.
- **Version N6 de ST.** ST a indiqué en août 2026 qu'un driver I3C pour le STM32N6570-DK est en cours. S'il sort, il pourra remplacer ce portage.

## 7. Lidar en I3C avec la caméra : deux bus (STMod+)

Résultat validé le 8 décembre 2026 : le lidar en I3C à 12,5 MHz, environ 30 trames/s (le maximum du capteur), la caméra à 30 images/s, le Wi-Fi vers le site, et une carte de profondeur 2D du lidar incrustée sur l'image de la caméra.

### Pourquoi deux bus

- Sur D14/D15 en I3C (bus I3C1, celui de la caméra), le lidar marche **sans** le module caméra, jusqu'à environ 5 MHz sur des fils.
- **Avec** le module caméra branché, les lectures I3C échouent (erreur 0x11 : SDA n'a pas le niveau attendu) : le module caméra charge ou perturbe la ligne quand c'est le lidar qui la pilote. Les écritures passent, les lectures non.
- Le STM32N6 a un deuxième contrôleur, **I3C2**. Ses seules broches libres sur le DK (ni écran, ni carte Wi-Fi, ni console USB) sont **PH7** et **PC11**, sorties sur le connecteur **STMod+**.
  - A1 (PA9) et A5 (PB10) sont aussi des broches I3C2, mais elles servent à l'écran.
  - PE5/PE6 (I3C1) servent à la console USB, et PH8 (D12) à la carte Wi-Fi.

### Branchement

Carte **hors tension** (USB débranchée). Seuls SCL et SDA changent de place :

| Signal du lidar | Avant (I2C) | Maintenant (I3C2) |
|---|---|---|
| SCL | D15 (PH9) | **STMod+ broche 8** (PH7) |
| SDA | D14 (PC1) | **STMod+ broche 11** (PC11) |
| GND | GND | GND, sans changement (ou STMod+ broche 5 ou 16) |
| XSHUT | D7 (PD6) | D7, sans changement |
| INTR | D4 (PH5) | D4, sans changement |
| AP CLK | D9 (PE14) | D9, sans changement (12,5 MHz, TIM1_CH4) |
| 3V3 | 3V3 | 3V3, sans changement |

- Numérotation du STMod+ : les broches 1 à 10 forment une rangée, 11 à 20 l'autre. La broche 11 est **en face de la broche 1**, la broche 8 est sur la rangée de la broche 1.
- **Attention : les broches 6 et 15 sont du +5 V.** Recompter depuis la broche 1 avant de brancher.
- Plus aucun fil du lidar sur D14/D15 : la caméra les garde pour elle.
- Pas de résistances de tirage à ajouter : le firmware active celles du STM32 sur PH7/PC11.
- Le module caméra reste branché sur son connecteur, comme d'habitude.

### Firmware

```
python3 ajouter_test_capteurs.py <projet ST67W6X_Scan3D_Cam_DK> <STM32CubeExpansion_53L9A1_V1.1.0> --i3c
```

- `--i3c` met `LIDAR_BUS_I3C` à 1 dans `lidar_test.h`, copie `bus_i3c1.c/.h`, active le HAL I3C et les ajoute au projet.
- Le choix du bus est dans `firmware/lidar/bus_i3c1.h` :
  - `BUS_I3C_SEPARE 1` (par défaut) : lidar sur I3C2 (STMod+), caméra sur l'I2C1 de ST.
  - `BUS_I3C_SEPARE 0` : lidar sur D14/D15 (I3C1), **sans** module caméra. `I3C1_BUS_MIXTE 1` garde SCL haut 40 ns pour cohabiter avec des circuits I2C, mais ça ne suffit pas avec le module caméra.
- Au démarrage, `Lidar_Test` lit 10 trames à 1 MHz, puis monte par paliers (2,5 → 5 → 6,25 → 8,3 → 10 → 12,5 MHz). Il garde le dernier palier où 8 trames passent sans erreur.
- Le script modifie aussi la démo :
  - `scan3d_demo.c` : trames du vrai lidar envoyées en Wi-Fi, caméra démarrée aussi en I3C, le lidar attend que la caméra soit prête (4 s au plus) avant de lire en continu, une ligne de journal toutes les 100 trames.
  - Écran : avec la caméra, carte de profondeur 2D du lidar en haut à gauche (couche du bandeau). Sans caméra, nuage de points 3D en plein écran.
  - `scan3d_camera_imx335.c` : l'IMX335 reste sur l'I2C1 de ST quand le lidar a son propre bus.

### Ce que doit afficher la console

```
Lidar: === essai VL53L9CX en I3C (I3C2 sur STMod+ : SCL PH7 broche 8, SDA PC11 broche 11, XSHUT D7, INTR D4) ===
I3C1: ENTDAA : 1 capteur(s) adresse(s) (a partir de 0x52), statut 0, ...
Lidar: I3C adresse 0x52 : repond, identifiant 0x53334C39
Lidar: I3C 12500000 Hz : 8 trames OK, lecture 12 ms/trame
Lidar: vitesse I3C retenue 12500000 Hz
Scan3D: lidar en continu, camera prete
Camera: images ... perdues 0 erreurs 0 isp 0
```

(Les lignes « I3C1: » viennent du même code pour les deux contrôleurs.)

Pour lire la console pendant que le récepteur tient le port série :

```
curl -s http://127.0.0.1:8080/etat | python3 -c "import json,sys;[print(l) for l in json.load(sys.stdin)['lignes'] if any(k in l for k in ('Lidar','Camera','camera','I3C','SIMUL','ERROR','lidar en continu','envoyees'))]" | tail -40
```

### Pièges rencontrés

- **Vitesse retenue plus basse (2,5 MHz par exemple)** : un palier a échoué (faux contact, démarrage juste après le flash). Un RESET refait l'essai.
- **Tâches affamées** : à 30 trames/s, des attentes actives (`HAL_Delay`) dans la tâche lidar (priorité 18) empêchaient la caméra (14) et l'écran (12) de tourner. Les attentes passent par `vTaskDelay` une fois FreeRTOS lancé.
- **`vTaskDelay(1)` trop court** : il peut durer presque 0 ms. Le driver ST compte ses délais en nombre d'attentes de 1 ms (60 pour démarrer les mesures) : il abandonnait trop tôt (« ECHEC etape 6, code -5 »). Chaque attente dure maintenant au moins le temps demandé (+1 tick).
- **`IMX335_Init a échoué (-1)`** : la caméra s'initialisait pendant que le lidar lisait déjà à 30 trames/s. Le lidar attend maintenant la caméra.

