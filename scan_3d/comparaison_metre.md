# Premier tour comparé au mètre, 9 décembre 2026

| Mesure | Mètre | Scan, lidar supposé au centre | Écart | Scan, position estimée par le programme | Écart |
|---|---|---|---|---|---|
| A, entre les deux murs face à face | 3,45 m | 3,42 m | -3 cm (-0,9 %) | 3,54 m | +9 cm (+2,6 %) |
| B, mur de gauche au grand mur de droite | environ 4,31 m | 4,29 m | -2 cm (-0,5 %) | 4,34 m | +3 cm (+0,7 %) |

- Lidar placé à la main au centre de l'assise, position exacte non mesurée à la règle.
- Mesures au mètre faites une fois, à la main : leur erreur n'est pas connue.
- 2 cm d'erreur sur la position du lidar changent A de 4 à 5 cm. L'écart peut donc venir du montage, du lidar ou du mètre.
- Le long du mur, A varie de 3,39 à 3,46 m dans le scan : murs pas tout à fait parallèles, ou recalage imparfait.
- Emplacements : `ou_mesurer.png`.

# Premier scan à la main comparé au mètre, 9 décembre 2026

Même pièce, appareil tenu à environ 25 cm du corps. Un aller, un retour, puis un troisième tour, assemblés séparément et ensemble.

| Scan | A (3,45 m au mètre) | Écart | B (environ 4,31 m au mètre) | Écart |
|---|---|---|---|---|
| Aller seul | 3,48 m | +3 cm | 4,28 m | -3 cm |
| Retour seul | 3,49 m | +4 cm | 4,29 m | -2 cm |
| Troisième tour seul | 3,43 m | -2 cm | 4,28 m | -3 cm |
| **Aller et retour ensemble (`main_1`)** | **3,48 m** | **+3 cm** | **4,29 m** | **-2 cm** |
| Rappel : tour de chaise | 3,42 m | -3 cm | 4,29 m | -2 cm |

- Écart médian entre les murs du scan à la main et ceux du tour de chaise, une fois superposés : environ 1 cm.
- Distance au corps retrouvée par le programme : 26 à 28 cm selon le tour, pour 25 cm annoncés.
- Mesures au mètre faites une fois, à la main : leur erreur n'est pas connue.

# Deuxième scan à la main, 9 décembre 2026 (`main_2`)

Aller avec le lidar vers le haut (environ 20°), retour vers le bas (7 à 16°). 131 images en 77 s, arrêt automatique.

| Mesure | Mètre | Scan | Écart |
|---|---|---|---|
| A | 3,45 m | 3,49 m | +4 cm |
| B | environ 4,31 m | 4,32 m | +1 cm |
| Hauteur sous plafond | à mesurer | 2,46 m | |

- Le sol (en partie) et le dessus des meubles sont maintenant visibles.
- Dans le scan, le plafond penche de 0,7° et le sol de 1,1° : le recalage est moins bon en hauteur qu'à l'horizontale.

# Premier scan avec la page en direct, 9 décembre 2026 (`direct_1`)

Fait avec `direct.py` et la carte : bouton Démarrer, aller lidar vers le haut (environ 20°), retour vers le bas (environ 24°), 153 images en 89 s, assemblage final à l'arrêt.

| Mesure | Mètre | Scan | Écart |
|---|---|---|---|
| A | 3,45 m | 3,47 m | +2 cm |
| B | environ 4,31 m | 4,21 m | **-10 cm** |
| Hauteur sous plafond | à mesurer | 2,42 m (2,46 m avec `main_2`) | |

- Cohérence entre images très bonne (3 mm par image en médiane), et pourtant B est 10 cm trop court : la cohérence ne garantit pas la justesse.
- Le mur du fond (côté B) apparaît en deux couches à environ 6 cm l'une de l'autre. Cause pas encore trouvée.
- Aucune alerte de mouvement brusque : 0,23 m/s au plus, pour un seuil de 0,5 m/s.
- Distances mesurées automatiquement entre les murs face à face du nuage ; la même méthode redonne 3,49 m et 4,32 m pour `main_2`.
