# Scan 3D d'une pièce, lidar et IMU

Tenir le montage dans les mains, tourner sur soi-même, et obtenir la pièce en 3D sur le PC, en la voyant se construire pendant le scan.

Montage : STM32N6570-DK, lidar VL53L9CX et IMU LSM6DSV16X sur le même bus I²C. Le branchement est décrit dans [`../firmware/lidar_imu_test`](../firmware/lidar_imu_test).

## Où on en est (9 décembre 2026)

| Étape | État |
|---|---|
| Une image du lidar en points 3D | Fait |
| Lidar et IMU lus ensemble, IMU à 120 Hz | Fait, sur la carte |
| Tour sur une chaise pivotante, pièce assemblée | Fait, 2 à 3 cm d'écart avec le mètre |
| Scan tenu à la main | Fait, 3 scans réels. A juste à 2 à 4 cm, B juste à 1 à 2 cm sur deux scans mais 10 cm trop court sur le troisième |
| Page en direct : bouton, aperçu 3D, consignes visuelles et vocales | Fait, essayé une fois avec la carte |
| Alerte de mouvement brusque | Faite. Aucune fausse alerte sur les vrais scans ; vérifiée seulement en simulation |
| Sol et plafond en entier, couleurs, textures, détection des meubles | Pas commencé |

## L'application de scan

`direct.py` ouvre une page dans le navigateur. On appuie sur **Démarrer**, on tourne sur soi-même, et la pièce apparaît au fur et à mesure.

| Avant le scan | Pendant le scan | À la fin |
|---|---|---|
| ![Page prête, bouton Démarrer](images/app_pret.png) | ![Page pendant le scan](images/app_scan.png) | ![Page à la fin du scan](images/app_fin.png) |

- **Grande consigne en haut à droite**, aussi dite par une voix : tourner à gauche ou à droite, baisser ou relever le lidar, ralentir, revenir à sa place après un mouvement brusque.
- **Anneau des directions vues** : l'anneau extérieur est le tour lidar vers le haut, l'anneau intérieur le tour lidar vers le bas. Le triangle montre où regarde le lidar.
- **Jauge verticale** : inclinaison du lidar et zone à viser.
- **Barre de vitesse** : au-delà de 35°/s, les images sont floues.
- **Bouton Arrêter** (ou barre d'espace) : arrête le scan à tout moment. Sinon il s'arrête seul après deux tours.
- **Aperçu 3D à gauche** : c'est une première approximation. L'assemblage précis de toutes les images se fait à l'arrêt, en une à trois minutes. Ensuite, « Voir la pièce assemblée » ouvre le résultat.

Les captures viennent du scan réel `direct_1`, rejoué sur le PC à partir de son enregistrement.

## Pièces reconstruites

Toutes les vues montrent la même pièce. La couleur indique la hauteur par rapport au lidar. Le point jaune est le lidar. Les zones noires n'ont pas été vues.

| Scan à la main, avec la page en direct (`direct_1`) | Scan à la main, lidar vers le haut puis vers le bas (`main_2`) |
|---|---|
| ![Pièce du scan direct_1](images/piece_direct_1.png) | ![Pièce du scan main_2](images/piece_main_2.png) |

| `main_2` vu de dessus | Premier essai : tour sur une chaise pivotante (`tour_1`) |
|---|---|
| ![main_2 vu de dessus](images/piece_main_2_dessus.png) | ![Pièce du tour de chaise](images/piece_tour_1.png) |

La page de la pièce permet de tourner la vue, de choisir quoi afficher (plafond, murs, reste), et de mesurer la distance entre deux points.

## Faire un scan

Il faut Python avec `numpy` et `pyserial`, STM32CubeIDE, STM32CubeProgrammer et Git Bash. La carte est en mode développement (BOOT1 en 1-3).

```bash
cd firmware/lidar_imu_test && ./compiler.sh scan     # une seule fois, dans Git Bash
cd ../../scan_3d && py direct.py salon_1             # choisir un nom nouveau
```

1. Ne pas toucher l'appareil pendant le démarrage.
2. Le prendre en main, au milieu de la pièce, à environ 25 cm du corps, puis appuyer sur **Démarrer**.
3. Rester immobile, lidar vers un mur, jusqu'au signal de départ.
4. Faire un tour en 20 s ou plus, lidar environ 15° vers le haut.
5. Baisser le lidar, 15 à 20° vers le sol, et faire un tour dans l'autre sens.
6. Attendre l'assemblage, puis cliquer sur « Voir la pièce assemblée ».

Options utiles :

- `--deja-charge` : la carte tourne déjà, ne pas recharger le programme.
- `--muet` : sans la voix.
- `py direct.py --help` : toutes les options.

`scanner.py` fait la même chose sans la page : guidage seulement par la voix, et le scan démarre quand on prend l'appareil en main.

Sans la carte, en rejouant un enregistrement fourni à sa vitesse réelle :

```bash
py direct.py essai --rejouer mesures_direct_1.txt              # avec la page
py assembler_main.py mesures_main_2.txt nuage_main_2           # assemblage seul
py voir_piece.py nuage_main_2.npz piece_main_2.html
```

## Comment ça marche

1. **Enregistrement.** Le programme `scan` de la carte lit environ 1,7 image du lidar par seconde (54 × 42 zones). L'IMU mesure 120 fois par seconde et calcule elle-même son orientation. Elle garde tout dans sa mémoire pendant la lecture du lidar.
2. **Orientation.** Chaque image est orientée avec l'IMU, à l'instant où elle a été prise.
3. **Surfaces.** Le programme cherche les grandes surfaces planes de chaque image : murs, plafond, sol.
4. **Aperçu en direct.** Chaque nouvelle image est recalée sur ses voisines déjà placées, en environ 0,1 s. Une image arrive toutes les 0,58 s.
5. **Assemblage final.** À l'arrêt, le programme cherche la position de toutes les images en même temps, pour que les surfaces vues plusieurs fois coïncident. Il calcule aussi la distance entre l'appareil et le corps.
6. **Mouvements brusques.** L'accéléromètre détecte un changement de vitesse de plus de 0,5 m/s en une demi-seconde, par exemple un pas de côté rapide. La voix demande de revenir à sa place. L'assemblage écarte les images prises pendant le mouvement et accepte un saut de position à cet endroit.

## Résultats

Une seule pièce. Distances mesurées au mètre une fois, à la main : leur erreur n'est pas connue. Détails dans [`comparaison_metre.md`](comparaison_metre.md), emplacements de A et B dans [`ou_mesurer.png`](ou_mesurer.png).

| Scan | A | B | Hauteur sous plafond |
|---|---|---|---|
| Mètre | 3,45 m | environ 4,31 m | à mesurer |
| Tour de chaise (`tour_1`) | 3,42 m | 4,29 m | |
| À la main, lidar vers le haut (`main_1`) | 3,48 m | 4,29 m | |
| À la main, haut puis bas (`main_2`) | 3,49 m | 4,32 m | 2,46 m |
| À la main, page en direct (`direct_1`) | 3,47 m | **4,21 m** | 2,42 m |

Pour `direct_1`, les images collent entre elles à 3 mm près, et pourtant B est 10 cm trop court. Le programme ne voit donc pas toujours ses propres erreurs. La cause n'est pas encore trouvée.

**Effet des mouvements parasites, en simulation.** Il s'agit d'un aller-retour dans une pièce de 4,2 × 3,4 m, avec 4 essais par cas. Pivoter brusquement, incliner l'appareil, se baisser ou se relever ne change presque rien : 2 à 4 cm d'erreur médiane. Un pas de côté, en revanche, fausse la pièce : 11 cm d'erreur pour un pas de 40 cm, 70 à 86 cm pour un pas de 1 m. L'alerte ramène l'erreur de 5 à 2 cm (médiane), à condition de revenir à sa place.

## Fichiers

| Fichier | Rôle |
|---|---|
| `direct.py`, `direct_page.html` | Page en direct : bouton, aperçu 3D, consignes, puis assemblage final |
| `scanner.py` | Même scan, guidé seulement par la voix ; contient aussi le guidage utilisé par `direct.py` |
| `assembler_main.py` | Assemblage final d'un scan tenu à la main |
| `assembler.py` | Assemblage d'un tour sur une chaise pivotante, première version |
| `lire_scan.py` | Lecture d'un enregistrement et contrôle de sa qualité |
| `voir_piece.py`, `piece_modele.html` | Page 3D de la pièce, avec outil de mesure |
| `nuage_lidar.py`, `nuage_modele.html` | Nuage de points d'une seule image |
| `sons/` | Phrases de la voix (`textes.txt` donne le texte de chacune) |
| `images/` | Captures de ce README |
| `comparaison_metre.md`, `ou_mesurer.png` | Comparaison avec le mètre |
| `mesures_scan_repos.txt` | Enregistrement, appareil posé |
| `mesures_tour_1.txt` | Un tour sur une chaise pivotante |
| `mesures_main_1.txt` | À la main : un aller et un retour, lidar vers le haut, puis un troisième tour |
| `mesures_main_2.txt` | À la main : aller vers le haut, retour vers le bas |
| `mesures_direct_1.txt` | À la main avec la page en direct : aller vers le haut, retour vers le bas |

## Limites

- Une seule pièce testée.
- Les dimensions varient jusqu'à 11 cm d'un scan à l'autre (B de 4,21 à 4,32 m).
- Face à un mur lisse sans coin visible, le lidar ne voit pas un déplacement le long du mur.
- Le sol et le plafond ne sont vus qu'en partie : le lidar reste incliné de 15 à 25°.
- L'aperçu en direct est moins juste que l'assemblage final : sur `main_2`, ses positions s'en écartent de 11 cm en médiane et de 30 cm au pire.
- Un pas de côté lent n'est pas détecté. Un vrai pas de côté n'a pas encore été essayé.
- Pas encore de couleur : la caméra n'est pas utilisée.
- Le câble USB est nécessaire.

## Pistes pour la suite (ordre pas encore décidé)

- Un outil qui mesure automatiquement A, B et la hauteur de chaque scan. Puis 3 à 5 scans de la même pièce, pour connaître la dispersion normale et trouver la cause des 10 cm.
- Un support rigide pour la carte, le lidar et l'IMU, avec une poignée.
- Le sol et le plafond en entier, avec un modèle du bras qui suit l'inclinaison de l'appareil.
- Les couleurs avec la caméra, puis les textures, puis la détection des meubles.
- Plusieurs points de vue dans la pièce, pouvoir marcher pendant le scan, ne plus avoir besoin du câble (I3C, Wi-Fi, batterie).

## Sources

L'accès au lidar sur la STM32N6 vient de la branche `module_LIDAR`. Le pilote et l'étalonnage viennent du paquet ST X-CUBE-53L9A1 v1.1.0.
