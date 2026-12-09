"""Lit un enregistrement du programme scan (lidar + IMU à 120 Hz) et contrôle sa qualité.

    py lire_scan.py mesures_scan_repos.txt
"""
import pathlib, sys
import numpy as np

W, H = 54, 42
PAS_DATE = 21.75e-6                                # s, horloge de l'IMU (pilote ST)
ROTATION, ACCEL, DATE, ORIENTATION = 0x01, 0x02, 0x04, 0x13

# Axes de l'IMU exprimés dans le repère du lidar (x droite, y bas, z devant) :
# x de l'IMU = haut de l'image, y = droite, z = devant. Les deux cartes sont à plat sur la même plaque.
IMU_VERS_LIDAR = np.array([[0, 1, 0], [-1, 0, 0], [0, 0, 1]], float)


def matrices(q):
    """Quaternions (x, y, z, w) -> matrices 3 x 3."""
    x, y, z, w = q.T
    return np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
                     2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                     2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1).reshape(-1, 3, 3)


def ligne_imu(p):
    """Ligne F découpée -> mots de 7 octets de la FIFO, repère (ms de la STM32, date de l'IMU), pertes. ValueError si abîmée."""
    brut = bytes.fromhex(p[5])
    if len(p) != 6 or len(brut) != 7 * int(p[3]):
        raise ValueError
    return np.frombuffer(brut, np.uint8).reshape(-1, 7), (int(p[1]), int(p[2])), int(p[4])


def decoder(mots, reperes):
    """Mots de la FIFO et repères de toutes les lignes F -> mesures de l'IMU datées sur l'horloge de la STM32, en s.

    ValueError s'il n'y a pas encore assez de mesures pour dater.
    """
    mots = np.concatenate(mots)
    tag, val = mots[:, 0] >> 3, mots[:, 1:].copy()
    val16 = val.view("<i2")

    # chaque instant de mesure commence par une nouvelle valeur du compteur de 2 bits (bits 2 et 1 de l'étiquette)
    cpt = (mots[:, 0] >> 1) & 3
    instant = np.concatenate([[0], np.cumsum(np.diff(cpt.astype(int)) != 0)])
    d = tag == DATE
    dates = val[d, :4].copy().view("<u4").ravel().astype(float)
    r = np.array(reperes, float)
    if d.sum() < 2 or len(r) < 2 or np.ptp(r[:, 1]) == 0:
        raise ValueError("Enregistrement trop court")
    pente, origine = np.polyfit(instant[d], dates, 1)
    ecart_date = np.abs(np.polyval([pente, origine], instant[d]) - dates).max() * PAS_DATE

    # horloge de l'IMU -> horloge de la STM32
    a, b = np.polyfit(r[:, 1], r[:, 0] / 1000, 1)
    temps = lambda i: a * (pente * i + origine) + b

    g, acc, o = tag == ROTATION, tag == ACCEL, tag == ORIENTATION
    q = np.zeros((o.sum(), 4))
    q[:, :3] = val[o].copy().view("<f2")
    n2 = (q[:, :3] ** 2).sum(1)
    q[:, 3] = np.sqrt(np.clip(1 - n2, 0, None))
    q /= np.linalg.norm(q, axis=1)[:, None]
    return dict(t_g=temps(instant[g]), gyro=val16[g] * 0.070, t_a=temps(instant[acc]), acc=val16[acc] * 0.122e-3,
                t_q=temps(instant[o]), R=matrices(q),
                ecart_date=ecart_date, frequence=1 / (a * pente), derive_horloge=a / PAS_DATE - 1)


def lire(fichier):
    texte = pathlib.Path(fichier).read_text(encoding="utf8", errors="replace")
    texte = texte[max(texte.rfind("=== TEST SCAN"), 0):]
    mots, reperes, pertes, rejets = [], [], 0, 0
    expo, cartes = {}, {}
    for ligne in texte.splitlines():
        p = ligne.split(";")
        try:
            if p[0] == "F" and len(p) == 6:
                m, r, n = ligne_imu(p)
                mots.append(m)
                reperes.append(r)
                pertes += n
            elif p[0] == "E" and len(p) == 4:
                expo[int(p[1])] = (int(p[2]) + int(p[3])) / 2000     # milieu de la mesure, en s
            elif p[0] == "C" and len(p) == 4 + W * H:
                cartes[int(p[1])] = [int(v) for v in p[4:]]
        except ValueError:
            rejets += 1
    if not mots or not cartes:
        sys.exit("Pas de mesures du programme scan dans " + str(fichier))
    try:
        imu = decoder(mots, reperes)
    except ValueError as e:
        sys.exit(str(e))
    nums = sorted(set(expo) & set(cartes))
    return dict(imu, t_c=np.array([expo[n] for n in nums]), num=np.array(nums), cartes=np.array([cartes[n] for n in nums], float),
                pertes=pertes, rejets=rejets)


if __name__ == "__main__":
    import nuage_lidar as nl
    s = lire(sys.argv[1])
    duree = s["t_q"][-1] - s["t_q"][0]
    print(f"Lidar : {len(s['num'])} images en {duree:.1f} s, {np.sum(np.diff(s['num']) != 1)} manquante(s), "
          f"{1 / np.median(np.diff(s['t_c'])):.2f} image/s")
    print(f"IMU   : {len(s['gyro'])} rotations, {len(s['acc'])} accélérations, {len(s['R'])} orientations, "
          f"soit {s['frequence']:.1f} Hz. FIFO débordée {s['pertes']} fois, {s['rejets']} ligne(s) rejetée(s)")
    print(f"Dates : régulières à {1000 * s['ecart_date']:.2f} ms près, horloges IMU / STM32 écartées de {100 * s['derive_horloge']:.2f} %")
    print("Rotation moyenne (dps) :", s["gyro"].mean(0).round(3), " écart-type :", s["gyro"].std(0).round(3))
    haut_a = s["acc"].mean(0)
    print(f"Accélération moyenne (g) : {haut_a.round(3)}, norme {np.linalg.norm(haut_a):.3f}")
    haut_q = s["R"][-1].T @ [0, 0, 1]
    print("Haut selon l'accéléromètre, repère lidar :", (IMU_VERS_LIDAR @ haut_a / np.linalg.norm(haut_a)).round(3))
    print("Haut selon l'orientation SFLP            :", (IMU_VERS_LIDAR @ haut_q).round(3))
    # dérive de l'orientation, capteur immobile
    n = len(s["R"])
    for k in (n // 4, n // 2, n - 1):
        D = s["R"][n // 8].T @ s["R"][k]
        print(f"  rotation SFLP depuis t = {s['t_q'][n // 8] - s['t_q'][0]:.0f} s, à t = {s['t_q'][k] - s['t_q'][0]:4.0f} s : "
              f"{np.degrees(np.arccos(np.clip((np.trace(D) - 1) / 2, -1, 1))):.2f}°")
    z = nl.mediane(s["cartes"][3:])
    P = nl.en_xyz(z).reshape(-1, 3)
    ok = (~np.isnan(z) & ~nl.points_volants(z)).ravel()
    for pl in nl.plans(P, np.flatnonzero(ok & (P[:, 2] > 1200)), maximum=4):
        print(f"Plan : {len(pl['zones'])} points, normale {pl['n'].round(3)}, à {pl['d']:.0f} mm, écart {pl['ecart']:.1f} mm, "
              f"angle avec la verticale de l'IMU {np.degrees(np.arccos(abs(pl['n'] @ (IMU_VERS_LIDAR @ haut_a)) / np.linalg.norm(haut_a))):.1f}°")
