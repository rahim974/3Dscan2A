"""Transforme un enregistrement du lidar en nuage de points 3D.

    py nuage_lidar.py mesures_portrait.txt nuage_portrait

Entrée : lignes L et C du port série (54 x 42 distances en mm, 0 = zone invalide).
Sortie : nuage_portrait.ply  (CloudCompare, MeshLab, Blender ; en mètres)
         nuage_portrait.html (à ouvrir dans un navigateur, sans internet)
Il faut numpy. Le lidar doit rester immobile : on garde la médiane des images.

Repère du lidar  : x vers la droite, y vers le bas, z devant (vu depuis le lidar).
Repère de sortie : x vers la droite, y devant, z vers le haut, lidar à l'origine.
"""
import json, pathlib, sys
import numpy as np

W, H = 54, 42

# Optique du VL53L9CX : valeurs par défaut de ST (radial_to_perp.c, X-CUBE-53L9A1 v1.1.0).
# Le petit décalage propre à chaque capteur (une demi-zone au plus) n'est pas enregistré, donc pas corrigé.
EFL_UM, SPAD_UM, SPADS_PAR_ZONE = 2428.16, 10.17, 4
FOCALE = EFL_UM / (SPAD_UM * SPADS_PAR_ZONE)      # en zones
DISTORSION, PARALLAXE_MM = -0.00015, 7.166


def lire(fichier):
    """Images à la vitesse de bus la plus haute (toutes, s'il n'y en a qu'une), et accélérations de l'IMU."""
    texte = pathlib.Path(fichier).read_text(encoding="utf8", errors="replace")
    texte = texte[max(texte.rfind("=== TEST"), 0):]
    rapides, cartes, imu = set(), [], []
    for ligne in texte.splitlines():
        p = ligne.split(";")
        try:
            if p[0] == "L" and len(p) == 13 and int(p[9]) <= 800:
                rapides.add(int(p[2]))
            if p[0] == "C" and len(p) == 4 + W * H:
                cartes.append((int(p[1]), [int(v) for v in p[4:]]))
            if p[0] == "I" and len(p) == 8:
                imu.append([int(v) for v in p[2:5]])
        except ValueError:
            pass                                  # ligne coupée en fin d'enregistrement
    choix = [c for n, c in cartes if n in rapides] or [c for _, c in cartes]
    if not choix:
        sys.exit("Aucune image du lidar (lignes C) dans " + str(fichier))
    return np.array(choix, float), np.array(imu, float)


def mediane(images):
    """Médiane de chaque zone, en ignorant les zéros. NaN si la zone a moins de 3 mesures valides."""
    z = np.full(W * H, np.nan)
    for i, v in enumerate(images.T):
        v = v[v > 0]
        if len(v) >= min(3, len(images)):
            z[i] = np.median(v)
    return z.reshape(H, W)


def en_xyz(z):
    """Même calcul que vl53l9_algo_pointcloud. z est déjà la profondeur perpendiculaire, pas la longueur du rayon."""
    colonne, ligne = np.meshgrid(np.arange(W), np.arange(H))
    u = colonne - (W - 1) / 2 + PARALLAXE_MM * FOCALE / np.maximum(z, 50)
    v = ligne - (H - 1) / 2
    k = z / (FOCALE * (1 + DISTORSION * (u * u + v * v)))
    return np.stack([u * k, v * k, z], -1)


def points_volants(z):
    """Zones à cheval sur deux objets : moins de 3 voisines à une distance proche (8 %)."""
    grand = np.pad(z, 1, constant_values=np.nan)
    voisins = sum((np.abs(grand[1 + dy:H + 1 + dy, 1 + dx:W + 1 + dx] - z) < 0.08 * z).astype(int)
                  for dy in (-1, 0, 1) for dx in (-1, 0, 1) if dx or dy)
    return voisins < 3


def plans(P, libres, maximum=3, seuil=20.0, minimum=50):
    """Grandes surfaces planes (RANSAC puis moindres carrés). P en mm. Normales tournées vers le lidar."""
    hasard, trouves = np.random.default_rng(0), []
    while len(trouves) < maximum and len(libres) >= minimum:
        mieux = np.array([], int)
        for _ in range(3000):
            a, b, c = P[hasard.choice(libres, 3, replace=False)]
            n = np.cross(b - a, c - a)
            norme = np.linalg.norm(n)
            if norme < 1e3:
                continue
            dedans = libres[np.abs((P[libres] - a) @ (n / norme)) < seuil]
            if len(dedans) > len(mieux):
                mieux = dedans
        if len(mieux) < minimum:
            break
        for _ in range(5):
            centre = P[mieux].mean(0)
            n = np.linalg.svd(P[mieux] - centre, full_matrices=False)[2][2]
            mieux = libres[np.abs((P[libres] - centre) @ n) < seuil]
        n = n * -np.sign(centre @ n)
        ecart = float(np.sqrt(np.mean(((P[mieux] - centre) @ n) ** 2)))
        trouves.append(dict(zones=mieux, n=n, d=float(-centre @ n), ecart=ecart))
        # les points juste à côté du plan ne doivent pas former un faux plan parallèle
        libres = libres[np.abs((P[libres] - centre) @ n) >= 4 * seuil]
    return trouves


def rotation(haut):
    """Repère de sortie à partir de la direction du haut, exprimée dans le repère du lidar."""
    vise = np.array([0, 0, 1.0]) if abs(haut[2]) < 0.95 else np.array([0, -1.0, 0])   # lidar à plat : haut de l'image
    devant = vise - (vise @ haut) * haut
    devant /= np.linalg.norm(devant)
    return np.stack([np.cross(devant, haut), devant, haut])


def main():
    source, sortie = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    images, imu = lire(source)
    z = mediane(images)
    volants = points_volants(z) & ~np.isnan(z)
    garde = (~np.isnan(z) & ~volants).ravel()
    P = en_xyz(z).reshape(-1, 3)
    print(f"{len(images)} images, {garde.sum()} points gardés sur {W * H} "
          f"({np.isnan(z).sum()} zones invalides, {volants.sum()} points volants retirés)")

    # les surfaces de la pièce se cherchent dans le fond, à plus de 1,2 m
    surfaces = plans(P, np.flatnonzero(garde & (P[:, 2] > 1200)))
    # haut supposé : le haut de l'image, ou devant le lidar si l'IMU (posée dans le même plan) indique qu'il est à plat
    haut = np.array([0, -1.0, 0])
    if len(imu):
        g = imu.mean(0) / np.linalg.norm(imu.mean(0))
        if g[2] > 0.7:
            haut = np.array([0, 0, 1.0])
        print(f"IMU : axe du lidar à {np.degrees(np.arccos(np.clip(g[2], -1, 1))):.1f}° de la verticale")
    horizontal = next((s for s in surfaces if abs(s["n"] @ haut) > 0.7), None)
    if horizontal:
        plafond = horizontal["n"] @ haut < 0
        horizontal["nom"] = "Plafond" if plafond else "Sol"
        haut = -horizontal["n"] if plafond else horizontal["n"]
        print(f"Scène redressée avec : {horizontal['nom']}. "
              f"Axe du lidar à {np.degrees(np.arccos(np.clip(haut[2], -1, 1))):.1f}° de la verticale")
    else:
        print("Ni sol ni plafond trouvé : scène non redressée")
    murs = autres = 0
    for s in surfaces:
        if s is horizontal:
            continue
        if abs(s["n"] @ haut) < 0.1:                               # vertical à 6° près
            murs += 1
            s["nom"] = f"Mur {murs}"
        else:
            autres += 1
            s["nom"] = f"Autre surface {autres}"
    for s in surfaces:
        print(f"  {s['nom']:8s} {len(s['zones']):4d} points, plat à {s['ecart']:.1f} mm près, à {s['d'] / 1000:.2f} m du lidar")
    angles = []
    for i, a in enumerate(surfaces):
        for b in surfaces[i + 1:]:
            angles.append((a["nom"], b["nom"], float(np.degrees(np.arccos(np.clip(a["n"] @ b["n"], -1, 1))))))
            print(f"  Angle {a['nom']} / {b['nom']} : {angles[-1][2]:.1f}°")

    R = rotation(haut)
    Q = P @ R.T / 1000                                             # mètres
    groupe = np.full(W * H, len(surfaces))
    for i, s in enumerate(surfaces):
        groupe[s["zones"]] = i
    groupe[(groupe == len(surfaces)) & (P[:, 2] > 1200)] = len(surfaces) + 1
    noms = [s["nom"] for s in surfaces] + ["Premier plan", "Reste du fond"]

    q, zq, g = Q[garde], P[garde, 2], groupe[garde]
    t = np.clip(np.log(zq / zq.min()) / np.log(zq.max() / zq.min()), 0, 1)[:, None]
    rgb = np.round(np.array([222, 235, 247]) * (1 - t) + np.array([8, 48, 107]) * t)
    with open(sortie.with_suffix(".ply"), "w", encoding="ascii", newline="\n") as f:
        f.write(f"ply\nformat ascii 1.0\ncomment metres, z vers le haut, lidar a l'origine\nelement vertex {len(q)}\n"
                "property float x\nproperty float y\nproperty float z\n"
                "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n")
        for p, c in zip(q, rgb.astype(int)):
            f.write("%.4f %.4f %.4f %d %d %d\n" % (*p, *c))

    # bords du champ de vision à 1 m, pour dessiner le lidar et donner l'échelle
    demi = [(W / 2) / FOCALE / (1 + DISTORSION * (W / 2) ** 2), (H / 2) / FOCALE / (1 + DISTORSION * (H / 2) ** 2)]
    champ = [(np.array([sx * demi[0], sy * demi[1], 1.0]) @ R.T).round(4).tolist()
             for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    donnees = dict(p=q.round(4).tolist(), z=zq.astype(int).tolist(), g=g.tolist(), noms=noms, images=len(images),
                   source=source.name, champ=champ, axe=(R @ [0, 0, 1.0]).round(4).tolist(), f=FOCALE,
                   surfaces=[dict(nom=s["nom"], d=s["d"] / 1000, ecart=s["ecart"]) for s in surfaces], angles=angles)
    modele = pathlib.Path(__file__).with_name("nuage_modele.html").read_text(encoding="utf8")
    sortie.with_suffix(".html").write_text(
        modele.replace("/*DONNEES*/null", json.dumps(donnees, ensure_ascii=False)), encoding="utf8")
    print("Écrit :", sortie.with_suffix(".ply"), "et", sortie.with_suffix(".html"))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main()
