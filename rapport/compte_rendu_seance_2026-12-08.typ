// Compte rendu de la séance du 8 décembre 2026 : lidar et IMU sur le kit
// Compilation : typst compile compte_rendu_seance_2026-12-08.typ

#set document(title: "Scanner 3D sur STM32N6570-DK : lidar et IMU", author: "Projet SCAN 3D")
#set page(paper: "a4", margin: (x: 2.2cm, y: 2.2cm), numbering: "1 / 1", footer-descent: 30%)
#set text(lang: "fr", size: 10.5pt)
#set par(justify: true, leading: 0.62em)
#set heading(numbering: "1.1")
#show heading.where(level: 1): set text(size: 15pt)
#show heading.where(level: 1): it => block(above: 1.6em, below: 0.8em)[#it]
#show heading.where(level: 2): set text(size: 12pt)
#show raw.where(block: true): it => block(fill: luma(245), inset: 8pt, radius: 3pt, width: 100%, it)
#show raw.where(block: false): it => box(fill: luma(240), inset: (x: 3pt), outset: (y: 3pt), radius: 2pt, it)
#show link: set text(fill: rgb("#1a56a0"))

#let accent = rgb("#2b6cb0")

// Encadré « à quoi ça sert / pour le prototype A »
#let utilite(sert, protoA) = block(
  fill: rgb("#eef4fb"), stroke: (left: 2.5pt + accent), inset: 9pt, radius: 2pt, width: 100%, breakable: false,
)[
  #text(weight: "bold", fill: accent)[À quoi sert cette étape.] #sert \
  #text(weight: "bold", fill: accent)[Dans le prototype A.] #protoA
]

#let resultat(body) = block(
  fill: rgb("#f1f8f1"), stroke: (left: 2.5pt + rgb("#2f855a")), inset: 9pt, radius: 2pt, width: 100%, breakable: false,
)[#text(weight: "bold", fill: rgb("#2f855a"))[Résultat.] #body]


#let limite(body) = block(
  fill: rgb("#fdf3e7"), stroke: (left: 2.5pt + rgb("#b7791f")), inset: 9pt, radius: 2pt, width: 100%, breakable: false,
)[#text(weight: "bold", fill: rgb("#b7791f"))[Non résolu ou non prouvé.] #body]
#let tab(cols, ..c) = block(breakable: false, width: 100%, table(columns: cols, stroke: 0.5pt + luma(190), inset: 5pt, align: left, ..c))
#let barre(lib, s, note, c: accent) = (
  [#lib], box(width: 100%, height: 11pt)[#place(left + horizon, rect(width: s / 1300 * 100%, height: 9pt, fill: c, radius: 1pt))], [#note],
)

#align(center)[
  #v(0.8cm)
  #text(size: 21pt, weight: "bold")[Scanner 3D sur STM32N6570-DK : \ lidar et IMU]
  #v(0.3cm)
  #text(size: 12pt)[Compte rendu de la séance du 8 décembre 2026]
  #v(0.1cm)
  #text(size: 10pt, fill: luma(90))[Projet SCAN 3D, suite de la séance du 1er décembre, préparation du prototype A]
]
#v(0.5cm)

= L'essentiel

Le kit d'évaluation du lidar (*STEVAL-VL53L9*) est arrivé. Il est câblé en fils sur le kit STM32N6570-DK, à côté de la carte Wi-Fi X-NUCLEO-67W61M1 qui reste enfichée. L'IMU (STEVAL-MKI227KA) se branche sur le même bus.

#resultat[
  - *Le lidar mesure* : vraies trames de 54 × 42 zones (2 268 points), envoyées en Wi-Fi au site Scan3D (carte de profondeur et nuage de points 3D).
  - *En I3C, sur son propre bus* (I3C2, connecteur STMod+) : 12,5 MHz, une trame lue en 12 ms, *environ 30 trames/s*, le maximum du capteur.
  - *Caméra et lidar en même temps* : la caméra IMX335 garde l'I2C1, le lidar a son bus. L'écran du kit affiche la carte de profondeur 2D en incrustation dans un coin.
  - *Une horloge externe est obligatoire* : AP CLK à 12,5 MHz exactement, fournie par le kit sur D9.
]

#limite[Distances brutes, pas encore calibrées en millimètres (bibliothèque de traitement ST à intégrer). L'IMU n'est pas encore câblée. Une fois, la montée en vitesse de l'I3C s'est arrêtée à 2,5 MHz (environ 15 trames/s) : un RESET a suffi.]

= Étape 1 : le matériel reçu

La STEVAL-VL53L9 (PCB4600 rév. A) porte le VL53L9CX et tout ce qu'il lui faut : trois régulateurs (2,8 V, 1,8 V et 1,2 V), un oscillateur 12 MHz (désactivé par R25, voir étape 4), des translateurs de niveau et une EEPROM. Elle se branche par une barrette 8 broches (P3V3, SYNC IN, INTR, XSHUT, AP CLK, SCL, SDA, GND). Le cavalier J3 choisit la tension des signaux côté hôte : 1,8 V ou 3,3 V.

#grid(columns: (1fr, 1fr), column-gutter: 8pt,
  figure(image("img_seance_0812/face_capteur.jpg", width: 100%), caption: [Face capteur : le VL53L9CX au centre.]),
  figure(image("img_seance_0812/face_barrette.jpg", width: 100%), caption: [Face arrière : régulateurs, cavalier J3, barrette.]),
)

*Pas de nappe.* ST prévoit de relier cette carte au connecteur caméra CN14 du kit par une nappe (sortie MIPI CSI, manuel UM3655). Ce connecteur est pris par la caméra IMX335. On passe donc par la barrette, comme le fera la carte fille A.

*Pas de LED.* La carte n'en a aucune (nomenclature ST vérifiée), et le laser est en infrarouge (940 nm). Rien ne s'allume à la mise sous tension : c'est normal.

= Étape 2 : câblage sur le kit

La carte Wi-Fi reste enfichée sur les connecteurs Arduino du kit. Les fils se branchent sur ses connecteurs du dessus, qui reprennent les broches du kit. Le cavalier *J3 du lidar est mis sur 3V3*, car les entrées-sorties de l'Arduino du kit sont en 3,3 V.

Câblage de départ, en I2C (SCL et SDA passent ensuite sur le STMod+, étape 6) :

#tab((auto, auto, 1fr),
  [*Lidar (barrette)*], [*Kit*], [*Remarque*],
  [P3V3], [3V3], [Alimentation de la carte lidar.],
  [GND], [GND], [],
  [SCL], [D15 (PH9)], [Bus I2C1 du kit, pull-ups de 1,5 kΩ déjà présentes.],
  [SDA], [D14 (PC1)], [Même bus.],
  [XSHUT], [D7 (PD6)], [Mise en marche du capteur.],
  [INTR], [D4 (PH5)], [Trame prête (active à 0).],
  [AP CLK], [D9 (PE14)], [Horloge 12,5 MHz, obligatoire (étape 4).],
  [SYNC IN], [rien], [],
)

*L'IMU se branche sur les mêmes D14/D15.* Une petite breadboard porte 4 lignes communes (3V3, GND, SDA, SCL) où se branchent le lidar et l'IMU :

#tab((auto, auto),
  [*IMU (DIL24)*], [*Kit*],
  [VDD (1), VDDIO (2), CS (23)], [3V3],
  [GND (13), SDO/SA0 (22)], [GND, adresse 0x6A],
  [SCL (20)], [D15],
  [SDA (21)], [D14],
)

Chaque capteur a sa propre adresse sur le bus : 0x29 pour le lidar, 0x6A pour l'IMU.

#utilite(
  [Valider le lidar et l'IMU avec le kit et la carte Wi-Fi avant de fabriquer la carte fille.],
  [Mêmes broches que la carte fille A pour le bus (D14/D15) et INTR (D4). Seul XSHUT change : D8 sur la carte A, mais D8 est pris par le bouton de la carte Wi-Fi, d'où D7 pour ces essais. D3, D5, D6, D8 et D10 à D13 sont réservés à la carte Wi-Fi.],
)

#limite[Le 3V3 de l'Arduino alimente maintenant le lidar et la carte Wi-Fi. Courant disponible non mesuré : si le kit redémarre quand les deux fonctionnent, c'est la première piste.]

= Étape 3 : logiciel

*Test de câblage.* Un petit programme, ajouté à la démo Wi-Fi caméra, scanne le bus avec XSHUT à 0 puis à 1. Le lidar doit apparaître à 0x29 seulement quand XSHUT est à 1. Le programme lit aussi l'identifiant de l'IMU (0x70) et vérifie 1 g au repos. Code et guide : `test_lidar_imu_DK/`.

*Driver du lidar.* Le VL53L9CX ne mesure rien sans le driver ST, qui charge son firmware au démarrage. X-CUBE-53L9A1 v1.1.0 a été téléchargé sur st.com. Il est écrit pour une NUCLEO-H563ZI en I3C. ST a annoncé une version pour le STM32N6570-DK, sans date. On adapte donc la couche plateforme au kit : d'abord en I2C pour valider le démarrage et lire des trames, puis en I3C pour le débit.

#limite[*Bus partagé avec la caméra.* Dans le BSP de ST, la caméra IMX335 est pilotée par l'I2C1 du kit (PH9/PC1), donc par les mêmes broches que D14/D15. En I2C, le partage marche si les accès ne se chevauchent pas. En I3C à 12,5 MHz, il faudra vérifier que l'IMX335 le tolère, ce qui vaut aussi pour la carte fille A.]

= Étape 4 : faire démarrer le capteur

*Le capteur ne répondait pas à 0x29.* Les seules adresses vues sur le bus étaient 0x55 et 0x5D : c'est l'EEPROM de la carte STEVAL, pas le capteur. La cause : sur cette carte, l'oscillateur intégré est désactivé (R25). Le VL53L9CX attend donc son horloge sur la broche *AP CLK*.

- L'horloge doit valoir *12,5 MHz exactement*, la valeur de ST pour la STEVAL. Avec 11,76 MHz, le démarrage restait bloqué.
- Elle vient du timer TIM1, voie 4, sur *D9 (PE14)* : 200 MHz / 16. La sortie MCO2 sur PC9 (STMod+) a été essayée, sans aucun signal.
- En I2C, le bus passe à 100 kHz, avec filtre numérique et nouvelles tentatives. À 400 kHz, les fils volants donnaient des erreurs.

#resultat[Le capteur démarre, charge son firmware (environ 2 s en I2C) et envoie de vraies trames au site. Débit en I2C : environ 0,7 trame/s, trop lent pour un scanner.]

#limite[*Piège.* Quand le lidar échoue, le firmware envoie des trames simulées : une sphère rouge devant un mur, à exactement 30 trames/s. Il ne faut pas la confondre avec de vraies mesures.]

= Étape 5 : passage en I3C

Sur les mêmes fils (PH9/PC1), le lidar reçoit une adresse dynamique (RSTDAA puis ENTDAA, adresse 0x52, réglages de ST). Son firmware se charge alors en 84 ms, au lieu de 2 s.

#tab((auto, auto, 1fr),
  [*Montage*], [*Vitesse I3C*], [*Résultat*],
  [Lidar seul, I2C], [100 kHz (I2C)], [0,7 trame/s],
  [Lidar seul, I3C], [1 MHz], [6,4 trames/s],
  [Lidar seul, I3C], [5 MHz], [20 trames/s (erreurs à 6,25 MHz)],
  [Lidar + module caméra, même bus], [—], [Échec : erreur 0x11 (SDA), retour aux trames simulées],
)

#figure(image("img_seance_0812/site_main_lidar.jpg", width: 100%), caption: [Site Scan3D : la main devant le lidar, en vraies mesures I3C. À gauche la carte de profondeur (rouge = proche, bleu = loin), à droite le nuage de points 3D (1 544 zones valides).])

Le module caméra se trouve sur le même I2C1 que D14/D15 (IMX335 à 0x1A, ISM330DLC à 0x6A, VL53L5CX à 0x29). Avec lui sur le bus, l'I3C décroche, même avec des impulsions hautes réduites à 40 ns.

= Étape 6 : deux bus, caméra et lidar ensemble

*Solution.* Le lidar passe sur le contrôleur *I3C2*, sorti sur le connecteur *STMod+* (CN4) du kit. La caméra garde l'I2C1. C'est l'architecture prévue pour la carte fille A, où le lidar a son propre bus.

#tab((auto, auto, 1fr),
  [*Lidar*], [*Kit*], [*Remarque*],
  [SCL], [STMod+ broche 8 (PH7)], [Au lieu de D15.],
  [SDA], [STMod+ broche 11 (PC11)], [Au lieu de D14. Broche en face de la broche 1.],
  [AP CLK], [D9 (PE14)], [Inchangé, 12,5 MHz.],
  [XSHUT, INTR], [D7, D4], [Inchangés.],
  [P3V3, GND], [3V3, GND], [Inchangés.],
)

Les pull-ups internes du STM32 suffisent. *Attention : les broches 6 et 15 du STMod+ sont en +5 V.*

#resultat[I3C2 à *12,5 MHz*, une trame lue en 12 ms, *30 à 32 trames/s* mesurées (2 890 trames en 89 s). La caméra tourne en même temps, et l'écran du kit affiche la carte de profondeur en incrustation (216 × 168 pixels, rafraîchie 10 fois par seconde, environ 0,5 Ko de RAM).]

#figure(image("img_seance_0812/ecran_kit_lidar.jpg", width: 92%), caption: [Écran du kit : nuage de points du lidar en vraies mesures (rouge = proche, bleu = loin), carte de profondeur 2D incrustée dans le coin, 31 trames/s. Ici la caméra n'avait pas démarré (« Cam - »), d'où le nuage en fond, corrigé ensuite (voir ci-dessous).])

*Trois corrections logicielles ont été nécessaires :*
+ *Partager le processeur.* À 30 trames/s, la tâche lidar occupait tout le processeur : la caméra et l'écran étaient figés. Elle rend maintenant la main entre deux lectures.
+ *Attentes trop courtes.* Une attente de « 1 ms » pouvait durer presque 0. Le driver ST, qui tente 60 fois à 1 ms d'intervalle au lancement des mesures, abandonnait (code -5, délai dépassé). Chaque attente dure maintenant au moins le temps demandé.
+ *Ordre de démarrage.* Si le lidar tourne déjà à plein régime, la configuration de l'IMX335 (environ 200 écritures I2C) échoue. Le lidar attend maintenant que la caméra soit prête (4 s au plus) avant de lire en continu.

#utilite(
  [Montrer que le lidar tient sa cadence maximale à côté de la caméra, sur le kit, avant de fabriquer la carte fille.],
  [Lidar sur un bus I3C dédié, AP CLK à 12,5 MHz fournie par une sortie timer du STM32 (l'oscillateur de la STEVAL ne servira pas), et démarrage de la caméra avant le flux lidar.],
)

= Où trouver le travail

- *Code et guide* : dossier `test_lidar_imu_DK/` du dépôt, branche `module_LIDAR` (commit 3616afd, à pousser). La section 7 du guide détaille le branchement STMod+.
- *Binaire validé* : `~/scan3d_build/version_i3c2_stmod_v5/` sur le Mac.

= Suite

- Intégrer la bibliothèque de traitement ST pour avoir des distances calibrées en millimètres.
- Câbler l'IMU (STEVAL-MKI227KA) et vérifier son identifiant et 1 g au repos.
- Mesurer le courant pris sur le 3V3 du kit avec le lidar et la carte Wi-Fi.
- Reporter sur le schéma de la carte fille A : bus I3C dédié au lidar et horloge AP CLK à 12,5 MHz.

