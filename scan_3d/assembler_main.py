"""Assemble un scan tenu à la main en un seul nuage de points 3D.

    py assembler_main.py mesures_main_1.txt nuage_main_1 [distance_cm]

distance_cm : distance approximative entre le lidar et l'axe du corps, 25 par défaut (appareil tenu près de soi).
              Le programme l'affine lui-même, à quelques centimètres près.

1. L'IMU donne l'orientation de chaque image, inclinaison des mains comprise.
2. Dans chaque image, on cherche les grandes surfaces planes : murs, plafond, sol, côtés de meubles.
3. On cherche la position de toutes les images en même temps, pour que les surfaces vues plusieurs fois coïncident.
   Le corps peut se déplacer un peu, mais pas par bonds, sauf après un mouvement brusque signalé par scanner.py
   (lignes T;brusque) : les images prises pendant ce mouvement sont écartées, et un saut de position est permis.
Il faut numpy.
"""
import pathlib, sys, time
import numpy as np
import nuage_lidar as nl
from assembler import grille
from lire_scan import lire, IMU_VERS_LIDAR

VITESSE_MAX = 60.0                  # °/s : au-delà, l'image est floue, donc ignorée
PAS_CAP = np.radians(3)             # une image tous les 3° au plus
IMAGES_MAX = 130
S_BRAS = 0.04                       # m, confiance dans la distance au corps annoncée
S_CORPS = 0.04                      # m par racine de seconde, déplacement du corps
S_INCLINAISON = np.radians(0.5)     # confiance dans la verticale de l'IMU
S_DERIVE = np.radians(0.15)         # par racine de seconde, dérive de l'angle horizontal
S_SAUT = 1.0                        # m, déplacement permis pendant un mouvement brusque
SECOUSSE = (-0.4, 0.8)              # s, images écartées autour d'un mouvement brusque


# ---------------------------------------------------------------- surfaces planes d'une image

def normales_locales(P, ok, r=2, seuil=0.03):
    """Normale du plan ajusté sur 5 x 5 zones, NaN si ce n'est pas assez plat. P : 42 x 54 x 3, en m."""
    X, k = np.where(ok[..., None], P, 0.0), 2 * r + 1

    def somme(A):
        A = np.pad(A, [(r + 1, r), (r + 1, r)] + [(0, 0)] * (A.ndim - 2)).cumsum(0).cumsum(1)
        return A[k:, k:] - A[:-k, k:] - A[k:, :-k] + A[:-k, :-k]

    n = somme(ok.astype(float))
    n1 = np.maximum(n, 1)
    moy = somme(X) / n1[..., None]
    C = somme(X[..., None] * X[..., None, :]) / n1[..., None, None] - moy[..., None] * moy[..., None, :]
    val, vec = np.linalg.eigh(C)
    N = vec[..., 0] * np.where((vec[..., 0] * P).sum(-1) < 0, -1, 1)[..., None]
    bon = ok & (n >= 0.7 * k * k) & (np.sqrt(np.maximum(val[..., 0], 0)) < seuil)
    return np.where(bon[..., None], N, np.nan)


def surfaces(P, ok, seuil=0.025, mini=60):
    """Normale de la grande surface plane à laquelle appartient chaque zone, NaN ailleurs.

    Il faut passer par de grandes surfaces : avec des normales calculées zone par zone, le bruit du lidar
    fait croire que l'appareil bouge moins, et la pièce simulée sortait 40 à 80 cm trop petite.
    """
    hasard = np.random.default_rng(0)
    N = normales_locales(np.where(ok[..., None], P, 0), ok).reshape(-1, 3)
    X, sortie = P.reshape(-1, 3), np.full((ok.size, 3), np.nan)
    libres = np.flatnonzero(~np.isnan(N).any(-1))
    while len(libres) > mini:
        g = hasard.choice(libres, min(60, len(libres)), replace=False)
        m = np.abs(N[g] @ X[libres].T - (N[g] * X[g]).sum(1)[:, None]) < 1.5 * seuil
        m &= N[g] @ N[libres].T > 0.9
        z = libres[m[m.sum(1).argmax()]]
        for _ in range(3):
            if len(z) < mini:
                break
            c = X[z].mean(0)
            n = np.linalg.svd(X[z] - c, full_matrices=False)[2][2]
            n *= np.sign(n @ c)                                      # vers l'extérieur, comme dans assembler.py
            z = libres[(np.abs((X[libres] - c) @ n) < seuil) & (N[libres] @ n > 0.85)]
        if len(z) < mini:
            break
        sortie[z] = n
        libres = np.setdiff1d(libres, z)
    return sortie.reshape(P.shape)


# ---------------------------------------------------------------- images du scan

def bornes(fichier):
    """Début et fin du tour, notés par scanner.py (lignes T), en s. Tout l'enregistrement s'il n'y en a pas."""
    texte = pathlib.Path(fichier).read_text(encoding="utf8", errors="replace")
    debut, fin = -np.inf, np.inf
    for ligne in texte[max(texte.rfind("=== TEST SCAN"), 0):].splitlines():
        p = ligne.split(";")
        if p[0] == "T" and len(p) == 3:
            if p[1] == "debut":
                debut, fin = int(p[2]) / 1000, np.inf
            elif p[1] == "fin":
                fin = int(p[2]) / 1000
    return debut, fin


def brusques(fichier):
    """Instants des mouvements brusques notés par scanner.py (lignes T;brusque), en s."""
    texte = pathlib.Path(fichier).read_text(encoding="utf8", errors="replace")
    return [int(p[2]) / 1000 for p in (l.split(";") for l in texte[max(texte.rfind("=== TEST SCAN"), 0):].splitlines())
            if p[0] == "T" and len(p) == 3 and p[1] == "brusque"]


def images(s, debut=-np.inf, fin=np.inf, secousses=()):
    """Points et surfaces de chaque image utile, dans le repère du lidar, avec l'orientation donnée par l'IMU."""
    v = np.linalg.norm(s["gyro"], axis=1)
    sortie, rapides, vides = [], 0, 0
    for t, carte in zip(s["t_c"], s["cartes"]):
        if not max(s["t_q"][0], debut) <= t <= min(s["t_q"][-1], fin):
            continue
        if any(SECOUSSE[0] <= t - b <= SECOUSSE[1] for b in secousses):
            rapides += 1
            continue
        if np.mean(v[np.abs(s["t_g"] - t) < 0.05]) > VITESSE_MAX:
            rapides += 1
            continue
        z = np.where(carte > 0, carte, np.nan).reshape(nl.H, nl.W)
        P = nl.en_xyz(z) / 1000
        ok = ~np.isnan(z) & ~nl.points_volants(z)
        N, petites = surfaces(P, ok), normales_locales(np.where(ok[..., None], P, 0), ok, r=1, seuil=0.05)
        reste = np.isnan(N).any(-1) & ~np.isnan(petites).any(-1)         # meubles et objets : affichés, mais pas utilisés pour recaler
        ok &= ~np.isnan(N).any(-1)
        if ok.sum() < 200:
            vides += 1
            continue
        sortie.append(dict(t=t, P=P[ok], N=N[ok], P2=P[reste], N2=petites[reste],
                           M=s["R"][np.abs(s["t_q"] - t).argmin()] @ IMU_VERS_LIDAR.T))
    return sortie, rapides, vides


def caps(I):
    return np.unwrap([np.arctan2(i["M"][1, 2], i["M"][0, 2]) for i in I])


def choisir(I):
    """Une image tous les 3° au plus, et pas plus de IMAGES_MAX."""
    cap, garde = caps(I), [0]
    for k in range(1, len(I)):
        if abs(cap[k] - cap[garde[-1]]) >= PAS_CAP:
            garde.append(k)
    if len(garde) > IMAGES_MAX:
        garde = [garde[k] for k in np.unique(np.linspace(0, len(garde) - 1, IMAGES_MAX).astype(int))]
    return [I[k] for k in garde]


# ---------------------------------------------------------------- recalage

def rotation(w):
    a = np.linalg.norm(w)
    K = np.array([[0, -w[2], w[1]], [w[2], 0, -w[0]], [-w[1], w[0], 0]])
    return np.eye(3) + K if a < 1e-9 else np.eye(3) + np.sin(a) / a * K + (1 - np.cos(a)) / a ** 2 * K @ K


def plus_proches(Q, P):
    Q, P = Q.astype(np.float32), P.astype(np.float32)
    return ((Q ** 2).sum(1) - 2 * P @ Q.T).argmin(1)


def recaler(I, bras0=(0.25, 0.0), tours=32, points=220, ouverture=np.radians(45), par_image=10, suivi=None, secousses=()):
    """Cherche ensemble l'orientation fine et la position de toutes les images, et la distance au corps.

    secousses : instants des mouvements brusques ; le corps peut y changer de place d'un coup.

    Position du lidar = position du corps + bras (devant, droite), tourné avec l'appareil.
    Renvoie orientations, positions du lidar, bras, positions du corps, écart médian entre surfaces (m).
    """
    n, hasard = len(I), np.random.default_rng(0)
    t, M = np.array([i["t"] for i in I]), np.array([i["M"] for i in I])
    f = M[:, :2, 2] / np.linalg.norm(M[:, :2, 2], axis=1)[:, None]
    A = np.zeros((n, 3, 2))                                          # directions devant et droite, horizontales
    A[:, :2, 0], A[:, 0, 1], A[:, 1, 1] = f, f[:, 1], -f[:, 0]
    cap = np.arctan2(f[:, 1], f[:, 0])
    dt = np.maximum(np.diff(t), 0.02)
    saut = np.array([any(a < b <= c for b in secousses) for a, c in zip(t[:-1], t[1:])], bool)
    R, L = M.copy(), np.repeat(np.eye(3)[None], n, 0)                # L : correction de l'orientation
    corps, angle, bras, bras0 = np.zeros((n, 3)), np.zeros((n, 3)), np.array(bras0, float), np.array(bras0, float)

    paires = []
    for i in range(n):
        ecart = np.abs((cap - cap[i] + np.pi) % (2 * np.pi) - np.pi)
        j = np.flatnonzero((ecart < ouverture) & (np.arange(n) != i))
        if len(j) > par_image:
            j = j[np.unique(np.linspace(0, len(j) - 1, par_image).astype(int))]
        paires += [(i, k) for k in j]

    taille = 6 * n + 2
    for tour in range(tours):
        portee, sigma = max(0.6 * 0.85 ** tour, 0.07), max(0.05 * 0.9 ** tour, 0.012)
        r = [I[i]["P"] @ R[i].T + L[i] @ A[i] @ bras for i in range(n)]
        X, N = [r[i] + corps[i] for i in range(n)], [I[i]["N"] @ R[i].T for i in range(n)]
        H, g, ecarts = np.zeros((taille, taille)), np.zeros(taille), []

        for i, j in paires:
            s = hasard.integers(0, len(X[i]), points)
            k = plus_proches(X[j], X[i][s])
            d, nj = X[i][s] - X[j][k], N[j][k]
            b = (np.linalg.norm(d, axis=1) < portee) & ((N[i][s] * nj).sum(1) > 0.8)
            if b.sum() < 15:
                continue
            nj, e = nj[b], (d * nj).sum(1)[b]
            ecarts.append(np.abs(e))
            J = np.hstack([np.cross(r[i][s][b], nj), nj, -np.cross(r[j][k][b], nj), -nj, nj @ (L[i] @ A[i] - L[j] @ A[j])])
            w = 0.15 / (1 + (e / sigma) ** 2) / sigma ** 2           # points aberrants peu pesés, voisins pas indépendants
            ix = np.r_[6 * i:6 * i + 6, 6 * j:6 * j + 6, 6 * n:6 * n + 2]
            H[np.ix_(ix, ix)] += J.T * w @ J
            g[ix] += J.T * w @ e
        if not ecarts:
            sys.exit("Les images ne se recouvrent pas : rotation trop rapide ou surfaces trop loin.")

        debut = 6 * np.arange(n)
        # verticale de l'IMU, hauteur et place du corps à peu près constantes
        for k, sig, v in ((0, S_INCLINAISON, angle[:, 0]), (1, S_INCLINAISON, angle[:, 1]),
                          (3, 0.30, corps[:, 0]), (4, 0.30, corps[:, 1]), (5, 0.10, corps[:, 2])):
            H[debut + k, debut + k] += 1 / sig ** 2
            g[debut + k] += v / sig ** 2
        # pas de saut d'une image à la suivante
        for k, sig, v in ((2, S_DERIVE, angle[:, 2]), *((3 + m, S_CORPS, corps[:, m]) for m in range(3))):
            q, e, a, b = 1 / (sig ** 2 * dt), np.diff(v), debut[:-1] + k, debut[1:] + k
            if k >= 3:
                q = np.where(saut, 1 / S_SAUT ** 2, q)
            H[a, a] += q
            H[b, b] += q
            H[a, b] -= q
            H[b, a] -= q
            g[b] += q * e
            g[a] -= q * e
        H[6 * n + np.arange(2), 6 * n + np.arange(2)] += 1 / S_BRAS ** 2
        g[6 * n:] += (bras - bras0) / S_BRAS ** 2
        H[range(6), range(6)] += 1e9                                 # la première image sert de repère

        x = -np.linalg.solve(H, g)
        dx = x[:6 * n].reshape(n, 6)
        for i in range(n):
            E = rotation(dx[i, :3])
            R[i], L[i] = E @ R[i], E @ L[i]
        angle += dx[:, :3]
        corps += dx[:, 3:]
        bras += x[6 * n:]
        if suivi:
            suivi(tour + 1, tours)
        if tour > 22 and np.abs(dx).max() < 5e-4:
            break
    position = np.array([corps[i] + L[i] @ A[i] @ bras for i in range(n)])
    return R, position, bras, corps, float(np.median(np.concatenate(ecarts)))


def assembler(source, sortie, distance=0.25, suivi=None):
    """suivi(k, n) : avancement du recalage, à la place de l'affichage."""
    s, t0, secousses = lire(source), time.time(), brusques(source)
    I, rapides, vides = images(s, *bornes(source), secousses)
    if len(I) < 8:
        sys.exit(f"Seulement {len(I)} image(s) utilisable(s) : rien à assembler.")
    cap = np.degrees(caps(I))
    if np.ptp(cap) < 20:
        sys.exit("L'appareil n'a presque pas tourné : rien à assembler.")
    I = choisir(I)
    saut = np.degrees(np.abs(np.diff(caps(I))).max())
    print(f"{len(I)} images utilisées, rotation de {np.ptp(cap):.0f}°, {saut:.0f}° au plus entre deux images. "
          f"Ignorées : {rapides} trop rapide(s) ou secouée(s), {vides} sans surface nette"
          + (f". {len(secousses)} mouvement(s) brusque(s) signalé(s)" if secousses else ""))
    if saut > 30:
        print("ATTENTION : plus de 30° entre deux images, le recouvrement est faible. Tourner plus lentement.")
    R, pos, bras, corps, ecart = recaler(
        I, (distance, 0), secousses=secousses,
        suivi=suivi or (lambda k, n: print(f"\rRecalage {100 * k // n} %  ", end="", flush=True)))
    print(f"\rRecalage terminé en {time.time() - t0:.0f} s")
    print(f"Distance lidar / corps trouvée : {100 * bras[0]:.0f} cm devant, {100 * bras[1]:.0f} cm à droite (annoncée : {100 * distance:.0f} cm)")
    print(f"Le corps s'est déplacé de {100 * np.ptp(corps[:, 0]):.0f} x {100 * np.ptp(corps[:, 1]):.0f} cm, "
          f"hauteur de l'appareil : {100 * np.ptp(pos[:, 2]):.0f} cm de variation")
    print(f"Écart médian entre surfaces vues plusieurs fois : {1000 * ecart:.0f} mm (cohérence, pas justesse)")
    P = np.concatenate([np.vstack([i["P"], i["P2"]]) @ r.T + p for i, r, p in zip(I, R, pos)])
    N = np.concatenate([np.vstack([i["N"], i["N2"]]) @ r.T for i, r in zip(I, R)])
    P, N = grille(P, N, 0.03, mini=2)                                # un point vu une seule fois est souvent une erreur
    sortie = pathlib.Path(sortie)
    np.savez(sortie.with_suffix(".npz"), P=P, N=N, R=R, position=pos, corps=corps, bras=bras, t=[i["t"] for i in I])
    with open(sortie.with_suffix(".ply"), "w", encoding="ascii", newline="\n") as f:
        f.write(f"ply\nformat ascii 1.0\ncomment metres, z vers le haut, origine : corps au debut du scan, a la hauteur du lidar\n"
                f"element vertex {len(P)}\nproperty float x\nproperty float y\nproperty float z\n"
                "property float nx\nproperty float ny\nproperty float nz\nend_header\n")
        np.savetxt(f, np.column_stack([P, N]), fmt="%.4f")
    print(f"{len(P)} points (un par cube de 3 cm). Écrit : {sortie.with_suffix('.ply')} et {sortie.with_suffix('.npz')}")


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    assembler(sys.argv[1], sys.argv[2], float(sys.argv[3]) / 100 if len(sys.argv) == 4 else 0.25)
