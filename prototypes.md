# Scanner 3D portable : présentation des prototypes

Le projet vise un scanner 3D tenu à la main, qui reconstruit en 3D une pièce ou un objet. Il associe :

- un **lidar 3D à temps de vol** (ST VL53L9CX), qui mesure la profondeur ;
- une **centrale inertielle** (ST LSM6DSV16X), qui suit les mouvements du scanner ;
- une **caméra**, qui apporte la couleur et la reconnaissance des objets.

Trois architectures sont étudiées. Elles partagent les mêmes capteurs et la même liaison sans fil, mais ne placent pas l'intelligence au même endroit.

| Prototype | Idée en une phrase |
|---|---|
| **A : carte fille sur le kit STM32N6570-DK** | On ajoute les capteurs au kit ST, qui fait déjà tourner l'IA sur son accélérateur. |
| **B : carte autonome STM32H563 + iPhone** | Une carte simple et bon marché mesure la profondeur, l'iPhone fournit l'image et l'application fait l'IA. |
| **C : carte autonome STM32H7S3** | Une seule carte, sans BGA, qui intègre tout : lidar, caméra, IA légère, sans fil et batterie. |

---

## Prototype A : carte fille sur le kit STM32N6570-DK (IA embarquée sur NPU)

### Principe

Une carte fille s'enfiche directement sur les connecteurs Arduino du kit ST **STM32N6570-DK**, comme un shield. Le kit apporte le calcul : microcontrôleur **STM32N6** avec accélérateur d'IA (NPU), caméra 5 Mpx (IMX335) et mémoires externes. La carte fille apporte les capteurs et la connectivité.

### Fonctionnalités

- Acquisition simultanée de la profondeur (54×42 zones, jusqu'à 8,8 m), de l'image couleur et du mouvement.
- **IA embarquée en temps réel** sur le NPU : détection ou segmentation d'objets sur l'image caméra, pour produire une carte 3D « sémantique ».
- Fusion locale image + profondeur + orientation, grâce à un horodatage commun.
- Transmission vers un PC en Wi-Fi 6, ou par l'USB du kit.

### Contenu de la carte fille

Lidar VL53L9CX avec ses régulateurs 1,8 V / 1,2 V et son horloge 24 MHz, IMU LSM6DSV16X, module Wi-Fi 6 / BLE 5.4 ST67W611M1, translateur I3C NXP P3A9606 (3,3 V ↔ 1,8 V), connecteurs Arduino mâles.

### ✅ Avantages

- **IA la plus puissante** : le NPU fait tourner de vrais réseaux de neurones en temps réel, sur de grandes images.
- **Meilleure caméra** (IMX335 5 Mpx avec traitement d'image matériel du N6).
- **Carte fille simple et peu risquée** : pas de microcontrôleur à router, pas de BGA, pas de mémoire externe.
- **Base logicielle éprouvée** : exemples ST d'IA et de caméra disponibles pour ce kit.
- **Lidar à pleine vitesse** (I3C 12,5 MHz) grâce au translateur NXP.

### ⚠️ Limites

- **Dépend du kit de développement** : le scanner final, c'est le kit plus la carte fille. Il est plus gros et plus lourd, et ce n'est pas un produit fini.
- **Alimentation et batterie** : il faut vérifier que le kit peut être alimenté par la carte fille, sinon il reste branché en USB.
- **Contraintes mécaniques** : le lidar doit regarder dans la même direction que la caméra, sans masquer l'écran ni les boutons. Ça dépend de la position des connecteurs sur le kit.
- **Un composant non ST** : le translateur I3C NXP.

---

## Prototype B : carte autonome STM32H563 + caméra de l'iPhone (IA déportée)

### Principe

Une carte autonome sur batterie, construite autour d'un **STM32H563**, un microcontrôleur simple, sans IA ni entrée caméra. La carte se fixe sur un **iPhone**, dont la caméra fournit l'image. L'IA et la reconstruction 3D tournent dans l'application, sur l'iPhone ou sur un PC.

### Fonctionnalités

- Acquisition de la profondeur (lidar) et du mouvement (IMU), horodatés par la carte.
- Image couleur fournie par l'iPhone.
- Fusion, IA et reconstruction 3D dans l'application.
- Batterie Li-ion intégrée, rechargeable par USB-C.

### Contenu de la carte

STM32H563 (LQFP-100), lidar VL53L9CX en I3C direct (tout en 1,8 V), IMU LSM6DSV16X, module Wi-Fi/BLE ST67W611M1, chargeur ST STC4054, régulateurs ST LD39150 / LDK130, USB-C, SWD, bouton « SCAN ». Environ 90 composants, **composants actifs 100 % ST**. Le schéma est déjà saisi et passe l'ERC.

### ✅ Avantages

- **La moins chère et la plus simple** : environ 90 composants, LQFP-100, pas de mémoire externe.
- **Compacte et portable**, avec sa batterie.
- **Excellente qualité d'image** grâce à la caméra de l'iPhone, et puissance de calcul de l'iPhone ou du PC pour l'IA.
- **Lidar à pleine vitesse** en I3C, sans translateur.
- **Schéma déjà prêt**.

### ⚠️ Limites

- **Pas d'IA embarquée** : le scanner seul ne fait que mesurer, il a besoin de l'iPhone ou du PC.
- **Dépend d'un iPhone** et d'une application iOS à développer.
- **Synchronisation délicate** : il faut associer chaque image de l'iPhone à la bonne mesure lidar (horloges synchronisées en Wi-Fi/BLE). Il faut aussi fixer l'iPhone rigidement et étalonner sa position par rapport au lidar.
- **Question de pertinence** : les iPhone Pro ont déjà leur propre lidar. Il faudra justifier l'apport du VL53L9CX (résolution, portée).
- **Autonomie un peu réduite** : sans buck-boost ST disponible, le 3,3 V décroche sous \~3,5 V de batterie.

---

## Prototype C : carte autonome STM32H7S3 (tout-en-un, IA légère)

### Principe

Une seule carte autonome sur batterie, autour d'un **STM32H7S3Z8T6** (Cortex-M7 à 600 MHz, LQFP-144). C'est, à notre connaissance, le seul STM32 hors BGA qui réunit l'**I3C** pour le lidar et une **entrée caméra parallèle** (DCMIPP). La caméra est une **OV5640** (5 Mpx), branchée directement sur la carte.

### Fonctionnalités

- Acquisition de la profondeur, de l'image et du mouvement sur une même carte.
- **IA embarquée sur le processeur** (STM32Cube.AI) : réseaux légers, par exemple de la détection d'objets en basse résolution, à quelques images par seconde.
- Image couleur compressée en JPEG par la caméra, pour l'envoi vers le PC.
- Wi-Fi/BLE, batterie et USB-C comme le prototype B.

### Contenu de la carte

STM32H7S3Z8T6, caméra OV5640 sur connecteur FPC, lidar VL53L9CX en I3C direct, IMU LSM6DSV16X, module Wi-Fi/BLE ST67W611M1, Flash externe Quad-SPI (le H7S3 n'a que 64 Ko de Flash interne) et éventuellement une PSRAM (boîtiers SOIC-8 / WSON-8), gestion batterie et USB-C repris du prototype B.

### ✅ Avantages

- **Coche toutes les cases sur une seule carte** : lidar, caméra, IA embarquée, sans fil, batterie.
- **Indépendant** : ni kit, ni iPhone, c'est un vrai objet autonome.
- **Faisable à l'école** : pas de BGA, LQFP-144 soudable, PCB 4 couches.
- **Lidar à pleine vitesse** en I3C, sans translateur.
- **Caméra bon marché et très répandue** (OV5640), avec beaucoup de documentation.
- **Réutilise** les blocs lidar, IMU, Wi-Fi et alimentation des autres prototypes.

### ⚠️ Limites

- **IA limitée** : sans NPU, seuls des réseaux légers tournent, à quelques images par seconde. On ne peut pas faire de segmentation fine en temps réel.
- **Caméra moins bonne** que l'IMX335 du kit ou que l'iPhone, et différente de la caméra du kit.
- **La carte la plus complexe** des trois : MCU 144 broches, caméra, mémoires externes, alimentation. Le routage est plus long, et le risque d'erreur au premier essai est plus élevé.
- **Mémoire serrée** (620 Ko de RAM interne) : il faut gérer finement les tampons d'image et le modèle d'IA, d'où la PSRAM conseillée.
- **Pas de kit identique pour développer le firmware** : on teste sur des cartes Nucleo et des modules séparés, puis on intègre.

---

## Comparaison des trois prototypes

| | A : carte fille N6 | B : H563 + iPhone | C : H7S3 autonome |
|---|---|---|---|
| **Calcul** | STM32N6 (M55 800 MHz + NPU) | STM32H563 (M33 250 MHz) | STM32H7S3 (M7 600 MHz) |
| **IA** | Embarquée, temps réel (NPU) | Déportée (application) | Embarquée, légère (CPU) |
| **Caméra** | IMX335 du kit (5 Mpx, CSI-2) | iPhone | OV5640 (5 Mpx, parallèle) |
| **Lidar ↔ MCU** | I3C 12,5 MHz via translateur NXP | I3C 12,5 MHz direct | I3C 12,5 MHz direct |
| **Autonomie** | Dépend du kit | Batterie, mais dépend de l'iPhone | Batterie, totalement autonome |
| **Encombrement** | Kit + carte fille (gros) | Compact + iPhone | Compact |
| **Complexité du PCB** | Faible | Faible | Élevée |
| **Coût de la carte** | Faible (le kit est déjà là) | Le plus faible | Moyen |
| **Composants non ST** | Translateur NXP | Aucun (actifs) | Caméra, mémoires externes |
| **État** | À dessiner (attend les infos du kit) | Schéma saisi, ERC OK | À dessiner |
| **Idéal pour** | Démontrer l'IA embarquée | Un scanner pas cher et simple | Un produit autonome complet |

---

## Comment les éléments communiquent

### À l'intérieur des cartes

| Liaison | Bus | Rôle | A | B | C |
|---|---|---|---|---|---|
| MCU ↔ lidar | **I3C** 12,5 MHz + XSHUT, INTR, SYNC_IN | Configuration du lidar et lecture des cartes de profondeur. SYNC_IN synchronise les mesures avec l'IMU. | ✔ (via translateur) | ✔ | ✔ |
| MCU ↔ IMU | **I²C** (jusqu'à 1 MHz) + 2 interruptions | Accéléromètre, gyroscope, orientation | ✔ | ✔ | ✔ |
| MCU ↔ Wi-Fi/BLE | **SPI** (jusqu'à 40 MHz) + SPI_RDY | Envoi des données, réception des commandes | ✔ | ✔ | ✔ |
| MCU ↔ caméra | **MIPI CSI-2** (A) / **parallèle 8 bits** (C) + I²C de configuration | Flux d'images | ✔ | — | ✔ |
| MCU ↔ mémoires | **Octo/Hexa-SPI** (A, sur le kit) / **Quad-SPI** (C) | Firmware, modèle d'IA, tampons d'image | ✔ | — | ✔ |
| Horloge | Oscillateur 24 MHz | Cadence le lidar (et le MCU en B/C) | ✔ | ✔ | ✔ |

### Vers l'extérieur

| Liaison | A | B | C |
|---|---|---|---|
| **Wi-Fi 6** | Carte 3D sémantique → PC | Profondeur + IMU horodatées → application | Carte 3D + étiquettes IA + JPEG → PC |
| **Bluetooth LE** | Commandes | Commandes + synchro d'horloge avec l'iPhone | Commandes |
| **USB** | USB du kit (programmation, données) | USB-C (charge, données) | USB-C (charge, données) |

### Chaîne de traitement

- **A** : capteurs → N6 (fusion + IA sur NPU) → Wi-Fi → PC.
- **B** : capteurs → H563 (horodatage) → Wi-Fi → application iPhone/PC (fusion avec l'image iPhone, IA, reconstruction 3D).
- **C** : capteurs + caméra → H7S3 (fusion + IA légère) → Wi-Fi → PC (reconstruction 3D détaillée).

---

## Ce que les prototypes partagent

- **Les mêmes blocs de schéma** pour le lidar, l'IMU et le Wi-Fi. Les blocs alimentation et USB sont aussi partagés entre B et C.
- **Les mêmes drivers firmware** (lidar, IMU, module Wi-Fi), portables entre STM32N6, H5 et H7 via les bibliothèques STM32Cube.
- **Le même format de données** envoyé au PC : profondeur, orientation et horodatage.

Les capteurs et le Wi-Fi validés sur un prototype le sont donc pour les autres.
