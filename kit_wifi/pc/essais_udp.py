#!/usr/bin/env python3
"""Essai de la version UDP (version_udp flashée), environ 1 min.
Prérequis : récepteur lancé (--web), Mac sur le Wi-Fi Scan3D-DK, page « connecté », DK en USB.
Usage : python3 essais_udp.py   -> résultats affichés et enregistrés dans ~/scan3d_build/version_udp/"""
import json, os, sys, time, urllib.request
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from essais_wifi import ouvrir_console, cmd   # même console que essais_wifi.py

def etat():
    return json.load(urllib.request.urlopen("http://127.0.0.1:8080/etat", timeout=3))

def mesure(nom, duree=20):
    e0 = etat(); v = []
    for _ in range(duree):
        time.sleep(1); e = etat()
        if e["connecte"]:
            v.append((e["tps"], e["mbps"], e["ips"]))
    e1 = etat()
    if not v:
        return (nom, "DK non connecté")
    m = [sum(x[i] for x in v) / len(v) for i in range(3)]
    return (nom, f"{m[0]:5.1f} trames/s | {m[2]:4.1f} images/s | {m[1]:4.2f} Mbit/s | "
                 f"trames perdues {e1['perdues'] - e0['perdues']} | msg UDP incomplets {e1['udp_incompletes'] - e0['udp_incompletes']}")

if not etat()["connecte"]:
    sys.exit("Le DK n'est pas connecté (attendre « connecté » sur http://127.0.0.1:8080)")
fd = ouvrir_console(); r = []
cmd(fd, "s3d_flux 100 60 320", 3); r.append(mesure("UDP, lidar + couleur 320x240 à 10/s"))
cmd(fd, "s3d_flux 100 60 160", 3); r.append(mesure("UDP, lidar + couleur 160x120 à 10/s"))
cmd(fd, "s3d_flux 0", 3); r.append(mesure("UDP, lidar seul", 15))
cmd(fd, "s3d_flux 100 60 320", 1); cmd(fd, "s3d_udp", 1)
l = ["Essai UDP " + time.strftime("%Y-%m-%d %H:%M"), ""] + [f"{a:38s} {b}" for a, b in r]
l += ["", "Console (dernières lignes) :"] + [x for x in etat()["lignes"][-40:] if "UDP" in x or "flux" in x or "udp" in x]
print("\n".join(l))
f = os.path.expanduser(time.strftime("~/scan3d_build/version_udp/resultats_%Y%m%d_%H%M.txt"))
open(f, "w").write("\n".join(l) + "\n"); print(f"\nEnregistré : {f}")
