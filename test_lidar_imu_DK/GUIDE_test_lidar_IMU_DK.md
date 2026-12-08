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

- **Bus partagé avec la caméra.** Dans le BSP de ST, la caméra IMX335 est pilotée par l'I2C1 du kit (PH9/PC1), c'est-à-dire les mêmes broches que D14/D15. Les tests tournent avant la démo, donc sans conflit. Quand le lidar tournera en même temps que la caméra, il faudra un seul pilote pour ce bus (ou un verrou). En I3C, il faudra aussi vérifier que l'IMX335 le supporte.
- **Version N6 de ST.** ST a indiqué en août 2026 qu'un driver I3C pour le STM32N6570-DK est en cours. S'il sort, il pourra remplacer ce portage.
