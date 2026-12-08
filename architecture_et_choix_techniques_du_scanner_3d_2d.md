# Dossier d'Architecture Technique : Scanner 3D/2D LiDAR dToF, Fusion Multimodale et Cartographie Vectorielle

**Système cible :** Capteur dToF STMicroelectronics VL53L9CX ($54 \times 42$ zones), Centrale Inertielle (IMU 6 axes), Caméra RGB, Microcontrôleur STM32, Pipeline de Vision Python (YOLO) et Moteur de Rendu/Géométrie JavaFX.

---

## Table des Matières
1. [Vue d'ensemble et Objectifs du Projet](#1-vue-densemble-et-objectifs-du-projet)
2. [Problématique 1 : Complexité Algorithmique et Temps de Calcul de RANSAC](#2-problématique-1--complexité-algorithmique-et-temps-de-calcul-de-ransac)
3. [Problématique 2 : Précision Métrologique et Bruit du Capteur ToF](#3-problématique-2--précision-métrologique-et-bruit-du-capteur-tof)
4. [Problématique 3 : Généralisation aux Pièces Non Rectangulaires et Reconstruction de Carte](#4-problématique-3--généralisation-aux-pièces-non-rectangulaires-et-reconstruction-de-carte)
5. [Problématique 4 : Navigation à la Main et Choix des Capteurs SLAM](#5-problématique-4--navigation-à-la-main-et-choix-des-capteurs-slam)
6. [Problématique 5 : Intégration de l'IA (YOLO) et Fusion Caméra-LiDAR](#6-problématique-5--intégration-de-lia-yolo-et-fusion-caméra-lidar)
7. [Problématique 6 : Exécution Temps Réel vs Post-Traitement (Offline)](#7-problématique-6--exécution-temps-réel-vs-post-traitement-offline)
8. [Synthèse : Architecture Finale Retenue](#8-synthèse--architecture-finale-retenue)

---

## 1. Vue d'ensemble et Objectifs du Projet

L'objectif du système est de concevoir un scanner d'intérieur portable tenu à la main permettant de :
1. Acquérir en continu la géométrie d'une pièce à l'aide d'un capteur dToF matriciel **VL53L9CX** ($54 \times 42 = 2\,268$ zones par trame à $10\text{ Hz}$).
2. Reconstruire et visualiser en temps réel le nuage de points 3D dans une application **JavaFX**.
3. Générer un **plan d'architecte vectoriel 2D coté** (longueurs des cloisons, surface au sol exacte, export `.svg`), fonctionnel quelle que soit la géométrie de la pièce (rectangulaire, en L, trapézoïdale, à $N$ pans).
4. Détecter, classifier et positionner le **mobilier** (tables, chaises, obstacles) sur ce plan grâce à une caméra RGB et un modèle de vision par ordinateur (**YOLO**).

---

## 2. Problématique 1 : Complexité Algorithmique et Temps de Calcul de RANSAC

### Le Problème
Lors de l'exécution de la détection de murs sur un nuage accumulé de $\approx 473\,000$ points bruts, l'interface affichait l'état *"RANSAC : En attente"* pendant plus de **15 à 60 secondes**, donnant l'illusion d'un blocage logiciel.

* **Cause 1 (Volume brut) :** La tranche de hauteur isolée contenait plus de $100\,000$ points redondants.
* **Cause 2 (Goulot d'étranglement mémoire $O(N^2)$) :** L'utilisation de `remaining.removeAll(bestInliers)` sur une `ArrayList` de $100\,000$ objets Java entraînait des recherches linéaires imbriquées et des milliards de comparaisons d'objets, saturant le processeur et le Garbage Collector.

### Les Solutions Envisagées

| Solution | Principe | Avantages | Inconvénients |
| :--- | :--- | :--- | :--- |
| **A. Augmentation du multithreading brut** | Paralléliser les tirages RANSAC sur tous les cœurs CPU. | Accélère d'un facteur 4 à 8. | Ne résout pas la complexité $O(N^2)$ de `removeAll` ; consommation CPU excessive. |
| **B. Sous-échantillonnage aléatoire naïf** | Conserver 1 point sur 50 au hasard avant RANSAC. | Très rapide ($< 2\text{ ms}$). | Perte de densité hétérogène et conservation possible de points aberrants isolés. |
| **C. Masque booléen $O(1)$ + Grille spatiale 2D** | Remplacer `removeAll` par un tableau `boolean[] used` et réduire l'espace d'entrée via une grille 2D. | Complexité linéaire $O(N)$, zéro allocation d'objets dans la boucle critique. | Nécessite une étape de pré-filtrage spatial. |

### Solution Retenue et Justification
**La Solution C** a été retenue :
* L'utilisation d'un masque d'indices `boolean[]` élimine totalement la suppression dans les listes dynamiques.
* Le pré-filtrage par grille horizontale réduit les $100\,000$ points redondants de la tranche à $\approx 1\,500$ cellules représentatives.
* **Gain mesuré :** Le temps d'exécution est passé de **60 000 ms (1 minute) à moins de 3 ms** sans perte de couverture spatiale.

---

## 3. Problématique 2 : Précision Métrologique et Bruit du Capteur ToF

### Le Problème
Le capteur VL53L9CX présente un bruit de mesure gaussien intrinsèque d'environ $\pm 15\text{ à }25\text{ mm}$ ($\sigma = 15\text{ mm}$ dans le simulateur). 
* Si l'on filtre les cellules 2D en ne gardant que le *premier point* tombant dans une case, on conserve une valeur bruitée arbitraire.
* L'algorithme RANSAC pur trace une droite passant strictement par **deux points tirés au hasard**. Si ces deux points sont bruités et proches l'un de l'autre, la droite résultante subit une erreur angulaire importante.
* De plus, le calcul initial de distance entre murs opposés ($|c_1/a_1 - c_2/a_2|$) n'était exact que si les murs étaient strictement alignés sur les axes $X$ et $Y$.

### Les Solutions Envisagées

| Solution | Principe | Avantages | Inconvénients |
| :--- | :--- | :--- | :--- |
| **A. RANSAC pur avec seuil serré (1 cm)** | Exiger que les points soient à moins de $1\text{ cm}$ de la droite tirée. | Élimine les droites mal orientées. | Rejette la majorité des points légitimes du mur à cause du bruit capteur ($\pm 2\text{ cm}$). |
| **B. Régression linéaire ordinaire ($y = mx + p$)** | Minimiser l'erreur verticale sur les *inliers* d'un mur. | Lisse le bruit gaussien. | Échoue mathématiquement (division par zéro) sur les murs verticaux ($x = \text{constante}$). |
| **C. Barycentrage 2D + RANSAC + Total Least Squares (TLS / PCA)** | 1. Moyenne des points par cellule de $3\text{ cm}$.<br>2. Segmentation par RANSAC.<br>3. Régression orthogonale par matrice de covariance. | **Précision sub-centimétrique** ($< 5\text{ mm}$), invariant à l'orientation des murs (y compris verticaux). | Légèrement plus complexe mathématiquement (calcul de valeurs propres 2x2). |

### Solution Retenue et Justification
**La Solution C** a été retenue :
1. **Filtrage statistique par cellule ($3\text{ cm} \times 3\text{ cm}$) :** Chaque cellule calcule le barycentre $(\bar{x}, \bar{y})$ de tous ses impacts et rejette les cellules ayant moins de $3$ points (éliminant les réflexions parasites isolées). L'écart-type du bruit est ainsi divisé par $\sqrt{N}$.
2. **Raffinement Total Least Squares (TLS) :** Une fois les *inliers* d'un mur identifiés par RANSAC, la droite $ax + by + c = 0$ est recalculée par Analyse en Composantes Principales (PCA 2D) en minimisant la somme des carrés des distances **orthogonales** à la droite.

---

## 4. Problématique 3 : Généralisation aux Pièces Non Rectangulaires et Reconstruction de Carte

### Le Problème
La première version de l'analyse géométrique (`reconstructRoom`) présentait trois limitations majeures :
1. Elle imposait `maxLines = 4` et supposait l'existence de deux paires de murs parallèles opposés. Elle échouait sur une pièce en L ($6$ murs), un couloir ou une pièce avec pan coupé à $45^\circ$.
2. Les équations $ax + by + c = 0$ définissent des **droites infinies**, incapables de représenter des cloisons physiques délimitées.
3. Aucun rendu 2D ni export CAO n'existait.

### Les Solutions Envisagées

| Solution | Principe | Avantages | Inconvénients |
| :--- | :--- | :--- | :--- |
| **A. Grille d'occupation matricielle (Occupancy Grid)** | Discrétiser le sol en pixels noirs/blancs (comme en robotique ROS). | Fonctionne pour toute forme, y compris les courbes. | Aspect pixelisé ("escalier"), pas de cotes métriques directes, difficile à éditer en CAO. |
| **B. Extraction polygonale vectorielle ($N$ murs)** | Extraction dynamique de $N$ droites TLS, tri angulaire autour du barycentre, intersections successives et calcul de surface par formule de Shoelace. | **Plan d'architecte vectoriel net**, cotes exactes par mur, surface exacte pour tout polygone simple, export `.svg` natif. | Suppose que les cloisons sont des segments plans (les murs courbes sont approximés par facettes). |

### Solution Retenue et Justification
**La Solution B** a été retenue et implémentée dans `Ransac2D.java` et `Plan2DWindow.java` :
* **Extraction dynamique :** L'algorithme extrait séquentiellement les murs tant qu'un alignement rassemble au moins $40$ cellules barycentrées (jusqu'à $10$ ou $15$ cloisons).
* **Ordonnancement topologique :** Les murs détectés sont triés selon l'angle polaire $\theta = \operatorname{atan2}(y_w - y_c, x_w - x_c)$ de leur centre de gravité par rapport au centre de la pièce.
* **Fermeture et Métrologie :** L'intersection géométrique de chaque paire de murs consécutifs génère les sommets $(V_0, \dots, V_{N-1})$, la longueur euclidienne de chaque segment $[V_i, V_{i+1}]$, et la surface exacte via la **formule du géomètre (Shoelace)** :
  $$S = \frac{1}{2} \left| \sum_{i=0}^{N-1} (x_i y_{i+1} - x_{i+1} y_i) \right|$$

---

## 5. Problématique 4 : Navigation à la Main et Choix des Capteurs SLAM

### Le Problème
Le capteur étant tenu et déplacé à la main dans la pièce, le système doit connaître à chaque instant l'orientation $(\phi, \theta, \psi)$ et la position $(X, Y, Z)$ du boîtier pour ne pas superposer les mesures au mauvais endroit.

### Les Capteurs Évalués

| Capteur | Capacités | Limites physiques rédhibitoires | Décision |
| :--- | :--- | :--- | :--- |
| **Accéléromètre seul** | Mesure le vecteur gravité (donne *roll* et *pitch* à l'arrêt). | Aveugle à la rotation horizontale (*yaw*) ; double intégration de l'accélération pour la position $(X,Y)$ dérive de plusieurs mètres en $< 2\text{ s}$. | **Rejeté seul** |
| **Gyroscope seul** | Mesure la vitesse angulaire sur 3 axes avec grande réactivité. | Dérive angulaire continue dans le temps ; ne connaît pas la verticale absolue. | **Rejeté seul** |
| **Magnétomètre (IMU 9 axes)** | Boussole 3D censée bloquer la dérive en lacet (*yaw*) sur le Nord magnétique. | **Piège en intérieur :** Les armatures métalliques du béton, radiateurs et gaines électriques déforment localement le champ magnétique et tordent le nuage 3D lors des déplacements. | **Exclu** |
| **IMU 6 axes (Accéléro + Gyro)** | Fusion (Madgwick / Kalman) donnant une attitude stable (*roll, pitch, yaw*). | Légère dérive résiduelle en *yaw* sur le long terme ; ne donne pas la translation $(X, Y, Z)$. | **Retenu pour l'orientation** |
| **LiDAR (Scan Matching / ICP)** | Recale géométriquement chaque trame entrante sur la carte existante. | Nécessite une bonne initialisation angulaire pour converger rapidement. | **Retenu pour la translation $(X, Y, Z)$ et le recalage du *yaw*** |

### Architecture de Localisation Retenue
1. **L'IMU 6 axes** fournit l'orientation 3D haute fréquence de la main (sans magnétomètre).
2. **Le LiDAR (via ICP / alignement sur les plans RANSAC)** calcule le déplacement linéaire $(\Delta x, \Delta y, \Delta z)$ de l'opérateur et corrige la dérive lente du gyroscope en s'appuyant sur l'orthogonalité des murs.

---

## 6. Problématique 5 : Intégration de l'IA (YOLO) et Fusion Caméra-LiDAR

### Le Problème
La tranche haute utilisée pour RANSAC ($Z \in [1{,}20\text{ m} ; 2{,}20\text{ m}]$) ignore volontairement le mobilier pour ne pas fausser l'extraction des murs. Le cahier des charges impose d'utiliser **YOLO** pour détecter et nommer les meubles sur le plan 2D. Or, YOLO ne fonctionne pas sur des nuages de points LiDAR bruts (absence de texture RGB et résolution trop faible de $54 \times 42$ zones).

### Les Solutions Envisagées

| Architecture | Description | Avantages | Inconvénients |
| :--- | :--- | :--- | :--- |
| **A. Complex-YOLO sur vue du dessus (BEV)** | Projeter le nuage en image 2D vue du ciel et entraîner un réseau spécifique. | Pas besoin de caméra physique. | Nécessite des milliers de plans annotés, un ré-entraînement lourd et reste peu fiable sur un capteur basse résolution. |
| **B. Inférence YOLO intégrée en Java (ONNX)** | Envoyer le flux vidéo HD vers Java et exécuter le modèle IA dans l'IHM. | Application tout-en-un. | Sature la bande passante réseau, alourdit la JVM et le Garbage Collector, provoque des saccades sur le rendu 3D. |
| **C. Fusion multimodale RVB-D déportée en Python** | Ajouter une caméra RGB solidaire du LiDAR. Python exécute YOLO, projette les points LiDAR dans les boîtes 2D (*Frustum Culling*) et transmet uniquement les objets 3D abstraits à Java. | Exploitation native de PyTorch/Ultralytics, zéro surcharge vidéo sur Java, ancrage métrologique centimétrique grâce au LiDAR. | Nécessite un calibrage caméra-LiDAR ($K$ et $[R \mid T]$) et une fusion des doublons multi-vues. |

### Solution Retenue et Justification
**La Solution C** a été retenue :
* **Projection 3D $\to$ 2D :** Les points 3D du VL53L9CX sont projetés dans le repère pixel de la caméra via sa matrice intrinsèque $K$ et extrinsèque $[R \mid T]$.
* **Extraction du volume :** Les points tombant dans la *bounding box* YOLO (hors sol et hors murs) définissent le centre $(X, Y, Z)$ et l'emprise réelle $(L \times l \times H)$ du meuble.
* **Suppression des doublons (NMS Spatial 3D) :** Un meuble photographié sous 10 angles différents génère 10 détections. Un regroupement spatial fusionne les boîtes de même classe dont les centres sont distants de moins de $40\text{ cm}$ en un objet unique moyenné.

---

## 7. Problématique 6 : Exécution Temps Réel vs Post-Traitement (Offline)

### Le Problème
Exécuter simultanément pendant la marche : la réception LiDAR ($10\text{ Hz}$), le rendu 3D JavaFX, le recalage de trajectoire (ICP), la capture vidéo, l'inférence YOLO et RANSAC expose le système à des pertes de paquets UDP et des ralentissements critiques. De plus, un SLAM strictement temps réel est causal (il ne peut pas corriger a posteriori une dérive de trajectoire).

### Décision Architecturale : Pipeline Hybride (Acquisition Légère + Post-Traitement)
Le système sépare strictement la **phase d'acquisition** de la **phase d'analyse lourde** :

1. **Phase 1 : Pendant le déplacement à la main (Temps réel, sans IA) :**
   * Aucun traitement IA ni optimisation globale n'est exécuté.
   * Le système enregistre sur disque les trames brutes horodatées (`points_scan.bin`), le journal des poses (`poses.csv` associant chaque instant $t$ à $(X, Y, Z, \text{roll}, \text{pitch}, \text{yaw})$) et une image caméra par seconde (`images/img_XXXX.jpg`).
   * JavaFX affiche le nuage 3D en direct uniquement pour le contrôle visuel de l'opérateur.
2. **Phase 2 : À l'arrêt, à la demande de l'utilisateur (Post-traitement / Offline) :**
   * **Optimisation globale de trajectoire :** Recalage fin multi-trames sans contrainte de temps réel.
   * **Script Python externe :** Parcourt le dossier `images/`, exécute YOLO, projette les points LiDAR correspondants grâce à `poses.csv`, fusionne les doublons 3D et écrit un fichier léger `meubles.json`.
   * **Génération CAO JavaFX :** `Ransac2D` extrait les cloisons polygonales sur le nuage consolidé, charge `meubles.json` et génère le plan vectoriel 2D complet coté.

---

## 8. Synthèse : Architecture Finale Retenue

```
┌────────────────────────────────────────────────────────────────────────────────────────┐
│                        1. MATÉRIEL EMBARQUÉ (Boîtier à la main)                         │
│   [ VL53L9CX (dToF 54×42) ]  +  [ IMU 6 axes (sans magnéto) ]  +  [ Caméra RGB ]       │
│                                            │                                           │
│                              [ Microcontrôleur STM32 ]                                 │
└────────────────────────────────────────────┼───────────────────────────────────────────┘
                                             │ USB / Série / UDP (Trames binaires 10 Hz)
                                             ▼
┌────────────────────────────────────────────────────────────────────────────────────────┐
│              2. PHASE 1 : ACQUISITION & ENREGISTREMENT TEMPS RÉEL (Sans IA)             │
│   • Affichage 3D temps réel léger (JavaFX + Voxel Grid) pour contrôle opérateur        │
│   • Enregistrement synchrone sur disque :                                              │
│       ├── points_scan.bin (Distances brutes dToF)                                      │
│       ├── poses.csv       (Timestamp, X, Y, Z, Roll, Pitch, Yaw, ref_image)            │
│       └── images/         (Captures RGB à 1 Hz horodatées)                             │
└────────────────────────────────────────────┼───────────────────────────────────────────┘
                                             │ Clic "Générer le plan final"
                                             ▼
┌────────────────────────────────────────────────────────────────────────────────────────┐
│                   3. PHASE 2 : POST-TRAITEMENT IA & GÉOMÉTRIE (Offline)                │
│                                                                                        │
│   [ Script Python Externe ]                      [ Moteur Géométrique JavaFX ]         │
│   1. Inférence YOLO sur images/                  1. Tranche haute [1.2m - 2.2m]        │
│   2. Projection 3D->2D (K, [R|T], poses.csv)     2. Grille barycentrique 2D (3 cm)     │
│   3. Frustum Culling sur points LiDAR            3. RANSAC 2D séquentiel (N murs)      │
│   4. Fusion multi-vues (NMS spatial 3D)          4. Régression TLS / PCA orthogonale   │
│   5. Export vers meubles.json ──────────────────>5. Fermeture polygonale + Shoelace    │
└────────────────────────────────────────────┼───────────────────────────────────────────┘
                                             │
                                             ▼
┌────────────────────────────────────────────────────────────────────────────────────────┐
│                   4. PHASE 3 : RENDU VECTORIEL & EXPORT (Plan2DWindow)                 │
│   • Plan d'architecte 2D : Cloisons cotées en mètres, surface exacte (m²), périmètre   │
│   • Incrustation des boîtes englobantes du mobilier labellisé (Table, Chaise...)       │
│   • Export au format vectoriel standard (.svg)                                         │
└────────────────────────────────────────────────────────────────────────────────────────┘
```