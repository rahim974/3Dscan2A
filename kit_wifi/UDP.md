# Version UDP du kit Wi-Fi (9 décembre 2026)

Les trames lidar et le flux couleur partent en datagrammes UDP (port 5004 du PC). La photo HD et les commandes restent en TCP. Commande console `s3d_udp 0` pour revenir au tout-TCP.

Mesures et détails : `rapport/rapport_wifi_udp_2026-12-09.pdf`, branche `module_LIDAR`.

## Étalonnage ST du lidar (15 décembre 2026)

Les distances envoyées passent par `vl53l9_transform` : avec les distances brutes, les objets éloignés n'apparaissaient pas. Essayé sur le kit : objets et murs éloignés visibles.

Pour compiler :

1. Copier `media-object/` et `vl53l9-transform-c/` depuis `firmware/lidar_imu_test/ST/Middlewares/ST/` (branche `Note-de-Seb`).
2. Compiler `vl53l9-transform-c-lib/src/*.c` et `src/algo/*.c` en `libvl53l9_transform.a` (`-mcpu=cortex-m55 -mfpu=fpv5-d16 -mfloat-abi=hard -mthumb -mcmse -O2`).
3. Ajouter au projet la bibliothèque et ses trois dossiers d'en-têtes (`include/public` du transform, de `media-c` et de `transform-c`).
4. Remplacer `Core/sysmem.c` par `firmware/sysmem.c` : le tas (environ 260 Ko) est en AXISRAM6, au-dessus des images de l'écran.

La tâche capteur a 96 Ko de pile.

## Décrochages Wi-Fi

La carte ne coupe plus la session au premier signe de vie TCP raté (il en faut 3 de suite), et redémarre après environ 10 s de recherche quand une liaison perdue ne revient pas.

Essai de 5 min après ce changement : 25 trames/s, 0,4 % de pertes, aucune erreur SPI. Aucun envoi n'ayant échoué, la nouvelle logique n'a pas été exercée, et la cause des erreurs SPI vues avant (`Invalid magic`) reste inconnue.

## Ce qui n'est pas à jour

- `firmware_pret/scan3d_kit-trusted.bin` et `../GUIDE_FLASHER.md` décrivent toujours la version TCP.
- `outils/creer_projet_scan3d.py` n'ajoute pas le lidar, l'I3C ni le JPEG : il ne suffit pas pour compiler cette version.
  Le pilote ST et ses délais de démarrage allongés sont gérés par `test_lidar_imu_DK/ajouter_test_capteurs.py` (branche `module_LIDAR`).
- La compilation de cette version depuis le dépôt n'a pas été essayée.

## Cadence du lidar (15 décembre 2026)

La mesure suivante est déclenchée avant le calcul d'étalonnage. À 12,5 MHz en I3C, le capteur produit environ 30 trames/s et le PC en reçoit environ 27. Si le démarrage retombe à 5 MHz (câble STMod+), la cadence reste vers 18.

## Photo 3D texturée

Appui long sur USER1, page ouverte : la page tend une surface entre les zones du lidar et le récepteur écrit, à côté de la photo dans `~/scan3d_photos`, un `.obj` et un `.mtl` (à importer dans Blender). Le décalage lidar → caméra se règle dans la page.
