# Test du lidar et de l'IMU par fils sur STM32N6570-DK

**Date :** 2026-12-08
**Statut :** lidar et IMU fonctionnels ensemble sur le même bus I²C. Justesse des distances pas encore vérifiée.

Le lidar STEVAL-VL53L9 (VL53L9CX) et l'IMU STEVAL-MKI227KA (LSM6DSV16X) sont posés sur une plaque d'essai et reliés à la carte par des fils.

![Montage](montage.jpg)

Photo prise avant le branchement des deux fils d'alimentation, 3V3 et GND.

## Quatre programmes

| Programme | Contenu | Cadence |
|---|---|---|
| `imu` | IMU seule : identifiant, autotest, mesures | 25 mesures/s |
| `lidar` | Lidar seul : détection, démarrage, images 54 × 42 | 1,94 image/s |
| `lidar_imu` | Les deux : une mesure IMU avant chaque image | 1,94 image/s et 1,94 mesure/s |
| `scan` | Les deux, pour scanner une pièce : IMU lue par sa mémoire interne, avec l'orientation | 1,7 image/s et 120 mesures/s |

Les quatre partagent le même code : `imu.c` et `lidar.c` sont indépendants, et `main.c` utilise l'un, l'autre ou les deux. Le programme d'origine du test de l'IMU reste dans [`../imu_test`](../imu_test).

## Contenu

| Fichier | Rôle |
|---|---|
| `Src/main.c` | Déroulement du test, port série |
| `Src/imu.c` | IMU |
| `Src/lidar.c` | Lidar : démarrage, lecture et étalonnage des images |
| `Src/bus_i2c1.c` | Bus I²C et horloge AP CLK du lidar |
| `Src/vl53l9_platform_n6.c`, `Src/vl53l9_device.c` | Liaison entre le pilote ST et la STM32N6 |
| `ST/` | Pilote et étalonnage du lidar, paquet ST X-CUBE-53L9A1 v1.1.0 |
| `compiler.sh`, `charger.sh`, `capture.ps1` | Compilation, chargement, enregistrement du port série |
| `mesures_imu.txt`, `mesures_lidar.txt`, `mesures_lidar_imu.txt` | Sortie série des trois programmes, capteurs immobiles |
| `mesures_portrait.txt` | Enregistrement de l'image de profondeur |
| `analyse_lidar.py` | Statistiques et image de profondeur, sans bibliothèque à installer |

## Branchement

![Câblage](cablage.jpg)

| STM32N6570-DK | Ligne de la plaque | Lidar | IMU |
|---|---|---|---|
| CN8, +3V3 | Rail rouge | 3V3 (ligne 1) | VDD (24), VDDIO (23), SDO/SA0 (22), CS (19) |
| CN8, GND | Rail noir | GND (ligne 8) | GND (13) |
| D14 (PC1) | 21, puis pont vers 7 | SDA | SDA |
| D15 (PH9) | 20, puis pont vers 6 | SCL | SCL |
| D9 (PE14) | 5 | AP CLK, 12,5 MHz | |
| D7 (PD6) | 4 | XSHUT, allume le lidar | |
| D4 (PH5) | 3 | INTR, image prête | |
| Rien | 2 | SYNC IN | |

- **Jamais de 5 V.** Le 5V est juste à côté du 3V3 sur CN8.
- Cavalier J3 de la carte lidar sur **3V3**.
- AP CLK est obligatoire : l'oscillateur de la carte lidar est désactivé d'origine (R25 montée).
- Les rails de la plaque sont coupés au milieu : deux petits ponts les relient.
- Couper l'alimentation avant de toucher aux fils.

Le module caméra est branché par sa nappe, et ses composants sont sur le même bus. Son capteur de distance répond à 0x29 comme le lidar : le programme l'éteint avant de commencer.

| Adresse | Composant |
|---|---|
| 0x1A, 0x6A | Module caméra : capteur d'image et IMU |
| 0x29 | Lidar |
| 0x55, 0x5D | Mémoire de la carte lidar |
| 0x6B | IMU externe |

## Utilisation

Il faut STM32CubeIDE, STM32CubeProgrammer et Git Bash. Le code utilise les bibliothèques de `../camera_imx335`, sans modifier ce projet.

1. Interrupteur BOOT1 en position 1-3 (mode développement), module caméra branché.
2. Dans Git Bash, depuis ce dossier :

```bash
./compiler.sh                      # les quatre programmes, ou ./compiler.sh lidar
./charger.sh lidar_imu 60 COM3     # programme, durée en secondes, port série
py analyse_lidar.py build/sortie_lidar_imu.txt build/image.png
```

Le programme est chargé en RAM : il disparaît quand l'alimentation est coupée. Le bouton USER1 relance le test. Pour lire le port série avec un autre logiciel : 921600 bauds, 8N1.

| Ligne | Contenu |
|---|---|
| `I` | temps (ms) ; accélération X, Y, Z (mg) ; rotation X, Y, Z (mdps) |
| `L` | temps ; numéro ; température ; erreur ; distance au centre ; zones valides ; min ; max (mm) ; lecture (ms) ; période (ms) ; étalonnage (µs) ; erreurs I²C |
| `C` | numéro ; 54 ; 42 ; puis les 2268 distances (mm), 0 = zone invalide |
| `E` (scan) | numéro de l'image ; déclenchement ; image prête (ms) |
| `F` (scan) | temps (ms) ; horloge de l'IMU ; nombre de mots ; débordement ; mémoire de l'IMU en hexadécimal |

Le programme `scan` s'utilise avec [`../../scan_3d`](../../scan_3d), qui assemble la pièce en 3D.

## Résultats

Les programmes `imu`, `lidar` et `lidar_imu` ont été lancés sur la carte le 2026-12-08, capteurs immobiles.

| Contrôle | Mesuré |
|---|---|
| Lidar à 0x29 | Absent avec XSHUT à 0, présent avec XSHUT à 1 |
| Identifiant du lidar | 0x53334C39 |
| Démarrage du lidar | 897 ms |
| Identifiant de l'IMU | 0x70, attendu 0x70 |
| Autotest accéléromètre X, Y, Z | 321, 365, 224 mg (attendu 50 à 1700) |
| Autotest gyroscope X, Y, Z | 386, 399, 378 dps (attendu 150 à 700) |
| Accélération totale au repos | 1014 mg |

| Lidar et IMU ensemble | Bus à 100 kHz | Bus à 400 kHz |
|---|---|---|
| Lecture d'une image (14 842 octets) | 1244 ms | 360 ms |
| Période entre deux images | 1402 ms | 515 ms |
| Cadence | 0,71 image/s | 1,94 image/s |

97 images de suite, aucune perdue, aucune erreur I²C. Au centre, à 400 kHz : 1711 mm en moyenne, écart-type 3,6 mm sur 86 images.

### Image de profondeur

Enregistrement du 2026-12-09 avec le programme `lidar` : une personne assise devant le capteur.

![Image de profondeur](profondeur.png)

Chaque carré est une distance mesurée par le lidar. Plus il est clair, plus il est proche.

- La tête est à environ 60 cm, le fond entre 1,7 et 3,5 m.
- Sur le zoom, le relief du visage est visible : le milieu est environ 5 cm plus proche que les bords.
- En bas à droite, un objet plat est à environ 22 cm.

Médiane de 18 images à 400 kHz, soit environ 9 s, dans `mesures_portrait.txt`.

## Limites

- Ces essais mesurent la stabilité, pas la justesse. Une première comparaison à un mètre, sur une pièce assemblée, est dans [`../../scan_3d`](../../scan_3d).
- Le filtre temporel de la bibliothèque ST est coupé par défaut dans cette version (`VL53L9_TRANSFORM_LIGHT`).
- 1,94 image/s est la limite de ce montage, pas celle du capteur : la lecture I²C prend 360 ms, et l'envoi au PC environ 135 ms.
- Dans `lidar_imu`, l'IMU n'est lue qu'une fois par image. C'est trop lent pour suivre un mouvement.
- Pas encore de synchronisation précise entre le lidar, l'IMU et la caméra.
- Le passage du lidar en I3C, plus rapide, utilise les mêmes broches D14 et D15. Il n'est pas testé.

## Sources

- `bus_i2c1`, `vl53l9_platform_n6.c`, `vl53l9_device.c` et l'horloge AP CLK : branche `module_LIDAR`, dossier `test_lidar_imu_DK`. Adaptations : compteur d'erreurs lisible par `main.c`, délai de lecture allongé.
- `ST/` : paquet X-CUBE-53L9A1 v1.1.0, réduit aux fichiers utiles. Seule modification : trois délais de démarrage allongés dans `vl53l9.c`, car l'I²C est plus lent que l'I3C prévu par ST. Licences : `ST/Package_license.html` et fichiers `LICENSE.txt`. L'étalonnage (SLA0111) ne peut être utilisé qu'avec des capteurs optiques de ST.
- Connecteurs de la STM32N6570-DK : ST, UM3300.
- Registres et autotest de l'IMU : ST, DS13510 Rev 3.
