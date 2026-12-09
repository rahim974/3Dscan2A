// Compte rendu du 9 décembre 2026 : Wi-Fi, flux couleur et UDP
// Compilation : typst compile rapport_wifi_udp_2026-12-09.typ


#set document(title: "Scanner 3D : Wi-Fi, flux couleur et UDP", author: "Projet SCAN 3D")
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


#align(center)[
  #v(0.8cm)
  #text(size: 21pt, weight: "bold")[Scanner 3D sur STM32N6570-DK : \ Wi-Fi, flux couleur et UDP]
  #v(0.3cm)
  #text(size: 12pt)[Compte rendu de la séance du 9 décembre 2026]
  #v(0.1cm)
  #text(size: 10pt, fill: luma(90))[Projet SCAN 3D, suite de la séance du 8 décembre]
]
#v(0.5cm)

= L'essentiel

Kit STM32N6570-DK + X-NUCLEO-67W61M1 (module ST67W611M, firmware 2.0.89), lidar VL53L9 en I3C sur STMod+, caméra IMX335. Le DK crée le réseau Wi-Fi « Scan3D-DK » (10.19.96.1) ; le PC (10.19.96.2) reçoit avec `recepteur_scan3d.py` et affiche la page `http://127.0.0.1:8080`.

#resultat[
  - *Photo 800×600 en JPEG matériel* (qualité 75) : environ 29 Ko, encodée en 240 ms, envoyée en 0,4 s sans arrêter le lidar.
  - *Flux couleur JPEG horodaté* : 320×240 à environ 9 images/s, réglable (`s3d_flux <ms> <qualité> <largeur 160..640>`).
  - *Nuage de points coloré par la caméra* sur la page web : projection réglable (champ, décalages, rotations, miroirs), zones hors image en gris.
  - *Lidar et couleur passés en UDP* : environ 6 fois plus de pixels couleur par seconde à cadence lidar égale (30 trames/s).
]

= Mesures du lien Wi-Fi

Le module et le SPI ne sont pas la limite : iperf UDP atteint 7,6 Mbit/s (SPI à 40 MHz), 6,5 Mbit/s à 20 MHz. Notre envoi TCP plafonnait à environ 2,5 Mbit/s, car chaque envoi attend l'accusé de réception.

#tab((auto, auto, auto, auto, auto),
  [*Mode*], [*Lidar*], [*Couleur*], [*Débit*], [*Pertes*],
  [TCP (avant)], [30,5 trames/s], [160×120, 5-6 images/s], [2,5 Mbit/s], [–],
  [UDP (après)], [30,3 trames/s], [320×240, 8,9 images/s], [2,9 Mbit/s], [0 sur l'essai, 0,4 % sur 110 s],
)

= Passage en UDP

#utilite[Libérer le Wi-Fi pour envoyer plus de couleur sans ralentir le lidar.][Même principe pour le prototype : flux temps réel en UDP, données à garder intactes en TCP.]

- Trames lidar et images couleur découpées en datagrammes de 1 470 o (en-tête 24 o : type, morceau, nombre de morceaux, numéro, temps, taille), envoyés sans attente vers le port 5004 du PC.
- Le PC réassemble, jette les messages incomplets et compte les pertes (affichées sur la page).
- La photo HD et les commandes restent en TCP ; un signe de vie TCP part chaque seconde.
- `s3d_udp 0` revient au tout-TCP (à la reconnexion).

= Points ouverts

#limite[
  - *640×480* : pas encore mesuré (le Mac avait quitté Scan3D-DK pendant l'essai). Couper la connexion automatique aux autres réseaux pendant les essais.
  - *Lidar à 20-21 trames/s par moments* : au démarrage, la vitesse I3C retombe à 5 MHz au lieu de 12,5 MHz quand le câble STMod+ est limite (« I3C1: erreur -5 »). Câble à fiabiliser ; vérifier « vitesse I3C retenue 12500000 Hz ».
  - *Coupures « Failed to send command » du module Wi-Fi* : quelques-unes par heure, reprise automatique.
  - *Mise à jour du module en 2.0.106 (FOTA)* : essayée, non aboutie. Le module refuse d'ouvrir la connexion de téléchargement (« Could not set Receive buffer size »), même avec un tampon réduit à 9 Ko. Aucun dégât : il reste en 2.0.89. QConn_Flash n'est pas utilisable ici (Windows/Ubuntu + carte NUCLEO). Mise en attente.
  - *Écran du DK* : le débit affiché ne compte que les trames lidar (≈ 2,2 Mbit/s à 30 trames/s).
]

= Pistes suivantes

+ Photo 3D : trame lidar + photo HD → nuage coloré exporté en `.ply` (côté PC, sans reflash).
+ Densifier le nuage grâce à l'image (interpolation guidée 54×42 → 320×240), puis profondeur par IA recalée sur le lidar.
+ Enregistrer les scans (trames et images horodatées) pour l'IA et la texture.
+ Assembler plusieurs vues : nécessite l'IMU (pas encore disponible).
+ Calibrer caméra ↔ lidar avec une mire.

= Fichiers (sur le Mac, hors dépôt)

- Firmware en service : `~/scan3d_build/version_udp_fota/` (UDP + tampon HTTP 9 Ko), flash par `flasher.sh`.
- Version UDP d'origine et résultats de l'essai : `~/scan3d_build/version_udp/`.
- Récepteur, page et essai : `~/scan3d_build/recepteur/pc/` (`recepteur_scan3d.py`, `interface_scan3d.py`, `essais_udp.py`).
- Journaux de la mise à jour du module : `~/scan3d_build/maj_ncp_2.0.106/`.
- Rappel : signer avec `-align`, sinon écran noir au démarrage.
