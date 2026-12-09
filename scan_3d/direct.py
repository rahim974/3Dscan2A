"""Scan d'une pièce, appareil tenu à la main, avec la pièce qui se construit en direct dans le navigateur.

    py direct.py salon                                   charge le programme sur la carte et ouvre la page
    py direct.py salon --deja-charge                     le programme scan tourne déjà sur la carte
    py direct.py essai --rejouer mesures_main_2.txt      sans la carte : rejoue un enregistrement à vitesse réelle

Dans la page :
  - Démarrer (ou la barre d'espace) : tenir l'appareil immobile, lidar vers un mur. Le tour part tout seul.
  - La pièce se construit image par image. C'est un aperçu : l'assemblage précis est fait à l'arrêt, en une à deux minutes.
  - L'anneau montre les directions déjà vues, lidar vers le haut (extérieur) puis vers le bas (intérieur).
  - Arrêter (ou la barre d'espace) termine le scan. Sinon, il s'arrête seul après le nombre de tours demandé (2).
La voix donne les mêmes consignes que scanner.py. Ctrl+C dans le terminal ferme le programme.
Il faut numpy et pyserial. Fermer STM32CubeIDE et les terminaux série avant.
"""
import argparse, base64, json, pathlib, re, subprocess, sys, threading, time, webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse
import numpy as np
import assembler_main as am
from lire_scan import decoder, ligne_imu
from scanner import ICI, INCLINAISON, VITESSE_ALERTE, Guide, Son, charger, trouver_port, trouver_programme

VOXEL = 0.04                    # m : un point affiché par cube
VOISINES, OUVERTURE = 14, np.radians(50)    # images déjà placées qui servent à placer la suivante
S_POSITION = 0.03               # m, déplacement permis d'une image à la suivante (0,5 m après un mouvement brusque)
S_SITE, S_CAP = np.radians(0.5), np.radians(0.3)
ATTENTE_IMU = 0.7               # s de mesures de l'IMU à attendre après une image, pour savoir si elle a été secouée


class Apercu:
    """Construit la pièce au fil des images : chaque image est recalée sur les images voisines déjà placées.

    Moins juste que l'assemblage final (sur main_2 : positions à 11 cm près en médiane, 30 cm au pire),
    mais environ 0,1 s par image, alors qu'il en arrive une toutes les 0,58 s.
    """
    def __init__(self, distance):
        self.verrou, self.distance, self.hasard = threading.Lock(), distance, np.random.default_rng(0)
        self.mots, self.reperes, self.expo, self.cartes, self.a_placer = [], [], {}, {}, []
        self.biais, self.debut, self.fin, self.secousses = None, None, None, []
        self.cles, self.corps, self.cap_corr, self.saut = [], np.zeros(3), 0.0, False
        self.points, self.voxels, self.position, self.devant = [], set(), None, None
        self.placees, self.ecartees, self.duree = 0, 0, []
        self.bas, self.haut, self.boite = -1.2, 1.2, [-2, 2, -2, 2]

    def ligne(self, ligne):
        """Appelée pour chaque ligne de la carte et chaque repère du guide. Travail minimal : la lecture ne doit pas prendre de retard."""
        p = ligne.split(";")
        with self.verrou:
            try:
                if p[0] == "F" and len(p) == 6:
                    mots, repere, _ = ligne_imu(p)
                    self.mots.append(mots)
                    self.reperes.append(repere)
                elif p[0] == "E" and len(p) == 4:
                    self.expo[int(p[1])] = (int(p[2]) + int(p[3])) / 2000
                elif p[0] == "C" and len(p) > 4:
                    self.cartes[int(p[1])] = ligne
                    self.a_placer.append(int(p[1]))
                elif p[0] == "T" and len(p) == 3:
                    t = int(p[2]) / 1000
                    if p[1] == "debut":
                        self.debut = t
                    elif p[1] == "fin":
                        self.fin = t
                    elif p[1] == "brusque":
                        self.secousses.append(t)
                elif "Rotation X Y Z" in ligne:                 # décalage du gyroscope mesuré au repos par la carte
                    b = np.array([int(v) for v in re.findall(r"-?\d+", ligne.split(":")[1])[:3]]) / 1000
                    self.biais = b if np.linalg.norm(b) < 1 else None    # plus : la carte a été touchée pendant la mesure
            except (ValueError, IndexError):
                pass

    def suivante(self):
        """Prochaine image prête à placer, ou None. Les images hors du tour sont oubliées."""
        with self.verrou:
            if not self.reperes:
                return None
            maintenant = self.reperes[-1][0] / 1000
            while self.a_placer:
                n = self.a_placer[0]
                t = self.expo.get(n)
                if t is None or self.debut is None:
                    if n + 6 < max(self.cartes):                # tour pas commencé, ou ligne E perdue
                        self.a_placer.pop(0)
                        self.cartes.pop(n, None)
                        continue
                    return None
                if t < self.debut or (self.fin is not None and t > self.fin):
                    self.a_placer.pop(0)
                    self.cartes.pop(n, None)
                    continue
                if maintenant < t + ATTENTE_IMU:
                    return None
                self.a_placer.pop(0)
                return t, self.cartes.pop(n), list(self.mots), list(self.reperes), list(self.secousses)
        return None

    def placer(self, t, ligne, mots, reperes, secousses):
        debut = time.time()
        try:
            imu = decoder(mots, reperes)
        except ValueError:
            return
        carte = np.array([int(v) for v in ligne.split(";")[4:]], float)
        I, rapides, vides = am.images(dict(imu, t_c=[t], cartes=[carte]), secousses=secousses)
        if not I:
            self.ecartees += 1
            self.saut |= any(0 <= t - b <= am.SECOUSSE[1] for b in secousses)
            return
        im = I[0]
        if self.biais is not None:                              # l'angle horizontal de l'IMU dérive à cause de ce décalage
            haut = imu["R"][:, 2, :] @ self.biais
            derive = np.sum((haut[1:] * np.diff(imu["t_q"]))[imu["t_q"][1:] <= t])
            im["M"] = am.rotation(np.radians([0, 0, -derive])) @ im["M"]
        R, c = self._recaler(im)
        P, N = np.vstack([im["P"], im["P2"]]) @ R.T + c, np.vstack([im["N"], im["N2"]]) @ R.T
        cles = np.floor(P / VOXEL).astype(np.int32)
        cles = cles[:, 0].astype(np.int64) * 1_000_000 + cles[:, 1] * 1000 + cles[:, 2]
        _, premiers = np.unique(cles, return_index=True)
        neufs = [i for i in premiers if cles[i] not in self.voxels]
        self.voxels.update(cles[neufs].tolist())
        P, N = P[neufs], N[neufs]
        groupe = np.where((N[:, 2] > 0.8) & (P[:, 2] > 0.3), 0, np.where(np.abs(N[:, 2]) < 0.3, 1, 2)).astype(np.uint8)
        with self.verrou:
            self.points.append((np.round(P * 1000).astype("<i2"), np.round(N * 127).astype("i1"), groupe))
            self.position, self.devant, self.placees = c, R[:, 2], self.placees + 1
            if self.placees % 5 == 1:
                Z = np.concatenate([q[0][:, 2] for q in self.points]) / 1000
                XY = np.concatenate([q[0][:, :2] for q in self.points]) / 1000
                self.bas, self.haut = float(np.percentile(Z, 0.5)), float(np.percentile(Z, 99.5))
                self.boite = [float(v) for v in (*np.percentile(XY[:, 0], [1, 99]), *np.percentile(XY[:, 1], [1, 99]))]
            self.duree.append(time.time() - debut)

    def _recaler(self, im):
        """Place une image sur ses voisines déjà placées : 6 inconnues, l'IMU donne le point de départ."""
        f = im["M"][:2, 2] / np.linalg.norm(im["M"][:2, 2])
        bras = np.r_[self.distance * f, 0]
        Z = am.rotation(np.array([0, 0, self.cap_corr]))
        R, c = Z @ im["M"], self.corps + Z @ bras
        cap = np.arctan2(R[1, 2], R[0, 2])
        voisines = [k for k in self.cles if abs((k[2] - cap + np.pi) % (2 * np.pi) - np.pi) < OUVERTURE][-VOISINES:]
        if voisines:
            Q, NQ = np.concatenate([k[0] for k in voisines]), np.concatenate([k[1] for k in voisines])
            g, w, c0 = self.hasard.integers(0, len(im["P"]), 500), np.zeros(3), c.copy()
            a_priori = np.r_[[1 / S_SITE ** 2] * 2, 1 / S_CAP ** 2, [1 / (0.5 if self.saut else S_POSITION) ** 2] * 3]
            for tour in range(12):
                portee, r = max(0.3 * 0.8 ** tour, 0.07), im["P"][g] @ R.T
                X, Nr = r + c, im["N"][g] @ R.T
                k = am.plus_proches(Q, X)
                d, nq = X - Q[k], NQ[k]
                b = (np.linalg.norm(d, axis=1) < portee) & ((Nr * nq).sum(1) > 0.8)
                if b.sum() < 30:
                    break
                e = (d * nq).sum(1)[b]
                J = np.hstack([np.cross(r[b], nq[b]), nq[b]])
                poids = 0.15 / (1 + (e / 0.02) ** 2) / 0.02 ** 2
                H, grad = J.T * poids @ J, J.T * poids @ e
                H[range(6), range(6)] += a_priori
                grad += a_priori * np.r_[w, c - c0]
                x = -np.linalg.solve(H, grad)
                R, w, c = am.rotation(x[:3]) @ R, w + x[:3], c + x[3:]
            self.cap_corr += w[2]
        self.corps, self.saut = c - am.rotation(np.array([0, 0, self.cap_corr])) @ bras, False
        g = self.hasard.choice(len(im["P"]), min(400, len(im["P"])), replace=False)
        self.cles.append((im["P"][g] @ R.T + c, im["N"][g] @ R.T, cap))
        return R, c

    def boucle(self, fini):
        while not fini.is_set():
            image = self.suivante()
            if image is None:
                time.sleep(0.03)
            else:
                self.placer(*image)

    def nouveaux_points(self, depuis):
        with self.verrou:
            lots = self.points[depuis:]
            total = len(self.points)
        b64 = lambda a: base64.b64encode(a.tobytes()).decode()
        if not lots:
            return dict(lots=total, n=0, p="", nm="", g="")
        return dict(lots=total, n=sum(len(l[0]) for l in lots), p=b64(np.concatenate([l[0] for l in lots])),
                    nm=b64(np.concatenate([l[1] for l in lots])), g=b64(np.concatenate([l[2] for l in lots])))


class Scan:
    """Relie la carte, le guide, l'aperçu, l'assemblage final et la page."""
    def __init__(self, nom, son, tours, distance):
        self.son, self.distance = son, distance
        self.mesures, self.nuage, self.page = ICI / f"mesures_{nom}.txt", ICI / f"nuage_{nom}", ICI / f"piece_{nom}.html"
        self.guide, self.apercu = Guide(son, tours, bouton=True), Apercu(distance)
        self.verrou, self.lecture_finie, self.tout_fini = threading.Lock(), threading.Event(), threading.Event()
        self.phase, self.avancement_final, self.message = "carte", 0, ""

    # ---------------------------------------------------------------- carte
    def lire(self, lire_octets, attente_max=60):
        """Écrit les lignes de la carte et les repères du guide, et les passe à l'aperçu, jusqu'à la fin du scan."""
        reste, vu, affiche, fin = b"", time.time(), 0.0, None
        with open(self.mesures, "w", encoding="utf8", newline="\n") as f:
            while not self.tout_fini.is_set():
                octets = lire_octets()
                if octets is None:
                    break                                        # fin d'un fichier rejoué
                if octets:
                    vu = time.time()
                *lignes, reste = (reste + octets).split(b"\n")
                for brute in lignes:
                    ligne = brute.decode("utf8", "replace").rstrip("\r")
                    with self.verrou:
                        reperes = self.guide.traiter(ligne)
                    f.write(ligne + "\n")
                    self.apercu.ligne(ligne)
                    for repere in reperes:
                        f.write(repere + "\n")
                        self.apercu.ligne(repere)
                if not lignes:
                    with self.verrou:                            # repères des boutons sans nouvelle ligne de la carte
                        for repere in self.guide.traiter(""):
                            f.write(repere + "\n")
                            self.apercu.ligne(repere)
                if self.guide.panne:
                    break
                if time.time() - affiche > 0.5:
                    affiche = time.time()
                    print("\r" + self.guide.ecran().ljust(118)[:118], end="", flush=True)
                if self.guide.etat == "fini":
                    fin = fin or time.time()
                    if time.time() - fin > 1.5:                  # laisse arriver la dernière image et l'IMU qui la suit
                        break
                if time.time() - vu > attente_max:
                    self.guide.panne = f"Plus rien sur le port série depuis {attente_max} s"
                    break
            if self.guide.etat == "tour":                       # enregistrement rejoué jusqu'au bout, ou arrêt du programme
                f.write(f"T;fin;{self.guide.t}\n")
        print()
        self.lecture_finie.set()

    def apres(self):
        """Une fois la lecture finie : assemblage précis, puis page 3D de la pièce."""
        self.lecture_finie.wait()
        if self.guide.panne:
            self.phase, self.message = "panne", self.guide.panne
            self.son.jouer("erreur")
            return
        if self.guide.images < 8:
            self.phase = "panne"
            self.message = f"Seulement {self.guide.images} image(s) pendant le tour : rien à assembler. Enregistrement gardé dans {self.mesures.name}."
            return
        self.phase = "assemblage"
        try:
            am.assembler(self.mesures, self.nuage, self.distance,
                         suivi=lambda k, n: setattr(self, "avancement_final", 100 * k // n))
            subprocess.run([sys.executable, str(ICI / "voir_piece.py"), str(self.nuage.with_suffix(".npz")), str(self.page)], check=True)
        except (SystemExit, Exception) as e:
            self.phase, self.message = "panne", f"Assemblage impossible : {e}. Enregistrement gardé dans {self.mesures.name}."
            self.son.jouer("erreur")
            return
        self.phase = "resultat"
        self.son.jouer("resultat")
        print(f"Pièce prête : {self.page}")

    # ---------------------------------------------------------------- page
    def bouton(self, action):
        with self.verrou:
            if action == "demarrer":
                self.guide.demarrer()
            elif action == "arreter":
                self.guide.arreter()

    def consigne(self):
        """Phrase principale de la page, son niveau, et l'icône qui l'accompagne."""
        g = self.guide
        if self.phase == "panne":
            return self.message or "Problème : voir le terminal.", "alerte", "stop"
        if self.phase == "assemblage":
            return "Tu peux reposer l'appareil. Assemblage précis de la pièce.", "info", "attente"
        if self.phase == "resultat":
            return "La pièce est prête.", "ok", "ok"
        if g.etat == "demarrage":
            return "La carte démarre. Ne touche pas l'appareil.", "info", "attente"
        if g.etat == "attente":
            if not g.demande:
                return "Prends l'appareil, place-toi au milieu de la pièce, puis appuie sur Démarrer.", "info", None
            if abs(g.site) > 45:
                return "Redresse l'appareil : le lidar doit regarder un mur.", "attention", "haut" if g.site < 0 else "bas"
            return "Ne bouge plus, lidar vers un mur.", "info", "stop"
        if g.etat == "fini":
            return "C'est terminé. Tu peux reposer l'appareil.", "ok", "ok"
        if g.t - g.derniere_secousse < 4000:
            return "Mouvement brusque : reviens à ta place, puis continue.", "alerte", "stop"
        if g.vitesse > VITESSE_ALERTE:
            return "Trop vite : ralentis.", "attention", "stop"
        bas, haut = INCLINAISON["bas" if g.tours_finis % 2 else "haut"]
        if g.site > haut:
            return "Baisse un peu le lidar.", "attention", "bas"
        if g.site < bas:
            return "Remonte un peu le lidar.", "attention", "haut"
        m = g.manque()
        if not m:
            return "Continue à tourner lentement.", "info", None
        return ("Tourne lentement vers la gauche." if m > 0 else "Tourne lentement vers la droite."), "info", "gauche" if m > 0 else "droite"

    def etat(self):
        g, a = self.guide, self.apercu
        with self.verrou:
            texte, niveau, icone = self.consigne()
            bas, haut = INCLINAISON["bas" if g.tours_finis % 2 else "haut"]
            e = dict(phase=self.phase if self.phase != "carte" else g.etat, demande=g.demande, consigne=texte, niveau=niveau, icone=icone,
                     tours=g.tours, tours_finis=g.tours_finis, avancement=round(g.avancement(), 2), images=g.images,
                     vus=sorted(g.vus), couverts=[sorted(v) for v in g.couverts], cap=round(g.cap_prec, 1),
                     site=round(g.site, 1), cible=[bas, haut, -15 if g.tours_finis % 2 else 15],
                     vitesse=round(g.vitesse), vitesse_max=VITESSE_ALERTE, assemblage=self.avancement_final)
        with a.verrou:
            e.update(lots=len(a.points), placees=a.placees, ecartees=a.ecartees, bas=a.bas, haut=a.haut, boite=a.boite,
                     position=None if a.position is None else [round(float(v), 3) for v in a.position],
                     devant=None if a.devant is None else [round(float(v), 3) for v in a.devant],
                     points=sum(len(p[0]) for p in a.points))
        return e


def serveur(scan, port):
    page = (ICI / "direct_page.html").read_bytes()

    class Requete(BaseHTTPRequestHandler):
        def envoyer(self, corps, type_="application/json; charset=utf-8", code=200):
            self.send_response(code)
            self.send_header("Content-Type", type_)
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(corps)))
            self.end_headers()
            self.wfile.write(corps)

        def do_GET(self):
            u = urlparse(self.path)
            if u.path == "/":
                self.envoyer(page, "text/html; charset=utf-8")
            elif u.path == "/etat":
                self.envoyer(json.dumps(scan.etat()).encode())
            elif u.path == "/points":
                depuis = int(parse_qs(u.query).get("depuis", ["0"])[0])
                self.envoyer(json.dumps(scan.apercu.nouveaux_points(depuis)).encode())
            elif u.path == "/piece" and scan.phase == "resultat":
                self.envoyer(scan.page.read_bytes(), "text/html; charset=utf-8")
            else:
                self.envoyer(b"introuvable", "text/plain", 404)

        def do_POST(self):
            action = urlparse(self.path).path.strip("/")
            if action in ("demarrer", "arreter"):
                scan.bouton(action)
                self.envoyer(b"{}")
            else:
                self.envoyer(b"introuvable", "text/plain", 404)

        def log_message(self, *args):
            pass

    for essai in range(port, port + 20):
        try:
            return ThreadingHTTPServer(("127.0.0.1", essai), Requete)
        except OSError:
            continue
    sys.exit(f"Aucun port libre entre {port} et {port + 19}")


def rejouer(fichier, vitesse):
    """Lecture d'un enregistrement au rythme où il a été fait. Les repères T de l'ancien guide sont retirés."""
    lignes = [l for l in pathlib.Path(fichier).read_bytes().split(b"\n") if not l.startswith(b"T;")]
    etat = dict(i=0, depart=None)

    def lire_octets():
        if etat["i"] >= len(lignes):
            return None
        ligne = lignes[etat["i"]]
        p = ligne.split(b";")
        if p[0] in (b"F", b"E", b"L") and len(p) > 2:
            ms = int(p[2] if p[0] == b"E" else p[1]) / 1000
            if etat["depart"] is None:
                etat["depart"] = time.time() - ms / vitesse
            attente = etat["depart"] + ms / vitesse - time.time()
            if attente > 0:
                time.sleep(min(attente, 0.05))
                return b""
        etat["i"] += 1
        return ligne + b"\n"
    return lire_octets


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("nom")
    a.add_argument("--tours", type=float, default=2)
    a.add_argument("--distance", type=float, default=25, help="lidar / axe du corps, en cm")
    a.add_argument("--port")
    a.add_argument("--deja-charge", action="store_true")
    a.add_argument("--muet", action="store_true")
    a.add_argument("--rejouer", metavar="FICHIER", help="essai sans la carte, avec un enregistrement")
    a.add_argument("--vitesse", type=float, default=1, help="avec --rejouer : 2 pour aller deux fois plus vite")
    a.add_argument("--web", type=int, default=8765, help="port de la page")
    a.add_argument("--sans-navigateur", action="store_true")
    a = a.parse_args()
    son = Son(a.muet)
    scan = Scan(a.nom, son, a.tours, a.distance / 100)
    if scan.mesures.exists():
        sys.exit(f"{scan.mesures.name} existe déjà : choisir un autre nom.")
    http = serveur(scan, a.web)
    adresse = f"http://127.0.0.1:{http.server_address[1]}/"
    threading.Thread(target=http.serve_forever, daemon=True).start()
    threading.Thread(target=scan.apercu.boucle, args=(scan.tout_fini,), daemon=True).start()
    threading.Thread(target=scan.apres, daemon=True).start()
    print(f"Page : {adresse}")
    if not a.sans_navigateur:
        webbrowser.open(adresse)

    port = None
    try:
        if a.rejouer:
            scan.lire(rejouer(a.rejouer, a.vitesse))
        else:
            import serial
            port = serial.Serial()
            port.port, port.baudrate, port.timeout = a.port or trouver_port(), 921600, 0.05
            try:
                port.open()
            except serial.SerialException as e:
                sys.exit(f"Port {port.port} occupé ou absent : fermer les terminaux série. ({e})")
            port.set_buffer_size(rx_size=1 << 20)                # Windows
            port.reset_input_buffer()
            if a.deja_charge:
                print("Reposer l'appareil, puis appuyer sur USER1 pour recommencer un scan.")
            else:
                print("Chargement du programme. Ne pas toucher l'appareil.")
                son.jouer("demarrage")
                charger(trouver_programme())
            scan.lire(lambda: port.read(max(1, port.in_waiting)))
        if port:
            port.close()
        print("Lecture terminée. La page reste ouverte ; Ctrl+C pour quitter.")
        while True:
            time.sleep(0.5)
    except KeyboardInterrupt:
        print("\nFermeture.")
    finally:
        scan.tout_fini.set()
        if port and port.is_open:
            port.close()


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf8", errors="replace")
    main()
