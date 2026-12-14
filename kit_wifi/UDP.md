# Version UDP du kit Wi-Fi (9 décembre 2026)

Les trames lidar et le flux couleur partent en datagrammes UDP (port 5004 du PC). La photo HD et les commandes restent en TCP. Commande console `s3d_udp 0` pour revenir au tout-TCP.

Mesures et détails : `rapport/rapport_wifi_udp_2026-12-09.pdf`, branche `module_LIDAR`.

## Ce qui n'est pas à jour

- `firmware_pret/scan3d_kit-trusted.bin` et `../GUIDE_FLASHER.md` décrivent toujours la version TCP.
- `outils/creer_projet_scan3d.py` n'ajoute pas le lidar, l'I3C ni le JPEG : il ne suffit pas pour compiler cette version.
  Le pilote ST et ses délais de démarrage allongés sont gérés par `test_lidar_imu_DK/ajouter_test_capteurs.py` (branche `module_LIDAR`).
- La compilation de cette version depuis le dépôt n'a pas été essayée.
