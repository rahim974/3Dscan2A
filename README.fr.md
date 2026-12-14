# 3Dscan2A

*[English version](README.md)*

Scanner 3D de pièce tenu à la main, construit autour d'un lidar **VL53L9CX** (54 × 42 zones), d'une centrale inertielle, d'une caméra et du Wi-Fi sur une carte **STM32N6570-DK**. Projet de 2ᵉ année à l'ENSEA.

| Scan en cours, sur le PC | Pièce reconstruite |
|---|---|
| ![Page de scan en direct](../../blob/Note-de-Seb/scan_3d/images/app_scan.png?raw=true) | ![Pièce reconstruite à partir d'un scan à la main](../../blob/Note-de-Seb/scan_3d/images/piece_main_2.png?raw=true) |

## Sommaire

- [Contexte](#contexte)
- [Architecture](#architecture)
- [Matériel](#matériel)
- [Prototype A](#prototype-a)
- [État d'avancement](#état-davancement)
- [Résultats mesurés](#résultats-mesurés)
- [Essayer](#essayer)
- [Branchement des capteurs](#branchement-des-capteurs)
- [Les branches](#les-branches)
- [Limites](#limites)
- [Planning](#planning)
- [Équipe](#équipe)

## Contexte

3Dscan2A est un projet de 2ᵉ année à l'ENSEA (6 étudiants, encadrés par Laurent Monchal), avec une démonstration finale le **26 mars 2027**. Le cadre est fictif : un cabinet d'architecte ou une agence immobilière veut relever une pièce rapidement pour faire des plans, préparer un aménagement ou une rénovation, ou vérifier l'accessibilité d'un logement.

L'idée est de remplacer le mètre ruban par un appareil tenu à la main : on tourne sur soi-même, et le PC reconstruit la pièce.

**Objectifs**

1. **Mesurer** : profondeur au lidar, orientation par une IMU 6 axes.
2. **Reconstruire** : un plan 2D coté au minimum, puis un modèle 3D coloré.
3. **Reconnaître** les objets de la pièce par IA : sur le PC d'abord, sur le STM32N6 à terme.

**Contraintes**

| Domaine | Contrainte |
|---|---|
| Composants | Électronique STMicroelectronics. La carte A utilise des translateurs TI et un oscillateur ECS : dérogation à valider |
| Budget | 480 € TTC (80 € par élève) ; kits et composants passifs fournis |
| Énergie | Basse consommation demandée, seuil à fixer |
| Ergonomie | Appareil tenu à la main |
| Sécurité et vie privée | Laser 940 nm de classe 1 ; la caméra filme un logement (RGPD) |

## Architecture

```mermaid
flowchart LR
    subgraph Carte["STM32N6570-DK"]
        LID["Lidar VL53L9CX<br/>distances 54 × 42"]
        IMU["IMU LSM6DSV16X<br/>orientation"]
        CAM["Caméra IMX335"]
        ECR["Écran"]
    end
    subgraph PC["PC (Python)"]
        REC["Réception et contrôle"]
        ASM["Recalage et assemblage"]
        VUE["Pièce 3D et mesures"]
    end
    LID -->|série USB| REC
    IMU -->|série USB| REC
    CAM --> ECR
    CAM -. "Wi-Fi : photos" .-> REC
    REC --> ASM --> VUE
```

Le schéma montre ce qui fonctionne aujourd'hui, réparti sur plusieurs branches. Le scan 3D passe par le câble USB ; le remplacer par le Wi-Fi reste à faire.

**Pourquoi ces choix**

- **IMU sans magnétomètre :** le champ magnétique est perturbé en intérieur. Le lidar corrige la dérive de cap.
- **Assemblage sur le PC :** le STM32N6 manque de mémoire pour la reconstruction 3D complète.
- **Trois prototypes étudiés :** **A**, carte fille enfichée sur le kit ; **B**, carte autonome à base de STM32H563 ; **C**, carte autonome sur batterie à base de STM32H7S3, qui reprendra les blocs validés sur A.

## Matériel

| Fonction | Composant |
|---|---|
| Kit de développement | STM32N6570-DK (écran, ST-LINK) |
| Lidar | VL53L9CX (kit d'essai STEVAL-VL53L9) |
| IMU | LSM6DSV16X (carte STEVAL-MKI227KA) |
| Caméra | Sony IMX335 (module du kit) |
| Wi-Fi 6 / BLE 5.4 | ST67W611M1 (carte X-NUCLEO-67W61M1) |

### Le capteur VL53L9CX

| Caractéristique | Valeur (datasheet) |
|---|---|
| Résolution | jusqu'à 54 × 42 zones (2 268) |
| Portée | de moins de 5 cm à 8,8 m |
| Cadence | jusqu'à 100 Hz |
| Champ de vision | 55° × 42° (71° en diagonale) |
| Interfaces | I3C et MIPI CSI-2 |
| Laser | VCSEL 940 nm, classe 1 |

Ce sont des maximums du fabricant, pas les performances mesurées dans ce projet.

## Prototype A

Le prototype A est une **carte fille** qui s'enfiche comme un shield Arduino sous le kit STM32N6570-DK. Le kit apporte le calcul (STM32N6 avec NPU), la caméra et l'écran ; la carte fille apporte les capteurs, le sans-fil et leurs alimentations. Elle n'a ni microcontrôleur, ni BGA, ni mémoire externe, ce qui la rend soudable à la main.

**État :** routée, fichiers Gerber générés, pas encore fabriquée ni testée.

### Architecture de A

```mermaid
flowchart LR
    subgraph A["Carte fille A"]
        LID["Lidar VL53L9CX"]
        TR["TCA39306<br/>3,3 V / 1,8 V"]
        SH["3 × SN74LVC1T45"]
        OSC["Oscillateur 24 MHz"]
        IMU["IMU LSM6DSV16X"]
        WIFI["Wi-Fi ST67W611M1"]
    end
    subgraph KIT["STM32N6570-DK"]
        MCU["STM32N6 + NPU"]
        CAM["Caméra IMX335"]
        ECR["Écran"]
    end
    MCU <-->|"I3C (D14/D15)"| TR <-->|"I3C 1,8 V"| LID
    MCU <-->|"XSHUT, SYNC_IN, INTR"| SH <--> LID
    OSC -->|AP_CLK| LID
    MCU <-->|"I²C (D14/D15)"| IMU
    MCU <-->|SPI5| WIFI
    CAM --> MCU --> ECR
    WIFI -.->|"Wi-Fi 6"| PC["PC : reconstruction 3D"]
```

**Répartition prévue du traitement** (pas encore réalisée en entier)

- **Sur le kit** : acquisition horodatée, affichage en direct, puis à terme détection d'objets sur le NPU.
- **Sur le PC** : recalage des nuages de points, plan 2D, modèle 3D, et l'IA dans un premier temps.
- **Liaison** : Wi-Fi 6, avec l'USB en repli.

**Arbre d'alimentation**

```mermaid
flowchart LR
    V5["5 V du kit"] --> L33["LD39150<br/>3,3 V, 1,5 A"]
    L33 --> P33["+3V3 : Wi-Fi, IMU, lidar<br/>(analogique et laser)"]
    L33 --> L18["LDK130<br/>1,8 V"] --> P18["Entrées-sorties du lidar,<br/>oscillateur"]
    L33 --> L12["LDK130<br/>1,2 V"] --> P12["Cœur numérique du lidar"]
```

Le rail 3,3 V peut tirer environ 1 A en pointe. Il faut alimenter le kit par son port USB-C CN18.

**Broches utilisées**

| Broche Arduino | Port N6 | Signal |
|---|---|---|
| D0 / D1 | PF6 / PD5 | UART du module Wi-Fi |
| D2 | PD0 | Wi-Fi SPI_RDY |
| D3 | PE9 | SYNC_IN du lidar |
| D4 | PH5 | INTR du lidar |
| D5 | PE10 | INT1 de l'IMU |
| D7 | PD6 | CHIP_EN du Wi-Fi |
| D8 | PE7 | XSHUT du lidar |
| D9 | PE14 | INT2 de l'IMU |
| D10 à D13 | PA3, PG2, PH8, PE15 | SPI5 vers le Wi-Fi |
| D14 / D15 | PC1 / PH9 | Bus du lidar et de l'IMU |

**Mécanique :** contour Uno R3 (68,6 × 53,3 mm), 4 couches. On tient le scanner comme un appareil photo : écran vers l'utilisateur, lidar et caméra vers la scène. La caméra se fixe sur la carte fille (2 trous M2, nappe autour du bord du kit), pour être rigidement liée au lidar. L'antenne Wi-Fi est au bord de la carte, sans cuivre autour.

**Points à valider à la mise en route**

- L'I3C à travers le TCA39306, sur D14/D15. Les essais en I3C ont été faits sur un autre bus (STMod+), sans translateur de la carte A.
- Le partage de D14/D15 avec la caméra, pilotée par le même bus sur le kit.
- L'horloge : la carte A utilise un oscillateur 24 MHz, les essais une horloge de 12,5 MHz fournie par le kit.
- Le firmware des essais utilise D7 pour XSHUT ; sur la carte A, c'est D8.

### Matériel de A

**Composants actifs** (prix unitaires et totaux relevés le 9 novembre 2026, HT)

| Repère | Composant | Rôle | Qté carte | Qté commandée | Total |
|---|---|---|---|---|---|
| U4 | VL53L9CX (ST) | Lidar 3D, 54 × 42 zones | 1 | 1 | 54,49 € |
| U9 | LSM6DSV16X (ST) | IMU 6 axes | 1 | 2 | 11,52 € |
| IC1 | ST67W611M1A6B (ST) | Wi-Fi 6 / BLE 5.4, antenne PCB | 1 | 1 | 6,43 € |
| U5 | TCA39306DCUR (TI) | Translateur I3C 3,3 V ↔ 1,8 V | 1 | 2 | 2,46 € |
| U6 à U8 | SN74LVC1T45DBVR (TI) | Translateurs XSHUT, SYNC_IN, INTR | 3 | 4 | 3,03 € |
| U1 | LD39150DT33 (ST) | Régulateur 3,3 V, 1,5 A | 1 | 1 | 1,21 € |
| U2 | LDK130M18R (ST) | Régulateur 1,8 V | 1 | 2 | 0,67 € |
| U3 | LDK130M12R (ST) | Régulateur 1,2 V | 1 | 2 | 0,69 € |
| Y1 | ECS-2520MV-240 (ECS) | Oscillateur 24 MHz | 1 | 2 | 2,00 € |

Total : environ **82,50 € HT**, hors PCB, passifs et port.

**Passifs et connectique**

| Élément | Détail |
|---|---|
| Condensateurs (36) | 20 × 100 nF, 5 × 1 µF, 2 × 4,7 µF, 4 × 10 µF, 4 × 22 µF, 1 × 100 pF |
| Résistances (14) | 5 × 10 kΩ, 3 × 0 Ω, 2 × 2,2 kΩ, 33 Ω, 1 kΩ, 100 kΩ, 200 kΩ |
| Voyant | 1 LED verte (présence du 3,3 V) |
| Connecteurs | 4 barrettes Arduino (CN7, CN8, CN11, CN12), 1 header 1×5 pour la mise à jour du Wi-Fi |
| Points de test | IOREF, 5 V, 3,3 V, 1,8 V, 1,2 V, GND |

Nomenclature complète : [`Nomenclature_carte_fille_A.md`](../../blob/prototype_A/carte_fille_A/Nomenclature_carte_fille_A.md). Achats : [`Achats_composants_specifiques.md`](../../blob/prototype_A/Achats_composants_specifiques.md). Projet KiCad : [`carte_fille_A/`](../../tree/prototype_A/carte_fille_A).

## État d'avancement

Au 9 décembre 2026. Les blocs vivent dans des branches séparées et ne sont **pas encore réunis** dans un seul firmware.

| Bloc | État | Branche |
|---|---|---|
| Caméra | Validée sur la carte | `Note-de-Seb` |
| Lidar réel | Mesure en I²C et en I3C | `module_LIDAR`, `Note-de-Seb` |
| IMU | Autotest réussi sur les 6 axes | `Note-de-Seb` |
| Scan d'une pièce | Une pièce testée | `Note-de-Seb` |
| Wi-Fi | Fonctionne avec la caméra ; la démo envoie des trames lidar **simulées** | `module-wifi` |
| Carte fille A | Routée, Gerber générés ; pas encore assemblée | `prototype_A` |
| Carte B (STM32H563) | Schéma | `PCB_final` |
| Carte C (STM32H7S3) | Schéma à finaliser ; pas encore dans le dépôt | — |
| Reconnaissance d'objets | Pas commencée | — |

## Résultats mesurés

**Capteurs et liaisons**

| Mesure | Résultat |
|---|---|
| Caméra | 30,45 images/s en 800 × 480, sans image sautée |
| Lidar en I²C | 1,94 image/s ; écart-type de 3,6 mm au centre sur 86 images |
| Lidar en I3C (12,5 MHz) | environ 30 images/s, distances brutes non encore étalonnées |
| IMU | accéléromètre et gyroscope concordent à 3,3° près (écart médian) |
| Débit Wi-Fi | 8,3 Mbit/s pendant 60 s, soit 3,8 fois le flux du lidar |
| Caméra et Wi-Fi ensemble | 30 images/s, 0 image perdue |

**Scan d'une pièce** (largeurs A et B, mètre ruban)

| Scan | A | B | Hauteur sous plafond |
|---|---|---|---|
| Mètre | 3,45 m | environ 4,31 m | à mesurer |
| Tour sur chaise pivotante | 3,42 m | 4,29 m | |
| À la main, lidar vers le haut | 3,48 m | 4,29 m | |
| À la main, haut puis bas | 3,49 m | 4,32 m | 2,46 m |
| À la main, page en direct | 3,47 m | 4,21 m | 2,42 m |

Une seule pièce, mesurée une fois au mètre.

## Essayer

### 1. Rejouer un scan, sans matériel

Il faut Python 3 et `numpy` (`pyserial` en plus avec la carte).

```bash
git clone -b Note-de-Seb https://github.com/rahim974/3Dscan2A
```

```bash
cd 3Dscan2A/scan_3d
```

```bash
python3 assembler_main.py mesures_main_2.txt nuage_main_2
```

```bash
python3 voir_piece.py nuage_main_2.npz piece_main_2.html
```

Ouvrir `piece_main_2.html` dans un navigateur : on peut tourner la vue et mesurer la distance entre deux points. Pour voir la page de scan en direct :

```bash
python3 direct.py essai --rejouer mesures_direct_1.txt
```

### 2. Démo Wi-Fi sur le kit, sans compilation

Il faut un STM32N6570-DK, une carte X-NUCLEO-67W61M1 et STM32CubeProgrammer. Suivre [`GUIDE_FLASHER.md`](../../blob/module-wifi/GUIDE_FLASHER.md) (Mac et Windows). Le kit crée son réseau Wi-Fi et l'ordinateur affiche les trames dans une page web.

### 3. Scanner avec la carte

Il faut STM32CubeIDE, STM32CubeProgrammer, Git Bash (Windows) et le montage ci-dessous. Voir [`scan_3d/README.md`](../../blob/Note-de-Seb/scan_3d/README.md).

## Branchement des capteurs

Montage par fils en I²C, utilisé par le scan (branche `Note-de-Seb`) :

| STM32N6570-DK | Lidar | IMU |
|---|---|---|
| 3V3 | 3V3 | VDD, VDDIO, SDO/SA0, CS |
| GND | GND | GND |
| D14 (PC1) | SDA | SDA |
| D15 (PH9) | SCL | SCL |
| D9 (PE14) | AP CLK, 12,5 MHz | |
| D7 (PD6) | XSHUT | |
| D4 (PH5) | INTR | |

- **Jamais de 5 V** : la broche 5V est juste à côté du 3V3.
- Cavalier J3 de la carte lidar sur **3V3**.
- L'horloge AP CLK est obligatoire avec la carte STEVAL-VL53L9.
- Détails et photos : [`firmware/lidar_imu_test`](../../tree/Note-de-Seb/firmware/lidar_imu_test).

## Les branches

`main` ne contient que la datasheet du lidar et le README.

| Branche | Contenu | Commencer par |
|---|---|---|
| [`Note-de-Seb`](../../tree/Note-de-Seb) | Firmware caméra, lidar et IMU ; reconstruction et page de scan en Python | `README.md`, `scan_3d/` |
| [`module_LIDAR`](../../tree/module_LIDAR) | Lidar en I²C puis I3C sur STM32N6, pilote ST, comptes rendus | `rapport/`, `test_lidar_imu_DK/` |
| [`module-wifi`](../../tree/module-wifi) | Kit Wi-Fi : firmware, binaire signé, récepteur et page web | `GUIDE_FLASHER.md` |
| [`prototype_A`](../../tree/prototype_A) | Carte fille KiCad, Gerber, nomenclature, achats | `README.md`, `carte_fille_A/` |
| [`PCB_final`](../../tree/PCB_final) | Schéma de la carte B (STM32H563) | `README.md`, `PCB_final/` |
| [`PCB_prototype_1`](../../tree/PCB_prototype_1) | Première étude de carte fille (historique) | `PCB.md` |
| [`module-IMU`](../../tree/module-IMU) | Premiers essais de l'IMU sur NUCLEO-F410RB | `code C/` |
| [`Note-Léopold`](../../tree/Note-L%C3%A9opold) | Étude pour le plan 2D (RANSAC) et la détection d'objets ; le code cité n'est pas dans le dépôt | `architecture_et_choix_techniques_du_scanner_3d_2d.md` |
| [`Management`](../../tree/Management) | Précadrage, planning, risques, soutenance de mi-parcours | `Note_de_précadrage.pdf` |

## Limites

- Une seule pièce testée ; la largeur B varie jusqu'à 11 cm d'un scan à l'autre.
- Le sol et le plafond ne sont vus qu'en partie.
- Pas de couleur : la caméra n'est pas encore reliée au scan.
- Le scan nécessite le câble USB et des capteurs câblés sur plaque d'essai.
- Un pas de côté pendant le scan fausse la pièce ; un pas lent n'est pas détecté.
- La portée Wi-Fi et la consommation ne sont pas mesurées.

## Planning

| Date | Jalon |
|---|---|
| 8 janvier 2027 | Carte A soudée |
| 22 janvier 2027 | Carte A validée, lidar réel dessus |
| 19 février 2027 | Fusion des capteurs, IA sur le PC |
| Mars 2027 | Plan 2D puis modèle 3D |
| 26 mars 2027 | Démonstration finale |

## Vie privée et sécurité

Le scanner filme l'intérieur d'un logement : obtenir l'accord des occupants et garder les données en local. Le mot de passe Wi-Fi de la démo est public, ne pas le réutiliser.

## Équipe

| Lot | Responsable |
|---|---|
| Carte fille A | Moatsembellh E., Ehsann A. |
| Firmware du kit | Sébastien P., Moatsembellh E. |
| Plan 2D et 3D sur PC | Léopold L. |
| Reconnaissance d'objets | Sébastien P. |
| Carte C autonome | Rahim C. |
| Boîtier 3D et batteries | Mohamad M. |

Encadrant : Laurent Monchal.
