# 3Dscan2A — branche `Note-de-Seb`

Projet de 2ᵉ année ENSEA : un scanner 3D portable de pièce, construit autour d'une carte **STM32N6570-DK**, d'une caméra, d'un lidar et d'une centrale inertielle (IMU).

Cette branche contient la partie de Sébastien. Côté carte : le firmware de la caméra, du lidar et de l'IMU. Côté PC : les programmes qui reconstruisent une pièce en 3D à partir d'un scan tenu à la main.

| Scan en cours, sur le PC | Pièce reconstruite |
|---|---|
| ![Page de scan en direct](scan_3d/images/app_scan.png) | ![Pièce reconstruite à partir d'un scan à la main](scan_3d/images/piece_main_2.png) |

## En bref, au 9 décembre 2026

| Module | Ce qu'il fait | État | Dossier |
|---|---|---|---|
| [Caméra](#1-caméra-sony-imx335) | Image 800 × 480 à 30 images/s, capture d'une image figée | Validé sur la carte | [`firmware/camera_imx335`](firmware/camera_imx335) |
| [Lidar simulé](#2-lidar-simulé) | Cartes de profondeur 54 × 42 simulées sur la carte, détection d'obstacle, source de données interchangeable | Validé sur la carte, avec des **données simulées** | [`firmware/lidar_sim`](firmware/lidar_sim), et le projet caméra |
| [IMU](#3-imu-lsm6dsv16x) | Accélération et rotation sur 6 axes | Testée sur la carte | [`firmware/imu_test`](firmware/imu_test) |
| [Lidar réel et IMU](#4-lidar-réel-et-imu-ensemble) | Le vrai lidar VL53L9CX et l'IMU lus ensemble ; programme `scan` | Testés sur la carte | [`firmware/lidar_imu_test`](firmware/lidar_imu_test) |
| [Scan d'une pièce](#5-scan-dune-pièce-en-3d) | Assemble les images du lidar en une pièce 3D | 4 scans réels d'une même pièce, comparés au mètre | [`scan_3d`](scan_3d) |
| [Application de scan](#6-application-de-scan-en-direct) | Bouton, pièce qui se construit en direct, consignes à l'écran et à la voix | Essayée une fois avec la carte | [`scan_3d`](scan_3d) |

Dans ce README, « validé sur la carte » veut dire mesuré sur la STM32N6570-DK et documenté. « Simulé » veut dire que les données ne viennent pas d'un vrai capteur.

## Comment les morceaux s'assemblent

```mermaid
flowchart LR
    subgraph Carte["STM32N6570-DK"]
        CAM["Caméra IMX335<br/>CameraSource"]
        LID["Lidar VL53L9CX<br/>54 × 42 distances"]
        IMU["IMU LSM6DSV16X<br/>orientation, 120 mesures/s"]
        SCAN["Programme scan"]
    end
    subgraph PC["PC (Python)"]
        LIRE["Lecture et contrôle"]
        DIRECT["Page en direct<br/>aperçu, consignes, voix"]
        ASSEMB["Assemblage final<br/>recalage de toutes les images"]
        PIECE["Pièce 3D<br/>avec outil de mesure"]
    end
    LID --> SCAN
    IMU --> SCAN
    SCAN -- "câble USB, port série" --> LIRE
    LIRE --> DIRECT
    LIRE --> ASSEMB
    ASSEMB --> PIECE
    CAM -.->|"pas encore relié au scan"| SCAN
```

## Évolution

| Date | Étape | Résultat principal |
|---|---|---|
| Sept. – oct. | Architecture et protocoles de test | Objectifs et choix techniques dans [`seance1.md`](seance1.md). Protocoles caméra et lidar dans [`Protocoles testes et simulations`](Protocoles%20testes%20et%20simulations) |
| 10 nov. | Point de départ du firmware | Exemple caméra de ST, simulateur de lidar |
| 17 nov. | Méthode par passes | [Feuille de route](docs/planning/ROADMAP_SCANNER3D_NOTE_DE_SEB.md) et [journal](docs/SCANNER3D_PROGRESS.md). P00 : chaque image est numérotée et datée, environ 30 images/s |
| 24 nov. | Passes P01 à P03 : caméra | Module `CameraSource` (30,26 images/s), code réorganisé (30,45 images/s), capture figée (4 captures sur 4 intactes) |
| 24 nov. | Passes P04 à P06 : lidar simulé | Cartes simulées justes (6/6), détection d'obstacle (19/19), source interchangeable (22/22, 10 cartes/s) |
| 1ᵉʳ déc. | Caméra reprise par le lot Wi-Fi | 30,4 images/s avec le Wi-Fi actif (travail de Moatsembellh) |
| 8 déc. | Vrais capteurs | IMU : autotest réussi sur les 6 axes. Lidar et IMU sur le même bus : 97 images, aucune erreur |
| 9 déc. | Première pièce en 3D | Image de profondeur, puis tour sur une chaise pivotante, puis deux scans tenus à la main |
| 9 déc. | Application de scan | Page en direct avec bouton et voix, alerte de mouvement brusque, premier scan avec la carte |

---

## 1. Caméra Sony IMX335

![Écran du kit : caméra en direct à environ 30 images/s](docs/images/camera_ecran.jpg)

Le départ était un exemple de ST où le capteur, la liaison et l'écran étaient mélangés dans `main.c`. Ce code est maintenant regroupé dans un module réutilisable, **`CameraSource`**.

- **Chaîne :** capteur IMX335 → liaison série CSI-2 → DCMIPP et ISP de la STM32 (format, exposition, couleurs) → mémoire → écran.
- **Cadence :** 30,45 images/s après la réorganisation, sans image sautée (89 produites, 89 lues).
- **Capture figée (P03).** L'image affichée est réécrite 30 fois par seconde : la lire à ce moment-là mélange deux images. La solution utilise un deuxième canal, qui copie une image à la demande dans une autre zone mémoire de 750 Kio. Pendant la lecture, cette zone est protégée. Résultat : 4 captures sur 4 identiques après 5 s (vérification CRC32), et l'écran garde 30,2 images/s.
- **Point encore ouvert :** au premier essai, deux erreurs de la liaison caméra au démarrage bloquaient tout. Elles sont maintenant isolées et surveillées, mais leur cause physique n'est pas trouvée.

![Chaîne caméra : canal continu pour l'écran, canal de capture à la demande](docs/assets/diagrams/p03-pipeline.svg)

Rapports : [P00](docs/tests/CAMERA_DYNAMIC_FRAME_VALIDATION_2026-11-17.md), [P01](docs/tests/CAMERA_SOURCE_VALIDATION_2026-11-24.md), [P02](docs/tests/CAMERA_REFACTOR_VALIDATION_2026-11-24.md), [P03](docs/tests/CAMERA_SNAPSHOT_VALIDATION_2026-11-24.md).

## 2. Lidar simulé

Au début, nous avions le lidar mais pas de carte pour le brancher. Un simulateur tourne donc sur la STM32 : il fabrique des cartes de profondeur de 54 × 42 distances, comme le vrai capteur. On a pu écrire et tester les traitements avant d'avoir le matériel.

| 1. Scène simulée | 2. Carte de profondeur reçue | 3. Obstacle détecté |
|---|---|---|
| ![Obstacle à 1,2 m devant un mur à 4 m](docs/images/lidar_sim_scene.png) | ![Carte de profondeur 54 × 42](docs/images/lidar_sim_profondeur.png) | ![324 zones à moins de 1,5 m et leur centre](docs/images/lidar_sim_obstacle.png) |

- **P04 :** 4 scènes simulées (mur, obstacle, pente, bruit et trous). Les statistiques sont justes dans 6 configurations sur 6.
- **P05 :** détection d'obstacle dans un module indépendant du simulateur, `lidar_processing`. 19 essais sur 19 justes.
- **P06 :** `LidarSource`, une source de cartes **interchangeable** : le reste du code ne sait pas si les données viennent du simulateur ou d'un vrai capteur. 22 contrôles sur 22 réussis, à 10 cartes/s, et la caméra garde 30,2 images/s.

Les images ci-dessus sont recalculées sur PC avec la formule exacte du simulateur. Leur empreinte est identique à celle vérifiée sur la carte.

![Architecture de LidarSource : simulateur ou capteur réel derrière la même interface](docs/assets/diagrams/p06-architecture.svg)

Rapports : [P04](docs/tests/LIDAR_SIMULATION_VALIDATION_2026-11-24.md), [P05](docs/tests/LIDAR_PROCESSING_VALIDATION_2026-11-24.md), [P06](docs/tests/LIDAR_SOURCE_VALIDATION_2026-11-24.md). Schémas dans [`docs/assets/diagrams`](docs/assets/diagrams).

## 3. IMU LSM6DSV16X

L'IMU donne l'orientation du scanner. La carte d'essai (STEVAL-MKI227KA) avait reçu du 5 V par erreur, alors que sa limite est de 4,8 V. Il fallait d'abord vérifier qu'elle marchait encore.

| Branchement | Inclinaison mesurée pendant 60 s, IMU tournée à la main |
|---|---|
| ![Schéma de branchement de l'IMU](firmware/imu_test/cablage_imu.png) | ![À plat, sur la tranche, à l'envers, rotations, retour à plat](docs/images/imu_inclinaison.png) |

- **Identifiant :** 0x70, celui attendu.
- **Autotest :** réussi sur les 6 axes.
- **Comparaison des deux capteurs internes :** l'accéléromètre et le gyroscope donnent presque le même angle, avec 3,3° d'écart médian.
- **Conclusion :** pas besoin de la remplacer.

Détails : [`firmware/imu_test`](firmware/imu_test).

## 4. Lidar réel et IMU ensemble

| Montage par fils | Carte de profondeur réelle | Zoom sur la tête |
|---|---|---|
| ![Lidar et IMU sur plaque d'essai, reliés à la STM32N6](docs/images/montage_lidar_imu.jpg) | ![Une personne assise devant le lidar](docs/images/lidar_profondeur.png) | ![Le milieu du visage est plus proche que les bords](docs/images/lidar_profondeur_zoom.png) |

Le vrai lidar VL53L9CX et l'IMU sont sur le même bus I²C. Ce n'est pas une photo : chaque carré est une distance mesurée, et plus c'est foncé, plus c'est proche. On devine même le relief du visage, dont le milieu est environ 5 cm plus proche que les bords.

- **97 images de suite**, aucune perdue, aucune erreur I²C.
- **1,94 image/s.** C'est la limite du bus I²C de ce montage, pas celle du capteur.
- Au centre, l'écart-type est de **3,6 mm** sur 86 images.

Chaque image peut aussi être vue en 3D. Le programme y trouve les grandes surfaces planes : le plafond et deux murs, presque à angle droit (89,5 à 93°).

![Une image du lidar en points 3D, surfaces planes repérées](docs/images/lidar_nuage_3d.png)

Pour scanner une pièce, le **programme `scan`** lit l'IMU par sa mémoire interne, 120 fois par seconde, avec l'orientation calculée par la puce elle-même. Le lidar est lu à 1,7 image/s.

Détails, branchement et commandes : [`firmware/lidar_imu_test`](firmware/lidar_imu_test). L'accès au lidar sur la STM32N6 vient du code de Moatsembellh (branche `module_LIDAR`).

## 5. Scan d'une pièce en 3D

On tient l'appareil, on tourne sur soi-même, et le PC assemble toutes les images en une pièce.

1. L'IMU donne l'orientation de chaque image.
2. Le programme cherche les grandes surfaces planes : murs, plafond, sol.
3. Il cherche la position de toutes les images en même temps, pour que les surfaces vues plusieurs fois coïncident.

| Tour sur une chaise pivotante (`tour_1`) | Tenu à la main, lidar vers le haut puis vers le bas (`main_2`) |
|---|---|
| ![Pièce du tour de chaise](scan_3d/images/piece_tour_1.png) | ![Pièce du scan main_2, vue de dessus](scan_3d/images/piece_main_2_dessus.png) |

Une seule pièce testée. Les distances au mètre ont été mesurées une fois, à la main.

| Scan | A | B | Hauteur sous plafond |
|---|---|---|---|
| Mètre | 3,45 m | environ 4,31 m | à mesurer |
| Tour de chaise | 3,42 m | 4,29 m | |
| À la main, lidar vers le haut (`main_1`) | 3,48 m | 4,29 m | |
| À la main, haut puis bas (`main_2`) | 3,49 m | 4,32 m | 2,46 m |
| À la main, page en direct (`direct_1`) | 3,47 m | 4,21 m | 2,42 m |

La largeur A est juste à 2 à 4 cm sur les trois scans à la main. Sur le dernier, B est 10 cm trop court, alors que les images collent entre elles à 3 mm près. La cause n'est pas encore trouvée.

Détails : [`scan_3d`](scan_3d) et [`scan_3d/comparaison_metre.md`](scan_3d/comparaison_metre.md).

## 6. Application de scan en direct

| Avant le scan | Pendant le scan | À la fin |
|---|---|---|
| ![Bouton Démarrer](scan_3d/images/app_pret.png) | ![Pièce qui se construit, consignes](scan_3d/images/app_scan.png) | ![Pièce prête](scan_3d/images/app_fin.png) |

`py direct.py salon` ouvre une page dans le navigateur.

- **Démarrer / Arrêter**, avec un bouton ou la barre d'espace.
- **La pièce se construit en 3D** image par image. L'assemblage précis est fait à l'arrêt.
- **Consignes à l'écran et à la voix :** tourner à gauche ou à droite, baisser ou relever le lidar, ralentir.
- **Anneau des directions déjà vues**, une jauge d'inclinaison et une barre de vitesse.
- **Alerte de mouvement brusque.** L'accéléromètre repère un pas de côté rapide, et la voix demande de revenir à sa place. Les images prises pendant le mouvement sont écartées. En simulation, l'alerte réduit l'erreur médiane de 5 à 2 cm ; elle ne s'est jamais déclenchée à tort sur les vrais scans.

Mode d'emploi : [`scan_3d/README.md`](scan_3d/README.md).

---

## Limites actuelles

- Une seule pièce testée, et B varie jusqu'à 11 cm d'un scan à l'autre.
- Le sol et le plafond ne sont vus qu'en partie.
- La caméra n'est pas encore reliée au scan : pas de couleurs.
- Le lidar est lu en I²C (1,7 à 1,94 image/s) ; l'I3C, plus rapide, n'est pas testé.
- Le câble USB est nécessaire, et les capteurs sont reliés par des fils sur une plaque d'essai.

## Pistes pour la suite (ordre à décider en équipe)

- Mesurer automatiquement les dimensions de chaque scan et faire plusieurs scans de la même pièce, pour connaître la dispersion normale.
- Un support rigide pour la carte, le lidar et l'IMU.
- Le sol et le plafond en entier.
- Les couleurs avec la caméra, puis la détection des meubles par IA.
- Le plan 2D coté, avec l'algorithme de Léopold.
- L'I3C, le Wi-Fi et la batterie, pour ne plus avoir besoin du câble.

## Organisation de la branche

| Dossier | Contenu |
|---|---|
| [`scan_3d`](scan_3d) | Programmes PC : scan, page en direct, assemblage, page 3D. Enregistrements et résultats |
| [`firmware/lidar_imu_test`](firmware/lidar_imu_test) | Lidar réel et IMU : programmes `imu`, `lidar`, `lidar_imu` et `scan` |
| [`firmware/imu_test`](firmware/imu_test) | Premier test de l'IMU seule |
| [`firmware/camera_imx335`](firmware/camera_imx335) | Firmware caméra (`CameraSource`, capture figée), avec les essais du lidar simulé |
| [`firmware/lidar_sim`](firmware/lidar_sim) | Firmware d'origine du simulateur de lidar |
| [`docs`](docs) | Feuille de route, journal, rapports de test, schémas, images de ce README |
| [`Protocoles testes et simulations`](Protocoles%20testes%20et%20simulations) | Protocoles de test caméra et lidar, en pages web |

**Méthode.** Le travail avance par passes courtes. Chaque passe est préparée, codée, compilée, testée sur la carte, puis documentée avec ses mesures et ses limites. Une compilation réussie ou un résultat attendu ne comptent pas comme une validation.

## Sources

- Exemple caméra DCMIPP de ST (STM32CubeN6 v1.2.0).
- Pilote et étalonnage du lidar : paquet ST X-CUBE-53L9A1 v1.1.0.
- Accès au lidar sur la STM32N6 et horloge du capteur : branche `module_LIDAR`.
- Documentation ST : UM3300 (carte), DS13510 (IMU), datasheet du VL53L9CX (`DS_vl53l9cx.pdf`).
