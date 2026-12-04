// Compte rendu de la séance du 1er décembre 2026 : démo autonome, caméra et reconstruction 3D
// Compilation : typst compile compte_rendu_seance_2026-12-01.typ

#set document(title: "Scanner 3D sur STM32N6570-DK : Wi-Fi, caméra et reconstruction 3D", author: "Projet SCAN 3D")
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
// Une zone mémoire dessinée à l'échelle : liste de (taille en Ko, couleur, texte)
#let zone(titre, total, ..parts) = block(breakable: false, width: 100%, {
  [#text(size: 9pt, weight: "bold")[#titre]]
  v(-0.5em)
  box(width: 100%, height: 20pt, stroke: 0.6pt + luma(120), clip: true)[
    #grid(columns: parts.pos().map(p => p.at(0) * 1fr), rows: 20pt,
      ..parts.pos().map(p => rect(width: 100%, height: 100%, fill: p.at(1), stroke: none, inset: 2pt, align(center + horizon, text(size: 7.5pt)[#p.at(2)]))))
  ]
})
#let vide = luma(245)

#align(center)[
  #v(0.8cm)
  #text(size: 21pt, weight: "bold")[Scanner 3D sur STM32N6570-DK : \ Wi-Fi, caméra et reconstruction 3D]
  #v(0.3cm)
  #text(size: 12pt)[Compte rendu de la séance du 1er décembre 2026]
  #v(0.1cm)
  #text(size: 10pt, fill: luma(90))[Projet SCAN 3D, suite des essais Wi-Fi du 24 novembre, préparation du prototype A]
]
#v(0.5cm)

= L'essentiel

Le kit STM32N6570-DK, avec la carte Wi-Fi X-NUCLEO-67W61M1, envoie des trames de profondeur à un Mac tout en affichant sa caméra. Les trames lidar sont encore *simulées*.

#resultat[
  - *Plus d'adresse IP compilée* : le kit trouve le Mac seul, avec un code secret.
  - *Flux plus stable* : une connexion unique de *20 min 15 s* sur USB (3,37 Mbit/s en moyenne, 3 trames abîmées). Sur batterie, environ *36 min sans redémarrage*, 5 coupures rattrapées sans redémarrer.
  - *Cause très probable des gels trouvée* (code ST du port SPI) et corrigée.
  - *Caméra IMX335 et Wi-Fi ensemble* : 30 images/s, 0 image perdue pendant les relevés.
  - *Photos* 800 × 600 envoyées par le kit, *interface en direct* sur le Mac.
  - *Première reconstruction 3D*, par photogrammétrie : 29 photos sur 30 placées.
  - *Le kit crée son propre Wi-Fi* : environ *88 trames/s régulières* et 0 trame abîmée, contre environ 31 trames/s en rafales via le partage d'un iPhone.
]

#limite[Des erreurs sur le bus SPI du module Wi-Fi ont été vues (coupures, trames abîmées). La carte Wi-Fi ne s'enfonçait pas à fond, gênée par la fiche du câble ST-LINK : le kit est maintenant alimenté par USB1 (voir étape 5).]

#outline(title: "Sommaire", indent: 1.2em, depth: 1)

= Montage et méthode

#tab((auto, 1fr),
  [*Élément*], [*Rôle*],
  [STM32N6570-DK], [Kit : STM32N6 (Cortex-M55, NPU), écran 5", caméra IMX335, ST-LINK.],
  [X-NUCLEO-67W61M1], [Module Wi-Fi ST67W611M1 (firmware 2.0.89, non modifié), SPI à 40 MHz. Module prévu sur la carte fille A.],
  [Mac M1 (8 Go)], [Compilation, flash, récepteur des trames, interface, reconstruction.],
  [Téléphone, batterie], [Partage Wi-Fi 2,4 GHz au début, remplacé par le point d'accès du kit (étape 5) ; batterie USB-C.],
)

Pour flasher : BOOT1 côté H, couper l'USB, flasher à `0x70000000`, remettre BOOT1 côté L, couper l'USB. Le code est dans `docs/test_wifi_DK/demo_scan3d_camera/` (branche `module-wifi`) ; `creer_projet_scan3d.py` recrée le projet. Les mots de passe ne figurent pas ici.

= Étape 1 : le kit trouve le PC tout seul

Le Mac envoie une balise UDP. Le kit répond par une question avec un nombre aléatoire, le Mac prouve qu'il connaît le code secret (HMAC-SHA256), puis le kit ouvre la connexion TCP. L'adresse du Mac a changé plusieurs fois sans aucune recompilation.

#tab((1.2fr, 2fr, 2fr),
  [*Défaut*], [*Cause*], [*Correction*],
  [Question jamais reçue], [Une socket UDP liée de ce pilote n'émet que vers un pair qui lui a déjà écrit.], [Le Mac appelle chaque adresse du petit sous-réseau ; le kit répond.],
  [Redémarrages en boucle], [`W6X_Net_Close` ne ferme pas une socket UDP en écoute.], [`W6X_Net_Shutdown`, socket gardée entre deux essais.],
  [« PC introuvable »], [Économie d'énergie du module : le Mac ne le joignait plus (conclusion tirée de l'essai `powersave 0`).], [Économie d'énergie coupée au démarrage.],
)

#resultat[Mac trouvé en 3 à 5 s à chaque démarrage observé. Débit médian passé d'environ 29 à plus de 50 trames/s.]

= Étape 2 : stabilité du flux

*Gel complet.* La carte se figeait, écran fixe et console muette. Dans `spi_port.c` (code ST), une erreur matérielle du SPI appelait `Error_Handler()`, qui coupe les interruptions et boucle sans fin. Corrections : l'erreur est comptée, la réception DMA passe par un tampon aligné sur le cache, un chien de garde matériel (8 s) redémarre la carte, et une « boîte noire » écrit la cause d'un arrêt au démarrage suivant. Pendant la connexion de 20 min 15 s, 5 erreurs SPI ont été comptées sans gel.

*Coupures.* Des messages SPI arrivent abîmés (0x2aab au lieu de 0x55aa, par exemple) et un envoi échoue. Le kit tente maintenant une simple reconnexion, et ne redémarre qu'après deux échecs en 30 s. Essai à 20 MHz : pire que 40 MHz, mais la carte avait été manipulée entre les deux ; 40 MHz est conservé.

#figure(
  kind: image,
  block(width: 100%, inset: 4pt)[
    #set text(size: 9pt)
    #grid(columns: (4.6cm, 1fr, 2.6cm), row-gutter: 5pt, column-gutter: 6pt, align: (right + horizon, left + horizon, left + horizon),
      ..barre([Premier flux, USB], 325.5, [325 s, gel], c: rgb("#c05621")),
      ..barre([Premier essai batterie], 300.4, [300 s au mieux], c: rgb("#c05621")),
      ..barre([SPI à 20 MHz, USB], 53.4, [53 s au mieux], c: rgb("#c53030")),
      ..barre([Retour à 40 MHz, USB], 543.3, [543 s]),
      ..barre([Avec caméra, USB], 359.3, [359 s]),
      ..barre([Port SPI corrigé, USB], 1215.7, [1 216 s], c: rgb("#2f855a")),
      ..barre([Port SPI corrigé, batterie], 1027.7, [1 028 s, coupure], c: rgb("#2f855a")),
    )
  ],
  caption: [Durée de connexions représentatives. Vert : firmware corrigé.],
)

#utilite(
  [Un scanner autonome doit survivre à une erreur isolée sans redémarrer.],
  [Reprendre ces corrections. Vérifier la hauteur de la carte fille au-dessus de l'USB-C avant fabrication. Adapter `SPI_RDY` (D2, PD0) et `CHIP_EN` (D7, PD6).],
)

= Étape 3 : écran et caméra

*Caméra.* Le code de Seb (branche `Note-de-Seb`) devient une tâche FreeRTOS : horloges recalculées (PLL1 à 1600 MHz au lieu de 1200), interruptions en priorité 8, et une caméra absente n'arrête plus la démo. Balance des blancs interpolée entre les profils ST, car l'algorithme d'origine donnait un blanc jaune. Résultat : 30,4 images/s, 0 perdue, 0 erreur sur le premier relevé, Wi-Fi actif.

*Bouton USER1.* Appui court : menu suivant (Connexion, Caméra, aucun). Appui long : photo. Il ne répondait qu'une fois car PC13 n'avait pas la résistance de rappel du BSP de ST.

#grid(columns: (1fr, 1fr), column-gutter: 8pt,
  figure(image("img_seance_0112/ecran_connexion.jpg", width: 100%), caption: [Menu Connexion : 5,13 Mbit/s, 70,5 trames/s, 0 erreur.]),
  figure(image("img_seance_0112/ecran_camera.jpg", width: 100%), caption: [Menu Caméra : 30,5 images/s, 0 perdue, Wi-Fi actif.]),
)

= Étape 4 : interface et photos

Le récepteur (`recepteur_scan3d.py --web`) affiche en direct, sur le Mac seulement, la carte de profondeur reçue, le débit, la dernière photo et la console du kit. Une photo 800 × 600 est prise par le second canal de la caméra, sans arrêter l'affichage, puis envoyée en TCP avec un contrôle CRC-32 : prise en 51 ms, envoyée en 3,2 s. Une photo abîmée est refusée (3 refusées pour 30 gardées sur batterie).

#figure(image("img_seance_0112/interface.jpg", width: 78%), caption: [Interface en direct, kit sur batterie. La carte de profondeur est simulée.])

#pagebreak()
= Étape 5 : le kit crée son propre réseau Wi-Fi

*Avant.* Le Mac et le kit passaient par le partage de connexion d'un iPhone. Chaque trame traverse donc deux fois l'air (kit vers iPhone, puis iPhone vers Mac), et l'iPhone met parfois son partage en veille. Le débit montait et descendait sans cesse : trous de 2 à 3 s, puis rafales.

*Carte Wi-Fi bien enfoncée.* La fiche du câble branché sur le port ST-LINK (CN6) empêchait la carte Wi-Fi de descendre à fond sur les connecteurs Arduino. Le kit est maintenant alimenté par *USB1* (CN18), qui est dégagé. Il faut pour cela déplacer le *capuchon (cavalier) JP2*, sur la face des connecteurs Arduino, près du port ST-LINK : broches 1-2 (5V_STLK) pour le ST-LINK, *3-4 (5V_USB_SNK) pour USB1*. Pour flasher, on remet le capuchon sur 1-2 et on rebranche le ST-LINK. Résultat : plus de déconnexion, mais le débit restait irrégulier. Le contact n'était donc pas la cause des trous.

*Point d'accès.* Le module ST67W611M1 sait créer un réseau (`W6X_WiFi_AP_Start`, jusqu'à 4 appareils). Le kit crée maintenant le réseau *Scan3D-DK* (WPA2, canal 6). Le Mac s'y connecte, puis la recherche du PC et l'interface marchent sans changement. Le mode « client d'un réseau existant » a été retiré du firmware.

#tab((1.6fr, 1fr, 1fr),
  [*Même endroit, kit sur USB1*], [*Partage iPhone*], [*Point d'accès du kit*],
  [Trames reçues], [5 182 en 168 s], [11 500 en 131 s],
  [Moyenne], [≈ 31 trames/s, en rafales], [*≈ 88 trames/s*, régulier],
  [Trames abîmées], [4], [*0*],
  [Déconnexions], [0], [0],
)

#resultat[Le relais par l'iPhone était la cause des trous. Le kit en point d'accès donne près de 3 fois plus de trames, de façon régulière, et marche sans aucun réseau (salle, démonstration).]

#limite[Tant qu'il est sur Scan3D-DK, le Mac n'a plus Internet par le Wi-Fi. La portée dépend de la petite antenne du module : non mesurée. Ces chiffres sont obtenus avec un capteur simulé sans cadence imposée, pour mesurer la marge.]

*Cadence normale.* Le capteur simulé est revenu à *30 trames/s* par défaut, la cadence visée du lidar (la commande `s3d_cadence 1` retire la limite pour un test de marge). Essai : 29,8 trames/s, 2,17 Mbit/s, courbe plate, 0 trame abîmée. Le kit ne redémarre plus tant qu'aucun appareil n'est connecté à Scan3D-DK.

*Endurance.* À 30 trames/s en point d'accès : *30 min 25 s* sur une seule connexion (batterie sur USB1, câble ST-LINK relié au Mac), puis *34 min 24 s* sur batterie seule (ST-LINK débranché) avec une seule reconnexion, rattrapée automatiquement. Dans les deux cas : 0 trame abîmée, environ 1,5 % de trames perdues.

#limite[*Câble ST-LINK.* Débrancher le ST-LINK pendant que le kit tourne sur batterie le bloque : écran éteint, et le bouton RESET ne le relance pas. Cause probable (non prouvée) : le circuit ST-LINK, privé d'alimentation, tient mal la broche de reset (NRST) du STM32N6. Règle pratique : brancher le ST-LINK avant d'allumer, ou démarrer sans lui. Pour la carte fille, tirer NRST vers le haut (résistance et condensateur) près du STM32N6.]

#limite[*Récepteur sur le Mac.* Après une coupure du flux, le récepteur déjà lancé peut ne plus recevoir les questions du kit (vu le 03/12). Le kit se relance alors toutes les 30 s sans succès ; relancer l'app Scan3D débloque. Piste : l'autorisation « Réseau local » de macOS. Correction envisagée : en point d'accès, l'adresse du kit étant fixe (10.19.96.1), le Mac se connecterait directement au kit.]

= Comment la mémoire est découpée <memoire>

Le STM32N6 n'a pas de Flash interne : le programme est rangé dans la Flash externe, copié en RAM au démarrage, puis exécuté en RAM. Tailles relevées sur le firmware actuel.

#zone([AXISRAM1 et début d'AXISRAM2 : données du programme, 1 536 Ko (77 % utilisés)], 1536,
  (937.5, rgb("#bcd7f2"), [photo 937,5 Ko]), (195.3, rgb("#c9e6cf"), [tas 195 Ko]), (45.3, rgb("#f3d9a8"), []), (357.9, vide, [libre 358 Ko]))
#zone([Suite d'AXISRAM2 : code et constantes, 511 Ko (45 % utilisés)], 511,
  (227.4, rgb("#d9cdee"), [programme 227 Ko]), (283.6, vide, [libre 284 Ko]))
#zone([AXISRAM3 à 6 : écran, 1 792 Ko (84 % utilisés)], 1792,
  (750, rgb("#bcd7f2"), [fond (caméra) 750 Ko]), (18, vide, []), (750, rgb("#c9e6cf"), [menus et bandeau 750 Ko]), (274, vide, [libre 274 Ko]))

#v(0.4em)
#tab((auto, auto, 1fr),
  [*Mémoire*], [*Taille*], [*Usage actuel*],
  [RAM interne, données], [1 536 Ko], [Photo 960 000 o ; tas FreeRTOS 200 000 o ; trois trames de 9 092 o ; divers (zone orange).],
  [RAM interne, code], [511 Ko], [Programme et constantes, environ 227 Ko.],
  [RAM interne, écran], [1 792 Ko], [Deux calques 800 × 480 sur 2 octets : 768 000 o chacun.],
  [Flash externe (XSPI2)], [128 Mo], [Image signée du firmware : 234 688 o à `0x70000000`. Le reste est libre.],
  [PSRAM externe (XSPI1)], [32 Mo], [*Non utilisée.*],
)

*Les tâches.* Chaque tâche a sa pile, prise dans le tas de 200 000 octets. « Utilisé » est le maximum mesuré, quand il l'est.

#tab((1.5fr, auto, auto, auto, 1.8fr),
  [*Tâche*], [*Priorité*], [*Pile*], [*Utilisé*], [*Rôle*],
  [Réseau (`s3d_net`)], [40], [8 192 o], [1 240 o], [Wi-Fi, découverte, envoi TCP.],
  [Bouton (`s3d_btn`)], [30], [1 024 o], [non mesuré], [Lecture de USER1.],
  [Capteur simulé (`s3d_capt`)], [18], [2 048 o], [216 o], [Fabrique les trames (remplacé par le lidar).],
  [Caméra (`s3d_cam`)], [14], [8 192 o], [1 064 o], [Capteur, exposition, couleurs, photo.],
  [Écran (`s3d_lcd`)], [12], [6 144 o], [880 o], [Menus, chien de garde.],
  [Pilote Wi-Fi ST], [53 et 54], [768 et 2 048 o], [non mesuré], [Bus SPI et messages du module.],
  [Application ST, mise à jour], [24], [4 096 et 1 800 o], [non mesuré], [Démarrage du module, service FOTA.],
  [Console, journal], [5 et 25], [2 048 et 256 o], [non mesuré], [Commandes et messages série.],
)

Après démarrage, environ 151 000 o du tas restent libres (minimum relevé : 143 224 o). Les piles ont donc de la marge ; *ce sont les images qui remplissent la mémoire*.

#utilite(
  [Savoir ce qui reste avant d'ajouter l'IA.],
  [D'après ST, le NPU travaille surtout dans AXISRAM3 à 6, occupées ici par l'écran (à vérifier dans la documentation). Pistes : réduire le calque des menus à une bande, déplacer un calque ou les poids du réseau en mémoire externe, libérer la photo (960 000 o).],
)

= D'une image à la 3D : trois méthodes

== Ce que nous avons fait : la photogrammétrie

Nous avons reconstruit un casque audio à partir de 30 photos de la caméra du kit, prises sur batterie en tournant autour. La technique est la *photogrammétrie* (structure à partir du mouvement, puis stéréo multi-vues). Le logiciel est Object Capture (Apple), lancé par `reconstruction_3d/reconstruire.swift` sur le Mac.

#block(breakable: false)[
+ *Points communs* : le logiciel repère les mêmes détails d'une photo à l'autre.
+ *Position de la caméra* : leur décalage donne la position de chaque prise de vue.
+ *Relief et couleur* : la profondeur est calculée par triangulation, puis un maillage est construit et la couleur est plaquée dessus.
]

Aucune matrice de profondeur n'est fournie en entrée, et le NPU n'est pas utilisé.

#figure(image("img_seance_0112/modele_vues.jpg", width: 48%), caption: [Modèle du casque sous six angles (15 538 triangles), `reconstruction_3d/casque/casque.usdz`.])

#limite[Modèle reconnaissable, mais sans échelle en millimètres et sans mesure de référence ; reflets figés, dessous absent. L'objet, noir et brillant, était un cas difficile.]

== L'essai avec une seule photo : la profondeur monoculaire

Un réseau de neurones (par exemple Depth Anything) reçoit *une* photo et estime la distance de chaque pixel, d'après ce qu'il a appris sur d'autres images. La sortie est une matrice de profondeur, mais *devinée et relative* : elle dit ce qui est plus près ou plus loin, sans millimètres. Une seule vue ne montre pas les faces cachées, donc pas d'objet 3D complet.

*Essai.* Depth Anything V2 Small (Core ML, modèle de 49,8 Mo publié par Apple, licence Apache 2.0) sur cinq photos du kit, sur le Mac : environ 35 ms par photo après chargement, matrice de 518 × 392 valeurs. Programme : `reconstruction_3d/profondeur_photo.swift`.

#figure(image("img_seance_0112/profondeur_monoculaire.jpg", width: 92%), caption: [Profondeur du casque devinée à partir d'une seule photo (rouge = proche, bleu = loin, sans échelle). À gauche, matrice de l'IA, 518 × 392. À droite, la même réduite à 54 × 42, la taille du lidar.])

#limite[Contours de l'objet très nets, y compris sur un objet noir et brillant. Mais chaque photo a sa propre échelle, et aucune distance n'a été vérifiée. Ce modèle est celui du Mac : rien n'indique qu'une version tienne sur le NPU.]

== Ce qui est visé : la matrice de profondeur du lidar

Dans le prototype A, le lidar *mesure* une matrice de 54 × 42 distances (2 268 points) en millimètres. Le PC assemble les matrices de plusieurs vues en un objet 3D, avec l'aide de l'IMU.

#tab((1.3fr, 1.2fr, 1.2fr, 1.4fr),
  [], [*Photogrammétrie*], [*Une photo + IA*], [*Prototype A (visé)*],
  [Entrée], [30 photos], [1 photo], [lidar, plus image],
  [Matrice de profondeur], [calculée par le logiciel], [devinée, relative], [*mesurée, en mm*],
  [Résultat], [objet 3D coloré], [une vue en relief], [objet 3D à l'échelle],
  [Où], [Mac], [Mac], [IA sur le kit, assemblage sur PC],
  [État], [fait], [essayé sur le Mac], [lidar pas encore branché],
)

*Pourquoi combiner les deux matrices.* Celle de l'IA est beaucoup plus fine : 518 × 392, soit environ 203 000 valeurs, contre 54 × 42 = 2 268 pour le lidar, près de 90 fois plus de points. La différence tient surtout à la nature des valeurs :
- le lidar donne *peu de points*, mais chacun est une *vraie distance mesurée en millimètres* ;
- l'IA donne *beaucoup de points*, mais ce sont des *profondeurs devinées et relatives*, sans unité.

D'où l'idée : *le lidar apporte l'échelle, l'IA le détail*. La carte de l'IA a aussi été réduite à 54 × 42 (figure précédente) : on voit à quoi ressemblerait une « matrice lidar » vue par l'IA. Les coques restent bien visibles, les parties fines de l'arceau se mélangent au fond. C'est la base de la comparaison avec le vrai capteur.

*Rôle de la caméra et de l'IA embarquée (NPU).* L'IA doit travailler *avec* la matrice du lidar : détourer l'objet pour ne garder que ses points, puis affiner la matrice à l'aide de l'image. La caméra apporte aussi la couleur. Il faudra calibrer la position relative du lidar et de la caméra. La photogrammétrie reste utile comme point de comparaison.

= Reste à faire

+ Mesurer la portée du point d'accès (1, 5, 10 m).
+ Supprimer la recherche du PC en point d'accès (le Mac se connecte au kit, adresse fixe).
+ Vrai lidar à la place des trames simulées, calibration avec la caméra.
+ Choisir un premier réseau (détourage conseillé) et libérer la mémoire du NPU.
+ Comparer la profondeur devinée à des distances mesurées ; refaire la photogrammétrie avec un objet texturé et une mesure de référence.
+ Mettre à jour le README de `demo_scan3d_camera` ; vérifier la hauteur de la carte fille au-dessus de l'USB-C.
+ Changer le mot de passe du réseau Scan3D-DK, qui a circulé en clair dans les échanges.

= Annexe : commandes

```
# Récepteur et interface (une seule copie à la fois)
python3 docs/test_wifi_DK/demo_scan3d_camera/pc/recepteur_scan3d.py 5002 \
  --web --secrets ~/scan3d_build/wifi_secrets_cam.h

# Reconstruction (macOS)
swiftc -O docs/test_wifi_DK/reconstruction_3d/reconstruire.swift -o reconstruire
./reconstruire <dossier de photos> <sortie.usdz> reduced
```
