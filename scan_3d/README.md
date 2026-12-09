# Scan 3D d'une pièce, lidar et IMU

Tenir le montage dans les mains, tourner sur soi-même, et obtenir la pièce en 3D sur le PC.

Montage : STM32N6570-DK, lidar VL53L9CX et IMU LSM6DSV16X sur le même bus I²C. Le branchement est décrit dans [`../firmware/lidar_imu_test`](../firmware/lidar_imu_test).

## Faire un scan

Il faut Python avec `numpy` et `pyserial`, STM32CubeIDE, STM32CubeProgrammer et Git Bash. La carte est en mode développement (BOOT1 en 1-3).

```bash
cd firmware/lidar_imu_test && ./compiler.sh scan     # une seule fois, dans Git Bash
cd ../../scan_3d && py scanner.py salon_1            # choisir un nom nouveau
```

Une voix dit quoi faire :

1. Ne pas toucher l'appareil pendant le démarrage.
2. Le prendre en main, au milieu de la pièce, à environ 25 cm du corps, lidar vers un mur, et rester immobile.
3. Faire un tour, en 20 s ou plus, lidar environ 15° vers le haut.
4. Baisser le lidar, 15 à 20° vers le sol, et revenir dans l'autre sens.

L'enregistrement s'arrête seul. La pièce s'ouvre dans le navigateur après une à deux minutes. Autres options : `py scanner.py --help`.

Sans la carte, avec un enregistrement fourni :

```bash
py assembler_main.py mesures_main_2.txt nuage_main_2
py voir_piece.py nuage_main_2.npz piece_main_2.html
```

## Comment ça marche

1. **Enregistrement.** Le programme `scan` lit environ 1,7 image du lidar par seconde. L'IMU mesure 120 fois par seconde, calcule elle-même son orientation et garde tout dans sa mémoire pendant la lecture du lidar.
2. **Orientation.** Chaque image est orientée avec l'IMU, à l'instant où elle a été prise.
3. **Surfaces.** Le programme cherche les grandes surfaces planes de chaque image : murs, plafond, sol.
4. **Recalage.** Il cherche la position de toutes les images en même temps, pour que les surfaces vues plusieurs fois coïncident. La distance entre l'appareil et le corps est aussi calculée.

L'assemblage se fait sur le PC, après l'enregistrement.

## Fichiers

| Fichier | Rôle |
|---|---|
| `scanner.py` | Charge la carte, guide par la voix, enregistre, assemble, affiche |
| `assembler_main.py` | Assemblage d'un scan tenu à la main |
| `assembler.py` | Assemblage d'un tour sur une chaise pivotante, première version |
| `lire_scan.py` | Lecture d'un enregistrement et contrôle de sa qualité |
| `voir_piece.py`, `piece_modele.html` | Page 3D avec outil de mesure |
| `nuage_lidar.py`, `nuage_modele.html` | Nuage de points d'une seule image |
| `sons/` | Phrases de la voix |
| `comparaison_metre.md`, `ou_mesurer.png` | Comparaison des distances avec un mètre, emplacements de A et B |
| `mesures_scan_repos.txt` | Enregistrement, appareil posé |
| `mesures_tour_1.txt` | Un tour sur une chaise pivotante |
| `mesures_main_1.txt` | À la main : un aller et un retour, lidar vers le haut, puis un troisième tour |
| `mesures_main_2.txt` | À la main : aller vers le haut, retour vers le bas |

## Résultats du 9 décembre 2026

Une seule pièce, deux distances mesurées au mètre, une fois, à la main.

| | A | B |
|---|---|---|
| Mètre | 3,45 m | environ 4,31 m |
| Tour de chaise (`tour_1`) | 3,42 m | 4,29 m |
| À la main, lidar vers le haut (`main_1`) | 3,48 m | 4,29 m |
| À la main, haut puis bas (`main_2`) | 3,49 m | 4,32 m |

## Limites

- Une seule pièce testée. D'autres pièces peuvent donner des écarts plus grands.
- Face à un mur lisse sans coin visible, le lidar ne voit pas un déplacement le long du mur.
- La hauteur est moins bien recalée que les murs : sur `main_2`, le plafond penche de 0,7° et le sol de 1,1°.
- Le sol n'est vu que par endroits.
- Pas encore de couleur : la caméra n'est pas utilisée.
- Le câble USB est nécessaire.

## Sources

L'accès au lidar sur la STM32N6 vient de la branche `module_LIDAR`. Le pilote et l'étalonnage viennent du paquet ST X-CUBE-53L9A1 v1.1.0.
