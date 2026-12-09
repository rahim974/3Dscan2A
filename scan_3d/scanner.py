"""Scan d'une pièce, appareil tenu à la main : charge le programme, guide avec une voix, enregistre, assemble et affiche.

    py scanner.py main_1                 deux tours, appareil tenu à environ 25 cm du corps
    py scanner.py main_1 --tours 1       un seul tour
    py scanner.py main_1 --distance 45   bras tendus (en cm)
    py scanner.py main_1 --deja-charge   le programme scan tourne déjà sur la carte
    py scanner.py --sons                 écouter les consignes

Déroulement, tout est dit par une voix (phrases dans sons/textes.txt) :
  1. Ne pas toucher l'appareil pendant le démarrage : la carte teste l'IMU.
  2. Prendre l'appareil, se placer au milieu de la pièce, à environ 25 cm du corps, lidar vers un mur
     et un peu vers le haut (15°), puis rester immobile.
  3. Au signal, faire un tour sur soi-même, environ 20 s ou plus, lidar un peu vers le haut (15°).
     Puis baisser le lidar vers le sol (15 à 20°) et revenir dans l'autre sens. La voix corrige l'inclinaison.
  4. Quand c'est terminé, reposer l'appareil. La pièce s'ouvre après une à deux minutes.
Un pas ou un geste brusque est signalé par la voix : revenir à sa place, puis continuer.
Ctrl+C arrête le tour avant la fin et assemble ce qui est enregistré.
Pour voir la pièce se construire pendant le scan, avec un bouton Démarrer / Arrêter : direct.py.
Il faut numpy et pyserial. Fermer STM32CubeIDE et les terminaux série avant.
"""
import argparse, pathlib, queue, subprocess, sys, threading, time, webbrowser
import numpy as np
from lire_scan import matrices, IMU_VERS_LIDAR, ROTATION, ACCEL, ORIENTATION

ICI = pathlib.Path(__file__).resolve().parent
SONS = dict(l.split("|", 1) for l in (ICI / "sons" / "textes.txt").read_text(encoding="utf8").splitlines() if "|" in l)
RAPPEL = 7.0                     # s : la consigne est répétée tant qu'elle n'est pas suivie
# Inclinaison du lidar, en ° (positif = vers le haut). Aller vers le haut, retour vers le bas pour voir le sol et les meubles.
# Au-delà, l'aller et le retour n'ont plus assez de zones communes pour être assemblés.
INCLINAISON = {"haut": (-2, 28), "bas": (-30, -8)}
VITESSE_ALERTE = 35.0            # °/s ; à 1,7 image/s, 20° entre deux images
IMMOBILE, DUREE_IMMOBILE = 8.0, 2.5     # °/s, s
PRISE_EN_MAIN = 15.0             # ° : en dessous, l'appareil est considéré comme encore posé (un choc sur la table ne compte pas)
# Mouvement brusque : la vitesse horizontale de l'appareil change de plus de 0,5 m/s en une demi-seconde.
# En tournant normalement, sur les scans main_1 et main_2 : 0,24 m/s au plus. Un pas lent n'est pas détecté.
BRUSQUE, FENETRE_BRUSQUE = 0.5, 0.5     # m/s, s


class Son:
    """Dit les consignes sans bloquer l'enregistrement."""
    def __init__(self, muet=False):
        self.file, self.muet = queue.Queue(), muet
        threading.Thread(target=self._boucle, daemon=True).start()

    def jouer(self, nom):
        if self.file.qsize() < 3:
            self.file.put(nom)

    def _boucle(self):
        while True:
            nom = self.file.get()
            if not self.muet:
                try:
                    import winsound
                    winsound.PlaySound(str(ICI / "sons" / f"{nom}.wav"), winsound.SND_FILENAME | winsound.SND_NODEFAULT)
                except (ImportError, RuntimeError) as e:
                    print(f" Voix impossible ({nom}) : {e}", flush=True)
            self.file.task_done()


class Guide:
    """Suit le scan à partir des lignes de la carte. traiter() renvoie les lignes à ajouter au fichier.

    bouton : le scan démarre avec demarrer() au lieu de la prise en main ; arreter() le termine.
    """
    def __init__(self, son, tours, bouton=False):
        self.son, self.tours, self.vus = son, tours, set()  # vus : directions de 10° déjà regardées pendant ce tour
        self.bouton, self.demande, self.en_attente = bouton, False, []
        self.couverts, self.cap_debut, self.sens_avant = [], 0.0, 0   # directions vues aux tours finis, sens du tour d'avant
        self.dv, self.secousse, self.derniere_secousse = np.zeros((0, 2)), 0.0, -1e9
        self.etat, self.images, self.t = "demarrage", 0, 0
        self.bouge, self.angle, self.immobile_depuis = False, 0.0, None
        self.cap = self.cap_prec = self.site = self.vitesse = 0.0
        self.tours_finis, self.derniere_alerte, self.rappel = 0, -1e9, 0
        self.mal_incline = None
        self.sens, self.message, self.panne = 0, "", ""

    def traiter(self, ligne):
        sortie, self.en_attente = self.en_attente, []
        if ligne.startswith("=== TEST SCAN"):
            if self.etat not in ("demarrage", "fini"):
                self.message = "La carte a redémarré (bouton USER1 ?). Reposer l'appareil."
            message = self.message
            self.__init__(self.son, self.tours, self.bouton)
            self.message = message
        elif "ECHEC" in ligne or "HARDFAULT" in ligne:
            self.panne = ligne.strip()
        elif "PRET A SCANNER" in ligne:
            self.etat, self.message = "attente", ""
            self.son.jouer("pret_bouton" if self.bouton else "pret")
        elif ligne.startswith("C;") and self.etat == "tour":
            self.images += 1
        elif ligne.startswith("F;") and self.etat not in ("demarrage", "fini"):
            sortie += self._mouvement(ligne)
        return sortie

    def demarrer(self):
        """Bouton Démarrer : le tour part dès que l'appareil est immobile."""
        if self.etat == "attente" and not self.demande:
            self.demande, self.immobile_depuis = True, None
            self.son.jouer("immobile")

    def arreter(self):
        """Bouton Arrêter : termine le tour, ou annule un démarrage demandé."""
        if self.etat == "tour":
            self.etat = "fini"
            self.son.jouer("arret")
            self.en_attente.append(f"T;fin;{self.t}")
        elif self.etat == "attente":
            self.demande = False

    def manque(self):
        """Côté où il reste des directions à regarder pendant ce tour : 1 à gauche, -1 à droite, 0 s'il n'en reste pas."""
        if len(self.vus) == 36:
            return 0
        if len(self.vus) < 3 and self.sens_avant:
            return -self.sens_avant                             # nouveau tour : repartir dans l'autre sens
        ecarts = [((10 * k + 5 - self.cap_prec) + 180) % 360 - 180 for k in set(range(36)) - self.vus]
        gauche, droite = min([e for e in ecarts if e >= 0], default=999), min([-e for e in ecarts if e < 0], default=999)
        if abs(gauche - droite) < 10:                             # aussi près des deux côtés : continuer dans le même sens
            return 1 if self.cap >= self.cap_debut else -1
        return 1 if gauche < droite else -1

    def _mouvement(self, ligne):
        p = ligne.strip().split(";")
        try:
            t, mots = int(p[1]), np.frombuffer(bytes.fromhex(p[5]), np.uint8).reshape(-1, 7)
        except (ValueError, IndexError):
            return []
        tag = mots[:, 0] >> 3
        g, o = mots[tag == ROTATION, 1:].copy().view("<i2") * 0.070, mots[tag == ORIENTATION, 1:].copy().view("<f2").astype(float)
        a = mots[tag == ACCEL, 1:].copy().view("<i2") * 0.122e-3
        if not len(g) or not len(o):
            return []
        self.t, self.vitesse = t, float(np.linalg.norm(g, axis=1).mean())
        q = np.column_stack([o, np.sqrt(np.clip(1 - (o ** 2).sum(1), 0, None))])
        M = matrices(q / np.linalg.norm(q, axis=1)[:, None])
        devant = (M @ IMU_VERS_LIDAR.T)[:, :, 2]
        n = min(len(a), len(M))                                 # accélération sans la pesanteur, dans le repère de la pièce
        lineaire = np.einsum("nij,nj->ni", M[len(M) - n:], a[len(a) - n:]) - [0, 0, 1]
        self.dv = np.vstack([self.dv, lineaire[:, :2] * 9.81 / 120])[-int(120 * FENETRE_BRUSQUE):]
        self.secousse = float(np.linalg.norm(self.dv.sum(0)))
        self.site = float(np.degrees(np.arcsin(np.clip(devant[-1, 2], -1, 1))))
        cap = np.degrees(np.arctan2(devant[:, 1], devant[:, 0]))

        if self.etat == "attente":                              # attend un mouvement, puis l'immobilité en main
            self.cap_prec = cap[-1]
            if self.vitesse > 3:
                self.angle += self.vitesse * len(g) / 120
            self.bouge = self.demande if self.bouton else self.angle > PRISE_EN_MAIN
            if not self.bouge or self.vitesse > IMMOBILE or abs(self.site) > 45:
                self.immobile_depuis = None
            elif self.immobile_depuis is None:
                self.immobile_depuis = t
            elif t - self.immobile_depuis >= 1000 * DUREE_IMMOBILE:
                self.etat, self.cap, self.cap_debut, self.rappel = "tour", 0.0, 0.0, t
                self.son.jouer("depart")
                return [f"T;debut;{self.immobile_depuis + 300}"]
            if self.bouge and abs(self.site) > 45 and self.vitesse < 15 and t - self.rappel > 1000 * RAPPEL:
                self.rappel = t
                self.son.jouer("redresse")
            return []

        # un tour est fini quand toutes les directions ont été regardées, dans un sens ou dans l'autre
        bas, haut = INCLINAISON["bas" if self.tours_finis % 2 else "haut"]
        for c in cap:
            self.cap += (c - self.cap_prec + 180) % 360 - 180
            self.cap_prec = c
            if bas <= self.site <= haut:                        # une direction ne compte que si le lidar est bien incliné
                self.vus.add(int(c % 360 // 10))
        sortie = []
        if self.secousse > BRUSQUE and t - self.derniere_secousse > 2000:
            self.derniere_secousse = self.rappel = t
            self.son.jouer("brusque")
            sortie.append(f"T;brusque;{t - 250}")              # milieu de la fenêtre de mesure
        if self.vitesse < IMMOBILE and t - self.rappel > 1000 * RAPPEL:
            if self.tours_finis == 0 and len(self.vus) < 4:
                self.rappel = t
                self.son.jouer("depart")
            elif self.manque():
                self.rappel = t
                self.son.jouer("gauche" if self.manque() > 0 else "droite")
        if bas <= self.site <= haut:
            self.mal_incline = None
        elif self.mal_incline is None:
            self.mal_incline = t
        elif t - self.mal_incline > 1500 and t - self.rappel > 5000:
            self.rappel = t
            self.son.jouer("baisse" if self.site > haut else "remonte")
        if self.vitesse > VITESSE_ALERTE and t - self.derniere_alerte > 4000:
            self.derniere_alerte = t
            self.son.jouer("vite")
        if self.avancement() >= self.tours:
            self.etat = "fini"
            self.couverts.append(self.vus)
            self.son.jouer("fin")
            return sortie + [f"T;fin;{t}"]
        if len(self.vus) == 36:
            self.couverts.append(self.vus)
            self.sens_avant = 1 if self.cap >= self.cap_debut else -1
            self.tours_finis, self.vus, self.cap_debut = self.tours_finis + 1, set(), self.cap
            self.rappel = t + 4000                              # le temps de dire la phrase et de changer l'inclinaison
            self.son.jouer("tour" if self.tours_finis % 2 else "tour_haut")
        return sortie

    def avancement(self):
        """En tours."""
        return self.tours_finis + len(self.vus) / 36

    def ecran(self):
        if self.etat == "demarrage":
            return "Démarrage de la carte : ne pas toucher l'appareil." + (" " + self.message if self.message else "")
        if self.etat == "attente":
            if abs(self.site) > 45 and self.bouge:
                return f"Tenir le lidar vers un mur : il est incliné de {self.site:+.0f}°."
            if self.bouton and not self.demande:
                return "Prendre l'appareil en main, près du corps, puis appuyer sur Démarrer."
            return "Prendre l'appareil en main, près du corps, lidar vers un mur, et rester immobile."
        barre = int(30 * min(self.avancement() / self.tours, 1))
        return (f"[{'#' * barre}{'.' * (30 - barre)}] {self.avancement():4.1f} / {self.tours:g} tours  {self.images:3d} images  "
                f"{self.vitesse:3.0f}°/s  inclinaison {self.site:+3.0f}°  {'(viser -15°)' if self.tours_finis % 2 else '(viser +15°)'}"
                f"{' TROP VITE' if self.vitesse > VITESSE_ALERTE else ''}{' BRUSQUE' if self.t - self.derniere_secousse < 3000 else ''}")


def trouver_port():
    from serial.tools import list_ports
    stlink = [p.device for p in list_ports.comports() if p.vid == 0x0483]
    if len(stlink) != 1:
        sys.exit("Carte introuvable : brancher le câble ST-LINK du kit." if not stlink else f"Plusieurs cartes ST : choisir avec --port ({', '.join(stlink)})")
    return stlink[0]


def trouver_programme():
    """Programme scan : à côté de ce fichier, ou compilé dans le dépôt par firmware/lidar_imu_test/compiler.sh."""
    for elf in (ICI / "firmware" / "test_scan.elf", ICI.parent / "firmware" / "lidar_imu_test" / "build" / "test_scan.elf"):
        if elf.exists():
            return elf
    sys.exit("Programme introuvable : dans Git Bash, depuis firmware/lidar_imu_test, lancer ./compiler.sh scan")


def charger(elf):
    """Charge le programme en RAM, comme charger.sh. Renvoie le serveur gdb, à fermer à la fin."""
    def dernier(motif):
        trouves = sorted(pathlib.Path("C:/ST").glob(motif))
        if not trouves:
            sys.exit(f"STM32CubeIDE introuvable dans C:/ST ({motif})")
        return trouves[-1]
    plugins = "STM32CubeIDE_*/STM32CubeIDE/plugins/com.st.stm32cube.ide.mcu.externaltools."
    gdb = dernier(plugins + "gnu-tools-for-stm32.*/tools/bin/arm-none-eabi-gdb.exe")
    serveur = dernier(plugins + "stlink-gdb-server.*/tools/bin/ST-LINK_gdbserver.exe")
    prog = "C:/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin"
    journal = open(ICI / "chargement.log", "w", encoding="utf8")
    srv = subprocess.Popen([str(serveur), "-p", "61234", "-d", "-m", "1", "-k", "-cp", prog], cwd=serveur.parent,
                           stdin=subprocess.DEVNULL, stdout=journal, stderr=subprocess.STDOUT)
    try:
        time.sleep(4)
        r = subprocess.run([str(gdb), "-batch", "-ex", "set confirm off", "-ex", "set remotetimeout 20",
                            "-ex", "target extended-remote localhost:61234", "-ex", "load", "-ex", "detach", elf.name],
                           cwd=elf.parent, stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace", timeout=90)
        texte = r.stdout + r.stderr
        journal.write("\n" + texte)
        if r.returncode or "Transfer rate" not in texte:
            sys.exit("Échec du chargement, voir chargement.log. Vérifier : câble ST-LINK, BOOT1 en 1-3, STM32CubeIDE fermé.")
    finally:
        srv.terminate()
        journal.close()


def enregistrer(lire_octets, fichier, guide, attente_max=60):
    """Écrit les lignes de la carte et les repères du guide, jusqu'à la fin du scan."""
    reste, vu, affiche, fin = b"", time.time(), 0.0, None
    with open(fichier, "w", encoding="utf8", newline="\n") as f:
        try:
            while True:
                octets = lire_octets()
                if octets is None:
                    break                                        # fin d'un fichier rejoué
                if octets:
                    vu = time.time()
                *lignes, reste = (reste + octets).split(b"\n")
                for brute in lignes:
                    ligne = brute.decode("utf8", "replace").rstrip("\r")
                    f.write(ligne + "\n")
                    for repere in guide.traiter(ligne):
                        f.write(repere + "\n")
                if guide.panne:
                    break
                if time.time() - affiche > 0.2:
                    affiche = time.time()
                    print("\r" + guide.ecran().ljust(118)[:118], end="", flush=True)
                if guide.etat == "fini":
                    fin = fin or time.time()
                    if time.time() - fin > 1.5:                  # laisse arriver la dernière image et l'IMU qui la suit
                        break
                if time.time() - vu > attente_max:
                    guide.panne = f"Plus rien sur le port série depuis {attente_max} s"
                    break
        except KeyboardInterrupt:
            print("\nArrêt demandé.")
            if guide.etat == "tour":
                f.write(f"T;fin;{guide.t}\n")
    print()


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("nom", nargs="?")
    a.add_argument("--tours", type=float, default=2)
    a.add_argument("--distance", type=float, default=25, help="lidar / axe du corps, en cm")
    a.add_argument("--port")
    a.add_argument("--deja-charge", action="store_true")
    a.add_argument("--sons", action="store_true")
    a.add_argument("--muet", action="store_true")
    a.add_argument("--rejouer", metavar="FICHIER", help="essai sans la carte, avec un enregistrement")
    a = a.parse_args()
    son = Son(a.muet)
    if a.sons:
        for nom in SONS:
            print(SONS[nom])
            son.jouer(nom)
            son.file.join()
            time.sleep(0.7)
        return
    if not a.nom:
        sys.exit(__doc__)
    mesures, nuage, page = ICI / f"mesures_{a.nom}.txt", ICI / f"nuage_{a.nom}", ICI / f"piece_{a.nom}.html"
    if mesures.exists():
        sys.exit(f"{mesures.name} existe déjà : choisir un autre nom.")
    guide = Guide(son, a.tours)

    if a.rejouer:
        source = open(a.rejouer, "rb")
        enregistrer(lambda: source.read(20000) or None, mesures, guide)
    else:
        import serial
        port = serial.Serial()
        port.port, port.baudrate, port.timeout = a.port or trouver_port(), 921600, 0.05
        try:
            port.open()
        except serial.SerialException as e:
            sys.exit(f"Port {port.port} occupé ou absent : fermer les terminaux série. ({e})")
        port.set_buffer_size(rx_size=1 << 20)                    # Windows
        port.reset_input_buffer()
        if a.deja_charge:
            print("Reposer l'appareil, puis appuyer sur USER1 pour recommencer un scan.")
        else:
            print("Chargement du programme. Ne pas toucher l'appareil.")
            son.jouer("demarrage")
            charger(trouver_programme())
        try:
            enregistrer(lambda: port.read(max(1, port.in_waiting)), mesures, guide)
        finally:
            port.close()

    if guide.panne:
        son.jouer("erreur")
        son.file.join()
        sys.exit(f"PROBLÈME : {guide.panne}\nEnregistrement gardé dans {mesures.name}. S'il contient assez d'images : py assembler_main.py")
    if guide.images < 8:
        sys.exit(f"Seulement {guide.images} image(s) pendant le tour : rien à assembler. Enregistrement gardé dans {mesures.name}")
    print(f"{guide.images} images, {guide.avancement():.1f} tour(s). L'appareil peut être reposé. Assemblage, une à deux minutes.")
    from assembler_main import assembler
    assembler(mesures, nuage, a.distance / 100)
    subprocess.run([sys.executable, str(ICI / "voir_piece.py"), str(nuage.with_suffix(".npz")), str(page)], check=True)
    son.jouer("resultat")
    son.file.join()
    if not a.rejouer:
        webbrowser.open(page.as_uri())


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf8", errors="replace")
    main()
