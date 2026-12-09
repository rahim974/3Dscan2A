"""Crée la page 3D d'une pièce assemblée : py voir_piece.py nuage_tour_1.npz piece_tour_1.html"""
import base64, json, pathlib, sys
import numpy as np
from assembler import grille, rz

PAS = 0.04
d = np.load(sys.argv[1])
P, N = d["P"], d["N"]
vertical = np.abs(N[:, 2]) < 0.2                                   # aligne les murs principaux sur x et y
angle = np.angle(np.exp(4j * np.arctan2(N[vertical, 1], N[vertical, 0])).mean()) / 4
R = rz(-angle)
P, N = grille(P @ R.T, N @ R.T, PAS)
haut = (np.abs(N[:, 2]) > 0.9) & (P[:, 2] > 0.4)                    # surface horizontale au-dessus du lidar
h, b = np.histogram(P[haut, 2], np.arange(0.4, 4, 0.05))
z_plafond = P[:, 2].max() + 0.2                                    # plafond pas vu
if h.max() >= 50:
    z_plafond = np.median(P[haut & (np.abs(P[:, 2] - b[h.argmax()] - 0.025) < 0.06), 2])
plafond = (P[:, 2] > z_plafond - 0.15) & (np.abs(N[:, 2]) > 0.6)
plafond |= P[:, 2] > z_plafond + 0.02
groupe = np.where(plafond, 0, np.where(np.abs(N[:, 2]) < 0.3, 1, 2)).astype(np.uint8)
b64 = lambda a: base64.b64encode(a.tobytes()).decode()
donnees = dict(n=len(P), p=b64(np.round(P * 1000).astype("<i2")), nm=b64(np.round(N * 127).astype("i1")), g=b64(groupe),
               plafond=round(float(z_plafond), 2), source=pathlib.Path(sys.argv[1]).name, pas=PAS)
modele = pathlib.Path(__file__).with_name("piece_modele.html").read_text(encoding="utf8")
pathlib.Path(sys.argv[2]).write_text(modele.replace("/*DONNEES*/null", json.dumps(donnees)), encoding="utf8")
print(f"{len(P)} points, plafond à {z_plafond:.2f} m au-dessus du lidar. Écrit : {sys.argv[2]}")
