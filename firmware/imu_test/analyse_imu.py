"""Analyse de mesures_imu_mouvement.csv : python analyse_imu.py [fichier.csv]

Compare deux calculs independants de l'inclinaison de l'IMU externe :
  - accelerometre : direction de la gravite mesuree ;
  - gyroscope     : direction de depart, tournee par les vitesses de rotation.
Les 9 premieres secondes doivent etre immobiles (calcul du biais du gyroscope).
Aucune bibliotheque a installer.
"""
import csv
import math
import os
import statistics as st
import sys

# Etapes annoncees pendant l'enregistrement, puis fenetre stable utilisee (s)
ETAPES = [("a plat", 5, 9), ("sur la tranche", 16, 20), ("a l'envers", 24, 29), ("retour a plat", 55, 60)]


def tourne(v, w, dt):
    """Rotation du vecteur v par la vitesse w (rad/s) pendant dt (formule de Rodrigues)."""
    angle = math.sqrt(sum(x * x for x in w)) * dt
    if angle < 1e-12:
        return v
    k = [x * dt / angle for x in w]
    c, s = math.cos(angle), math.sin(angle)
    p = sum(a * b for a, b in zip(k, v))
    x = [k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0]]
    return [v[i] * c + x[i] * s + k[i] * p * (1 - c) for i in range(3)]


def unitaire(v):
    n = math.sqrt(sum(x * x for x in v))
    return [x / n for x in v]


def ecart(a, b):
    """Angle entre deux vecteurs unitaires, en degres."""
    return math.degrees(math.acos(max(-1.0, min(1.0, sum(x * y for x, y in zip(a, b))))))


def main():
    defaut = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mesures_imu_mouvement.csv")
    with open(sys.argv[1] if len(sys.argv) > 1 else defaut, encoding="utf-8") as f:
        m = [{k: int(v) for k, v in r.items()} for r in csv.DictReader(f, delimiter=";")]
    t0 = m[0]["t_ms"]
    acc = [[r["ax"], r["ay"], r["az"]] for r in m]
    gyr = [[r["gx"], r["gy"], r["gz"]] for r in m]
    t = [(r["t_ms"] - t0) / 1000 for r in m]
    pas = [b["t_ms"] - a["t_ms"] for a, b in zip(m, m[1:])]
    print(f"{len(m)} mesures, {t[-1]:.1f} s, periode {min(pas)} a {max(pas)} ms")

    repos = [i for i, x in enumerate(t) if x < 9]
    biais = [st.mean(gyr[i][k] for i in repos) for k in range(3)]
    depart = unitaire([st.mean(acc[i][k] for i in repos) for k in range(3)])
    print("Biais du gyroscope (mdps) :", [round(b) for b in biais])

    w = [[math.radians((g[k] - biais[k]) / 1000) for k in range(3)] for g in gyr]
    v, par_gyro = depart, [depart]
    for i in range(1, len(m)):
        # Dans le repere du capteur, la gravite tourne en sens inverse
        v = tourne(v, [-(w[i][k] + w[i - 1][k]) / 2 for k in range(3)], t[i] - t[i - 1])
        par_gyro.append(v)
    par_acc = [unitaire(a) for a in acc]

    print("\nEtape            acceleration (mg)        angle acc.  angle gyro")
    for nom, a, b in ETAPES:
        q = [i for i, x in enumerate(t) if a <= x <= b]
        if not q:
            continue
        moy = [round(st.mean(acc[i][k] for i in q)) for k in range(3)]
        print(f"{nom:<16} {str(moy):<24} {st.mean(ecart(par_acc[i], depart) for i in q):8.1f}"
              f"  {st.mean(ecart(par_gyro[i], depart) for i in q):10.1f}")

    e = [ecart(a, g) for a, g in zip(par_acc, par_gyro)]
    print(f"\nEcart entre les deux : median {st.median(e):.1f}, moyen {st.mean(e):.1f}, maximal {max(e):.1f} degres")


if __name__ == "__main__":
    main()
