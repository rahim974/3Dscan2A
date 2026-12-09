"""Assemble un tour de pièce (programme scan) en un seul nuage de points 3D.

    py assembler.py mesures_tour_1.txt nuage_tour_1 [devant droite | estimer]

devant, droite : position du lidar par rapport à l'axe de rotation, en mm, mesurée à la règle.
Sans ces valeurs, le lidar est supposé sur l'axe. 50 mm d'erreur changent la pièce d'environ 7 cm.
estimer : le programme cherche lui-même la position. Peu fiable : sur le premier tour, l'écart au mètre
était plus grand (+9 et +3 cm) qu'en supposant le lidar au centre (-3 et -2 cm).

1. Oriente chaque image avec l'IMU, à l'instant où elle a été prise. La rotation peut être lente et continue, ou par arrêts.
2. Regroupe les images voisines en blocs de 10°.
3. Recale les blocs entre eux (ICP point-plan) : angle horizontal et petit déplacement.
   L'inclinaison vient de la gravité mesurée par l'IMU, elle n'est pas modifiée.
Il faut numpy.
"""
import pathlib, sys
import numpy as np
import nuage_lidar as nl
from lire_scan import lire, IMU_VERS_LIDAR

VITESSE_MAX = 20.0                                 # °/s : au-delà, l'image est ignorée
BLOC = np.radians(10)
SIGMA_LACET, SIGMA_T = np.radians(2.0), 0.02       # confiance dans l'IMU et dans la position du lidar autour de l'axe


def normales(P, ok):
    """Normale de chaque zone à partir de ses voisines, NaN près des bords d'objets. P : 42 x 54 x 3."""
    P = np.where(ok[..., None], P, np.nan)
    N = np.full(P.shape, np.nan)
    dx, dy = P[1:-1, 2:] - P[1:-1, :-2], P[2:, 1:-1] - P[:-2, 1:-1]
    n = np.cross(dx, dy)
    z = P[1:-1, 1:-1, 2]
    plat = (np.linalg.norm(dx, axis=-1) < 0.25 * z) & (np.linalg.norm(dy, axis=-1) < 0.25 * z)
    n /= np.linalg.norm(n, axis=-1)[..., None] + 1e-12
    N[1:-1, 1:-1] = np.where(plat[..., None], n, np.nan)
    return N


def voisins(Q, P, portee):
    """Pour chaque point de P : distance et numéro du plus proche dans Q (infini si plus loin que portee)."""
    Q32, P32 = Q.astype(np.float32), P.astype(np.float32)
    q2, k = (Q32 ** 2).sum(1), np.empty(len(P), int)
    for a in range(0, len(P), 500):
        k[a:a + 500] = (q2 - 2 * P32[a:a + 500] @ Q32.T).argmin(1)
    d = np.linalg.norm(P - Q[k], axis=1)
    d[d > portee] = np.inf
    return d, k


def grille(P, N, pas, mini=1):
    """Un point moyen (et sa normale) par cube. Les cubes de moins de mini points sont retirés."""
    _, inv, nb = np.unique(np.floor(P / pas).astype(int), axis=0, return_inverse=True, return_counts=True)
    inv = inv.ravel()
    moy = lambda X: np.column_stack([np.bincount(inv, X[:, i]) for i in range(3)]) / nb[:, None]
    n = moy(N)
    norme = np.linalg.norm(n, axis=1)
    b = (norme > 0.7) & (nb >= mini)
    return moy(P)[b], n[b] / norme[b, None]


def images(s, miroir=False):
    """Points, normales, orientation et cap de chaque image assez lente."""
    biais = np.median(s["gyro"][np.linalg.norm(s["gyro"], axis=1) < 1.5], 0)
    v = np.linalg.norm(s["gyro"] - biais, axis=1)
    sortie = []
    for t, carte in zip(s["t_c"], s["cartes"]):
        if not s["t_q"][0] < t < s["t_q"][-1]:
            continue
        if np.mean(v[np.abs(s["t_g"] - t) < 0.05]) > VITESSE_MAX:
            continue
        z = np.where(carte > 0, carte, np.nan).reshape(nl.H, nl.W)
        P = nl.en_xyz(z) / 1000
        ok = ~np.isnan(z) & ~nl.points_volants(z)
        N = normales(P, ok)
        ok &= ~np.isnan(N).any(-1)
        M = s["R"][np.abs(s["t_q"] - t).argmin()] @ IMU_VERS_LIDAR.T        # lidar -> pièce, z vers le haut
        devant = np.array([M[0, 2], M[1, 2], 0]) / np.hypot(M[0, 2], M[1, 2])
        K = M @ np.diag([-1, 1, 1]) if miroir else M
        sortie.append(dict(t=t, P=P[ok] @ K.T, N=N[ok] @ K.T, devant=devant, droite=np.array([devant[1], -devant[0], 0]),
                           site=np.arcsin(M[2, 2])))
    cap = np.unwrap([np.arctan2(i["devant"][1], i["devant"][0]) for i in sortie])
    for i, c in zip(sortie, cap):
        i["cap"] = c - cap[0]
    return sortie


def ecart_imu(I, bras=(0, 0)):
    """Écart point-plan médian (m) entre images distantes de 8 à 40°, avec l'IMU seule, et part des points comparés."""
    cap, e, total = np.array([i["cap"] for i in I]), [], 0
    c = lambda i: (bras[0] * i["devant"] + bras[1] * i["droite"]) / 1000
    _, uniques = np.unique(np.round(np.degrees(cap) / 4), return_index=True)     # une image tous les 4°
    for a in uniques:
        d = np.degrees(np.abs((cap[uniques] - cap[a] + np.pi) % (2 * np.pi) - np.pi))
        proches = uniques[(d > 8) & (d < 40)]
        for b in proches[::4]:
            P, Q = I[a]["P"][::9] + c(I[a]), I[b]["P"] + c(I[b])
            d2, k = voisins(Q, P, 0.3)
            m = np.isfinite(d2)
            total += len(P)
            e.append(np.abs(((P[m] - Q[k[m]]) * I[b]["N"][k[m]]).sum(1)))
    return float(np.median(np.concatenate(e))), sum(map(len, e)) / max(total, 1)


def estimer_bras(I):
    """Décalage lidar / axe qui rend les images les plus cohérentes (recherche de plus en plus fine, en mm)."""
    bras = np.zeros(2)
    for pas in (60, 30, 15, 7):
        for _ in range(4):
            essais = [bras + pas * np.array(d) for d in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1))]
            k = int(np.argmin([ecart_imu(I, b)[0] for b in essais]))
            bras = essais[k]
            if k == 0:
                break
    return bras


def blocs(I, bras):
    """Images de caps voisins réunies avec l'IMU seule, un point par cube de 3 cm."""
    sortie, courant = [], [I[0]]
    for i in I[1:] + [None]:
        if i is None or abs(i["cap"] - courant[0]["cap"]) > BLOC:
            choix = [courant[k] for k in np.unique(np.linspace(0, len(courant) - 1, min(12, len(courant))).astype(int))]
            c = [(bras[0] * j["devant"] + bras[1] * j["droite"]) / 1000 for j in choix]
            P, N = grille(np.concatenate([j["P"] + o for j, o in zip(choix, c)]), np.concatenate([j["N"] for j in choix]), 0.03)
            sortie.append(dict(P=P, N=N, cap=np.mean([j["cap"] for j in choix]), images=len(courant),
                               t=(courant[0]["t"], courant[-1]["t"])))
            courant = [i]
        else:
            courant.append(i)
    return sortie


def rz(a):
    return np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])


def place(b, p):
    R = rz(p[0])
    return b["P"] @ R.T + p[1:], b["N"] @ R.T


def recaler(B, tours=40):
    """Chaque bloc est recalé sur ses voisins, à tour de rôle. Le premier ne bouge pas."""
    pose = np.zeros((len(B), 4))                                    # lacet (rad), x, y, z (m)
    cap, hasard = np.array([b["cap"] for b in B]), np.random.default_rng(0)
    S = np.diag([1 / SIGMA_LACET ** 2] + [1 / SIGMA_T ** 2] * 3)
    for tour in range(tours):
        portee, avant = max(0.30 * 0.88 ** tour, 0.06), pose.copy()
        for i in range(1, len(B)):
            proches = [j for j in range(len(B)) if j != i and np.cos(cap[i] - cap[j]) > 0.5]      # à moins de 60°
            if not proches:
                continue
            Q, NQ = (np.concatenate(x) for x in zip(*(place(B[j], pose[j]) for j in proches)))
            P, NP = place(B[i], pose[i])
            choix = hasard.permutation(len(P))[:500]
            P, NP = P[choix], NP[choix]
            d, k = voisins(Q, P, portee)
            b = np.isfinite(d)
            b[b] = (NP[b] * NQ[k[b]]).sum(1) > 0.85
            if b.sum() < 30:
                continue
            n, e = NQ[k[b]], ((P[b] - Q[k[b]]) * NQ[k[b]]).sum(1)
            J = np.column_stack([n[:, 1] * P[b, 0] - n[:, 0] * P[b, 1], n])
            w = 1 / (1 + (e / 0.02) ** 2) / 0.02 ** 2               # points aberrants peu pesés
            w *= min(1, 300 / b.sum())                              # les points voisins ne sont pas indépendants
            pose[i] += np.linalg.solve(J.T * w @ J + S, -(J.T * w @ e) - S @ pose[i])
        if tour > 20 and np.abs(pose - avant).max() < 5e-4:
            break
    return pose


def accord(B, pose):
    """Écart point-plan médian (m) entre chaque bloc et ses voisins."""
    cap, e = np.array([b["cap"] for b in B]), []
    for i in range(len(B)):
        proches = [j for j in range(len(B)) if j != i and np.cos(cap[i] - cap[j]) > 0.5]
        if not proches:
            continue
        Q, NQ = (np.concatenate(x) for x in zip(*(place(B[j], pose[j]) for j in proches)))
        P = place(B[i], pose[i])[0][::5]
        d, k = voisins(Q, P, 0.3)
        b = np.isfinite(d)
        e.append(np.abs(((P[b] - Q[k[b]]) * NQ[k[b]]).sum(1)))
    return float(np.median(np.concatenate(e)))


def main():
    source, sortie = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    s = lire(source)
    I = images(s)
    caps = np.degrees([i["cap"] for i in I])
    if np.ptp(caps) < 20:
        sys.exit("Le lidar n'a presque pas tourné : rien à assembler.")
    print(f"{len(I)} images gardées sur {len(s['cartes'])}, rotation de {np.ptp(caps):.0f}°, "
          f"lidar dirigé {np.degrees(np.mean([i['site'] for i in I])):.0f}° vers le haut")
    estime = sys.argv[3:] == ["estimer"]
    bras = estimer_bras(I) if estime else np.array([float(v) for v in sys.argv[3:5] or (0, 0)])
    e, part = ecart_imu(I, bras)
    em, partm = ecart_imu(images(s, miroir=True), bras)
    print(f"Lidar par rapport à l'axe ({'estimé' if estime else 'indiqué' if sys.argv[3:] else 'supposé'}) : {bras[0]:.0f} mm devant, {bras[1]:.0f} mm à droite")
    print(f"Écart entre images, IMU seule : {1000 * e:.0f} mm ({100 * part:.0f} % des points comparés)")
    print(f"  avec une image inversée gauche/droite : {1000 * em:.0f} mm ({100 * partm:.0f} %)"
          + ("  <- ATTENTION, l'image semble inversée" if em < e else "  -> l'image est dans le bon sens"))
    B = blocs(I, bras)
    pose = recaler(B)
    print(f"{len(B)} blocs. Écart entre blocs : {1000 * accord(B, np.zeros_like(pose)):.0f} mm avant recalage, {1000 * accord(B, pose):.0f} mm après")
    print(f"Corrections du recalage : {np.degrees(np.abs(pose[:, 0]).max()):.1f}° et {1000 * np.abs(pose[:, 1:]).max():.0f} mm au plus")
    Q = [place(b, p) for b, p in zip(B, pose)]
    P, N = grille(np.concatenate([q[0] for q in Q]), np.concatenate([q[1] for q in Q]), 0.03)
    np.savez(sortie.with_suffix(".npz"), P=P, N=N, pose=pose, cap=[b["cap"] for b in B], bras=bras)
    with open(sortie.with_suffix(".ply"), "w", encoding="ascii", newline="\n") as f:
        f.write(f"ply\nformat ascii 1.0\ncomment metres, z vers le haut, axe de rotation a l'origine, au niveau du lidar\nelement vertex {len(P)}\n"
                "property float x\nproperty float y\nproperty float z\nproperty float nx\nproperty float ny\nproperty float nz\nend_header\n")
        np.savetxt(f, np.column_stack([P, N]), fmt="%.4f")
    print(f"{len(P)} points (un par cube de 3 cm). Écrit : {sortie.with_suffix('.ply')} et {sortie.with_suffix('.npz')}")


if __name__ == "__main__":
    if len(sys.argv) not in (3, 5) and sys.argv[3:] != ["estimer"]:
        sys.exit(__doc__)
    main()
