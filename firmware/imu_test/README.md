# Test de l'IMU STEVAL-MKI227KA sur STM32N6570-DK

**Date :** 2026-12-08
**Statut :** IMU fonctionnelle, autotest réussi sur les 6 axes. Essai court, sur une seule carte.

L'IMU (puce LSM6DSV16X) avait reçu du 5 V par erreur, alors que sa limite absolue est de 4,8 V. Ce test vérifie qu'elle fonctionne encore.

## Contenu

| Fichier | Rôle |
|---|---|
| `main.c` | Programme de test, remplace temporairement `firmware/camera_imx335/FSBL/Src/main.c` |
| `cablage_imu.png` | Schéma de branchement |
| `mesures_imu_repos.txt` | Sortie série complète : recherche, identifiants, autotest, repos |
| `mesures_imu_mouvement.csv` | 60 s de mesures en mouvement |
| `analyse_imu.py` | Calcul de l'inclinaison sur PC, sans bibliothèque à installer |
| `courbe_imu.png` | Courbes de l'enregistrement en mouvement |

## Branchement

![Branchement](cablage_imu.png)

| IMU (broche) | STM32N6570-DK | Rôle |
|---|---|---|
| 1 VDD, 2 VDDIO | CN8 broche 4, +3V3 | Alimentation |
| 13 GND | CN8 broche 6, GND | Masse |
| 19 CS | CN8 broche 4, +3V3 | Choisit l'I²C |
| 20 SCL | CN12 broche 10, D15 (PH9) | Horloge I²C |
| 21 SDA | CN12 broche 9, D14 (PC1) | Données I²C |
| 22 SDO/SA0 | CN8 broche 4, +3V3 | Donne l'adresse 0x6B |

- **Jamais de 5 V.** Le +5V est juste à côté du +3V3 sur CN8.
- D15 est le trou du bout de CN12, du côté du connecteur caméra.
- CS est en broche **19** sur le schéma de ST. Le guide de la branche `module-IMU` indique la 23, qui n'est reliée à rien.
- SA0 doit être à 3,3 V : l'adresse 0x6A est déjà prise par l'IMU du module caméra MB1854, qui sert ici de témoin.

## Utilisation

1. Sauvegarder `firmware/camera_imx335/FSBL/Src/main.c`, puis le remplacer par ce `main.c`. Ne pas valider ce remplacement dans Git : il désactive la caméra et l'écran.
2. Interrupteur BOOT1 en position 1-3 (mode développement), module caméra branché.
3. Compiler et lancer en Debug. Les avertissements « defined but not used » viennent des fonctions caméra et lidar, inutilisées ici.
4. Lire le port série du ST-LINK à 115200 bauds, 8N1, ou la variable `g_imu` dans Live Expressions.
5. Le bouton USER1 relance le test. Garder la carte immobile pendant l'autotest.

Ensuite, remettre le `main.c` d'origine.

## Résultats

| Contrôle | Mesuré | Attendu |
|---|---|---|
| WHO_AM_I du témoin, 0x6A | 0x6A | 0x6A |
| WHO_AM_I de l'IMU externe, 0x6B | 0x70 | 0x70 |
| Autotest accéléromètre X, Y, Z | 321, 364, 223 mg | 50 à 1700 mg |
| Autotest gyroscope X, Y, Z | 386, 399, 378 dps | 150 à 700 dps |
| Accélération totale au repos | 1016 mg | environ 1000 mg |
| Rotation au repos X, Y, Z | -280, 0, 0 mdps | environ 0 |

![Courbes](courbe_imu.png)

| Position | Accélération X, Y, Z (mg) | Angle accéléromètre | Angle gyroscope |
|---|---|---|---|
| À plat | 14, 1, 1013 | 0,0° | 0,0° |
| Sur la tranche | 995, -4, 95 | 83,8° | 86,9° |
| À l'envers | 56, -49, -980 | 174,9° | 174,8° |
| Retour à plat | 17, 2, 1013 | 0,2° | 4,1° |

1518 mesures en 60,7 s, une toutes les 40 ms. Écart entre les deux angles : médian 3,3°, maximal 22,4° pendant les gestes brusques.

## Limites

- Essai court, à température ambiante, sur une seule carte. Un effet du 5 V sur la durée de vie n'est pas exclu.
- L'inclinaison est calculée sur PC après l'enregistrement, pas sur la STM32.
- Le gyroscope seul dérive : environ 4° après 60 s. Il est lu à 25 Hz, alors que le capteur mesure à 120 Hz.
- La rotation autour de la verticale n'est pas vérifiée, car l'accéléromètre ne la voit pas.
- Pas encore de fusion des capteurs, ni de synchronisation avec la caméra ou le lidar.

## Sources

- Brochage de la carte IMU : ST, DB4862, figure 4.
- Registres, limites et autotest : ST, DS13510 Rev 3.
- Connecteurs de la STM32N6570-DK : ST, UM3300 Rev 1, tableau 16.
- Séquence d'autotest : exemple `lsm6dsv16x_self_test.c` de ST (STMems_Standard_C_drivers).
