#!/usr/bin/env python3
"""Récepteur PC des trames lidar simulées envoyées par le DK (démo Scanner 3D).

Usage :  python3 recepteur_scan3d.py [port] [--save dossier] [--secret CODE] [--dk IP] [--web] [--photos DOSSIER]
  - répond à la découverte du DK en UDP (port 5003), avec le code secret de
    wifi_secrets.h (SCAN3D_SECRET) : --secret CODE, ou variable d'environnement
    SCAN3D_SECRET. Le DK ne se connecte qu'à un PC qui connaît ce code ;
  - --secrets FICHIER : prend le code dans un wifi_secrets.h ;
  - --photos DOSSIER : où ranger les photos de la caméra (défaut ~/scan3d_photos, JPEG ou PNG) ;
  - --web : interface en direct sur http://127.0.0.1:8080 (voir interface_scan3d.py) ;
  - écoute en TCP (port 5002 par défaut) ;
  - vérifie chaque trame (en-tête "S3DF", taille, numéros consécutifs) ;
  - affiche chaque seconde : trames/s, débit, trames perdues, distance au centre ;
  - --save : enregistre la dernière trame reçue en CSV (distance en mm) toutes les 5 s.
Aucune dépendance (Python 3 standard).

Format : en-tête 20 octets <4s I I H H I> = magic, numéro, temps_ms, largeur, hauteur,
taille ; puis largeur*hauteur zones de <H B B> = distance_mm, confiance, statut.
"""
import socket, struct, sys, time, pathlib, os, hmac, hashlib, threading, re, subprocess, ipaddress, zlib, signal, select

# --- Surveillance : le récepteur tourne dans un processus enfant, remplacé par un neuf après
# une veille du Mac, ou après REPRISE_S secondes sans DK. Constaté deux fois : après une veille,
# l'ancien processus envoyait encore ses balises mais la recherche n'aboutissait plus, alors
# qu'un processus neuf aboutissait tout de suite (refaire la socket ne suffisait pas).
REPRISE_S = float(os.environ.get("SCAN3D_REPRISE_S", "120"))
if os.environ.get("SCAN3D_ENFANT") != "1":
    while True:
        enfant = subprocess.Popen([sys.executable, "-u", *sys.argv], env={**os.environ, "SCAN3D_ENFANT": "1"})
        def _fin(sig, cadre):
            enfant.terminate()
            sys.exit(0)
        signal.signal(signal.SIGTERM, _fin)
        try:
            code = enfant.wait()
        except KeyboardInterrupt:
            enfant.wait()
            sys.exit(0)
        if code != 75:              # 75 : demande de relance ; sinon c'est une vraie fin
            sys.exit(code)
        time.sleep(0.5)

sys.stdout.reconfigure(line_buffering=True, encoding="utf-8", errors="replace")   # console Windows
HDR = struct.Struct("<4sIIHHI")
port = 5002
save_dir = None
args = sys.argv[1:]
secret = os.environ.get("SCAN3D_SECRET")
# Par défaut : le code de démo du dépôt (firmware/wifi_secrets_demo.h), le même que dans
# le firmware prêt à flasher (firmware_pret/). --secret ou --secrets pour un autre code.
DEMO = pathlib.Path(__file__).resolve().parent.parent / "firmware" / "wifi_secrets_demo.h"
if not secret and "--secret" not in args and "--secrets" not in args:
    if DEMO.exists():
        args += ["--secrets", str(DEMO)]
    else:   # dossier pc/ copié seul : même code de démo, public
        secret = "scan3d-code-yigkap"
if "--secret" in args:
    i = args.index("--secret"); secret = args[i + 1]; del args[i:i + 2]
if "--secrets" in args:
    i = args.index("--secrets")
    _m = re.search(r'^#define\s+SCAN3D_SECRET\s+"([^"]+)"', pathlib.Path(args[i + 1]).expanduser().read_text(), re.M)
    if not _m:
        sys.exit(f"SCAN3D_SECRET introuvable dans {args[i + 1]}")
    secret = _m[1]; del args[i:i + 2]
photos = pathlib.Path("~/scan3d_photos").expanduser()
if "--photos" in args:
    i = args.index("--photos"); photos = pathlib.Path(args[i + 1]).expanduser(); del args[i:i + 2]
web = None
if "--web" in args:
    args.remove("--web")
    import interface_scan3d as web
# Adresse du kit sur son propre réseau Scan3D-DK (point d'accès) : la balise lui est toujours
# envoyée en direct, ce qui suffit sous Windows (pas d'ifconfig). --dk IP pour une autre adresse.
dk_ip = "10.19.96.1"
if "--dk" in args:
    i = args.index("--dk"); dk_ip = args[i + 1]; del args[i:i + 2]
if "--save" in args:
    i =args.index("--save"); save_dir = pathlib.Path(args[i + 1]); del args[i:i + 2]
    save_dir.mkdir(parents=True, exist_ok=True)
if args:
    port = int(args[0])


def _inutilise(c, n):
    b = bytearray()
    while len(b) < n:
        d = c.recv(n - len(b))
        if not d:
            raise ConnectionError("connexion fermée par le DK")
        b += d
    return bytes(b)


def save_csv(w, h, payload, path):
    with open(path, "w") as f:
        for y in range(h):
            row = [struct.unpack_from("<H", payload, (y * w + x) * 4)[0] for x in range(w)]
            f.write(",".join(map(str, row)) + "\n")


# ------------------------- Découverte du PC par le DK -------------------------
# Voir firmware/s3d_decouverte.h. Port UDP 5003 :
#   PC -> DK "S3DB"+port (balise : diffusion, et en direct à chaque adresse d'un petit
#   sous-réseau privé) ; DK -> PC "S3DQ"+nonce[16] ;
#   PC -> DK "S3DA"+port+HMAC-SHA256(secret, "S3DA"+nonce+port)[:16].
PORT_DECOUVERTE = int(os.environ.get("SCAN3D_PORT_DECOUVERTE", "5003"))


def preuve(secret_txt, nonce, port_tcp):
    data = b"S3DA" + nonce + struct.pack("<H", port_tcp)
    return hmac.new(secret_txt.encode(), data, hashlib.sha256).digest()[:16]


connecte = threading.Event()   # posé pendant le flux TCP : plus de balises à envoyer


def voisins():
    """Adresses à qui envoyer la balise : diffusion des sous-réseaux actifs, puis, s'ils sont
    petits (/24 ou moins : partage de téléphone), chaque adresse en direct, car la diffusion
    n'est pas toujours relayée jusqu'au DK. Relu à chaque tour : l'IP du PC peut changer.
    Vide si ifconfig n'est pas disponible."""
    try:
        sortie = subprocess.run(["ifconfig"], capture_output=True, text=True, timeout=2).stdout
    except (OSError, subprocess.SubprocessError):
        return []
    cibles = []
    for ip, masque, diff in re.findall(r"inet (\S+) netmask 0x([0-9a-f]{8}) broadcast (\S+)", sortie):
        net = ipaddress.ip_network(f"{ip}/{bin(int(masque, 16)).count('1')}", strict=False)
        cibles.append(diff)
        if net.prefixlen >= 24 and net.is_private:
            cibles += [str(h) for h in net.hosts() if str(h) != ip]
    return cibles


def decouverte(secret_txt, port_tcp, cible_balise="<broadcast>"):
    def ouvrir():
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        u.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        while True:                 # port pris (autre récepteur, test en cours) : réessayer
            try:
                u.bind(("0.0.0.0", PORT_DECOUVERTE))
                break
            except OSError as e:
                print(f"Découverte : port UDP {PORT_DECOUVERTE} occupé ({e.strerror}), nouvel essai dans 3 s")
                time.sleep(3)
        u.settimeout(1.0)
        return u
    def ouvrir_libre():
        # Second socket, sur un port quelconque : le 02/12, les questions du DK vers le port 5003
        # n'arrivaient plus au récepteur, alors que la même balise envoyée depuis un port
        # quelconque reconnectait le DK tout de suite (cause non trouvée). On appelle des deux.
        v = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        v.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        v.bind(("0.0.0.0", 0))
        return v
    u, v = ouvrir(), ouvrir_libre()
    ouverte = time.monotonic()
    balise = b"S3DB" + struct.pack("<H", port_tcp)
    deja = set()
    prochaine = 0.0
    while True:
        # Sockets refaites toutes les 15 s tant que le DK n'est pas connecté.
        if not connecte.is_set() and time.monotonic() - ouverte >= 15.0:
            u.close(); v.close()
            u, v = ouvrir(), ouvrir_libre()
            ouverte = time.monotonic()
        # Pas pendant le flux (le module Wi-Fi est fragile), et au plus une fois toutes les
        # 2 s : un message reçu ne doit pas relancer un balayage.
        if not connecte.is_set() and time.monotonic() >= prochaine:
            # Balise envoyée seulement depuis le port quelconque (v), en direct à chaque adresse :
            # c'est ce qui a marché à chaque essai le 02/12, alors que la question du DK vers le
            # port 5003 se perdait (cause non trouvée). u (port 5003) reste à l'écoute.
            for cible in [*voisins(), *([dk_ip] if dk_ip else [])]:
                try:
                    v.sendto(balise, (cible, PORT_DECOUVERTE))
                except OSError:
                    pass   # pas de réseau, ou adresse sans machine : on continue
            prochaine = time.monotonic() + 2.0
        try:
            prets = select.select([u, v], [], [], 1.0)[0]
        except (OSError, ValueError):
            continue
        for s in prets:
            try:
                msg, src = s.recvfrom(64)
            except OSError:
                continue
            if len(msg) == 20 and msg[:4] == b"S3DQ":
                try:
                    s.sendto(b"S3DA" + struct.pack("<H", port_tcp) + preuve(secret_txt, msg[4:], port_tcp), src)
                except OSError as e:
                    print(f"Découverte : réponse à {src[0]} impossible ({e})")
                    continue
                if src[0] not in deja:
                    print(f"Découverte : DK {src[0]} trouvé, réponse envoyée (TCP {port_tcp})")
                    deja.add(src[0])

DEJA = ("Un récepteur tourne déjà sur ce Mac (port occupé). Ouvrir http://127.0.0.1:8080, ou l'arrêter avec :\n"
        "    pkill -f recepteur_scan3d.py\npuis relancer cette commande.")


def ecouter():
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", port))
    s.listen(1)
    return s


try:
    srv = ecouter()                 # d'abord : si un autre récepteur tourne, ne rien démarrer
    if web:
        web.demarrer()
except OSError as e:
    if e.errno not in (48, 98, 10048):   # EADDRINUSE macOS / Linux / Windows
        raise
    sys.exit(DEJA)
def surveiller():
    parent = os.getppid()
    ecart, libre = time.time() - time.monotonic(), time.monotonic()
    while True:
        time.sleep(2)
        if os.getppid() != parent:
            os._exit(0)             # le surveillant a disparu
        nouveau = time.time() - time.monotonic()      # monotonic s'arrête pendant la veille
        veille, ecart = nouveau - ecart > 10, nouveau
        if connecte.is_set():
            libre = time.monotonic()
        if veille or time.monotonic() - libre > REPRISE_S:
            print("Relance du récepteur (" + ("sortie de veille du Mac" if veille else f"aucun DK depuis {REPRISE_S:.0f} s") + ")")
            os._exit(75)


threading.Thread(target=surveiller, daemon=True).start()
if secret:
    threading.Thread(target=decouverte, args=(secret, port), daemon=True).start()
    print(f"Découverte active sur le port UDP {PORT_DECOUVERTE}")
else:
    print("Attention : pas de code secret (--secret ou SCAN3D_SECRET). Le DK ne trouvera ce PC "
          "que s'il a été compilé avec SCAN3D_PC_IP (IP fixe).")

print(f"En attente du DK sur le port TCP {port}... (Ctrl+C pour arrêter)")

class Flux:
    """Lecture tamponnée du socket, avec resynchronisation sur l'en-tête "S3DF"."""
    def __init__(self, c, vivant=None):
        self.c, self.buf, self.vivant = c, bytearray(), vivant

    def _recv(self):
        """Lit le socket ; un délai dépassé n'est fatal que si l'UDP s'est tu lui aussi
        (sous forte charge UDP, les petits paquets TCP du DK peuvent tarder plusieurs secondes)."""
        while True:
            try:
                return self.c.recv(65536)
            except socket.timeout:
                if self.vivant is None or not self.vivant():
                    raise

    def lire(self, n):
        while len(self.buf) < n:
            d = self._recv()
            if not d:
                raise ConnectionError("connexion fermée par le DK")
            self.buf += d
        out = bytes(self.buf[:n]); del self.buf[:n]
        return out

    def resync(self):
        """Jette les octets jusqu'au prochain "S3DF", "S3DP" ou "S3DJ". Retourne (jetés, dont nuls)."""
        jetes = nuls = 0
        while True:
            i = min((k for k in (self.buf.find(m) for m in (b"S3DF", b"S3DP", b"S3DJ", b"S3DC")) if k >= 0), default=-1)
            if i >= 0:
                nuls += self.buf[:i].count(0); jetes += i; del self.buf[:i]
                return jetes, nuls
            k = max(0, len(self.buf) - 3)
            nuls += self.buf[:k].count(0); jetes += k; del self.buf[:k]
            d = self._recv()
            if not d:
                raise ConnectionError("connexion fermée par le DK")
            self.buf += d


def enregistrer_jpeg(jpeg, crc, num, w, h, duree, t_ms):
    """Photo JPEG reçue par morceaux "S3DJ" : vérifie le CRC et range le .jpg."""
    if zlib.crc32(jpeg) != crc or jpeg[:2] != b"\xff\xd8":
        print(f"Photo {num} abîmée en route (CRC faux) : non enregistrée, reprenez-la")
        return
    photos.mkdir(parents=True, exist_ok=True)
    f = photos / time.strftime(f"photo_%Y%m%d_%H%M%S_{num}.jpg")
    f.write_bytes(jpeg)
    print(f"Photo {num} reçue (JPEG {w}x{h}, {len(jpeg) // 1024} Ko en {duree:.2f} s) : {f}")
    if web:
        web.nouvelle_photo(bytes(jpeg), t_ms, f)


def enregistrer_photo(w, h, corps, num):
    """Vérifie le CRC, convertit RGB565 en PNG et range le fichier."""
    data, crc = corps[:-4], struct.unpack("<I", corps[-4:])[0]
    if zlib.crc32(data) != crc:
        print(f"Photo {num} abîmée en route (CRC faux) : non enregistrée, reprenez-la")
        return
    v = struct.unpack(f"<{w * h}H", data)
    r5 = [(i * 255 + 15) // 31 for i in range(32)]; g6 = [(i * 255 + 31) // 63 for i in range(64)]
    px = bytearray()
    for y in range(h):
        px.append(0)
        for p in v[y * w:(y + 1) * w]:
            px += bytes((r5[p >> 11], g6[(p >> 5) & 63], r5[p & 31]))
    def bloc(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    png = (b"\x89PNG\r\n\x1a\n" + bloc(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
           bloc(b"IDAT", zlib.compress(bytes(px), 6)) + bloc(b"IEND", b""))
    photos.mkdir(parents=True, exist_ok=True)
    f = photos / time.strftime(f"photo_%Y%m%d_%H%M%S_{num}.png")
    f.write_bytes(png)
    print(f"Photo {num} reçue ({w}x{h}) : {f}")
    if web:
        web.nouvelle_photo(png)


class Stats:
    """Compteurs d'une connexion, partagés entre le flux TCP et le flux UDP (thread à part)."""
    def __init__(self):
        self.verrou = threading.Lock()
        self.t0 = self.t_ref = time.time(); self.n = self.n_ref = 0; self.octets = self.oct_ref = 0
        self.perdues = 0; self.dernier = None; self.t_save = 0; self.resyncs = 0; self.parasites = 0
        self.n_couleur = self.n_couleur_ref = 0
        self.udp_dgram = self.udp_incompletes = 0; self.udp_ref = 0
        self.t_udp = 0.0                                 # dernier datagramme reçu

    def trame(self, idx, t_ms, w, h, payload, taille_msg):
        with self.verrou:
            if self.dernier is not None and idx > self.dernier + 1:
                self.perdues += idx - self.dernier - 1
            if self.dernier is not None and idx <= self.dernier and self.dernier - idx < 1000:
                return                                   # datagramme en retard : déjà dépassé
            self.dernier = idx; self.n += 1; self.octets += taille_msg
            if web:
                web.nouvelle_trame(idx, w, h, payload, t_ms)
            now = time.time()
            if now - self.t_ref >= 1.0:
                dt = now - self.t_ref
                centre = struct.unpack_from("<H", payload, ((h // 2) * w + w // 2) * 4)[0]
                udp = (f" | UDP pertes {self.udp_incompletes} msg incomplets" if self.udp_dgram else "")
                print(f"[{now - self.t0:6.1f} s] trame {idx:6d} | {(self.n - self.n_ref) / dt:5.1f} trames/s | "
                      f"{(self.octets - self.oct_ref) * 8 / dt / 1e6:5.2f} Mbit/s | perdues {self.perdues} | "
                      f"resync {self.resyncs} | {w}x{h} | centre {centre} mm"
                      + (f" | couleur {(self.n_couleur - self.n_couleur_ref) / dt:4.1f} im/s" if self.n_couleur else "")
                      + udp)
                if web:
                    web.maj(tps=(self.n - self.n_ref) / dt, mbps=(self.octets - self.oct_ref) * 8 / dt / 1e6,
                            trame=idx, recues=web.etat["recues"] + self.n - self.n_ref, centre=centre,
                            perdues=self.perdues, udp_incompletes=self.udp_incompletes,
                            ips=(self.n_couleur - self.n_couleur_ref) / dt)
                self.t_ref, self.n_ref, self.oct_ref, self.n_couleur_ref = now, self.n, self.octets, self.n_couleur
            if save_dir and now - self.t_save >= 5.0:
                save_csv(w, h, payload, save_dir / "derniere_trame.csv"); self.t_save = now

    def couleur(self, idx, t_ms, w, h, jpeg, taille_msg):
        with self.verrou:
            self.n_couleur += 1; self.octets += taille_msg
        if web:
            web.nouvelle_couleur(idx, t_ms, w, h, bytes(jpeg))


stats = Stats()
PORT_UDP = 5004


def ecoute_udp():
    """Trames lidar ("F") et flux couleur ("C") en datagrammes "S3DU" de 1470 o au plus :
    en-tête <4s c B B B I I H H I> = magic, type, morceau, nb morceaux, réservé, numéro,
    temps_ms, largeur, hauteur, taille totale. Les messages incomplets sont jetés."""
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 22)
    try:
        u.bind(("", PORT_UDP))
    except OSError as e:
        print(f"UDP {PORT_UDP} indisponible ({e}) : seulement le TCP")
        return
    UH = struct.Struct("<4scBBBIIHHI")
    en_cours = {}                                        # (type, numéro) -> [morceaux, nb, taille, t, w, h]
    while True:
        d, _ = u.recvfrom(65536)
        if len(d) < UH.size or d[:4] != b"S3DU":
            continue
        _, typ, k, nb, _, num, t_ms, w, h, total = UH.unpack_from(d)
        stats.udp_dgram += 1; stats.t_udp = time.time()
        cle = (typ, num)
        e = en_cours.get(cle)
        if e is None:
            # un message plus récent du même type commence : les anciens incomplets sont perdus
            for c in [c for c in en_cours if c[0] == typ and c[1] != num]:
                del en_cours[c]; stats.udp_incompletes += 1
            e = en_cours[cle] = [{}, nb, total, t_ms, w, h]
        e[0][k] = d[UH.size:]
        if len(e[0]) == nb:
            del en_cours[cle]
            msg = b"".join(e[0][i] for i in range(nb))
            if len(msg) != total:
                stats.udp_incompletes += 1
                continue
            if typ == b"F" and total >= 20 and msg[:4] == b"S3DF":
                _, idx, tt, ww, hh, size = HDR.unpack_from(msg)
                if size == ww * hh * 4 and len(msg) >= 20 + size:
                    stats.trame(idx, tt, ww, hh, msg[20:20 + size], total + 24 * nb)
            elif typ == b"C" and msg[:2] == b"\xff\xd8":
                stats.couleur(num, t_ms, w, h, msg, total + 24 * nb)


threading.Thread(target=ecoute_udp, daemon=True).start()
print(f"Écoute UDP sur le port {PORT_UDP} (trames et flux couleur)")

while True:
    c, addr = srv.accept()
    print(f"DK connecté depuis {addr[0]}")
    connecte.set()
    if web:
        web.maj(connecte=True, dk=addr[0], debut=time.time(), connexions=web.etat["connexions"] + 1)
    c.settimeout(5.0)   # plus rien depuis 5 s : connexion morte (en UDP, le DK envoie "S3DK" chaque seconde)
    st = stats = Stats()
    f = Flux(c, vivant=lambda: time.time() - stats.t_udp < 5.0)
    jpeg_en_cours = {}   # numéro -> [tampon, octets reçus, début]
    couleur_en_cours = {}   # flux couleur par TCP : numéro -> [tampon, octets reçus]
    try:
        while True:
            magic, idx, t_ms, w, h, size = HDR.unpack(f.lire(HDR.size))
            if magic == b"S3DK" and size == 0:           # signe de vie du TCP (trames en UDP)
                continue
            if magic == b"S3DP" and 4 < size <= 4_000_000 and size == w * h * 2 + 4:
                corps = f.lire(size); st.octets += HDR.size + size
                threading.Thread(target=enregistrer_photo, args=(w, h, corps, idx), daemon=True).start()
                continue
            if magic == b"S3DC" and 12 < size <= 65536:
                corps = f.lire(size)
                pos, total, crc = struct.unpack_from("<III", corps)
                data = corps[12:]
                if not 0 < total <= 1_000_000 or pos + len(data) > total:
                    continue
                if pos == 0 or idx not in couleur_en_cours:
                    couleur_en_cours = {idx: [bytearray(total), 0]}
                e = couleur_en_cours[idx]
                e[0][pos:pos + len(data)] = data; e[1] += len(data)
                if e[1] >= total:
                    del couleur_en_cours[idx]
                    if zlib.crc32(e[0]) == crc and e[0][:2] == b"\xff\xd8":
                        st.couleur(idx, t_ms, w, h, e[0], 0)
                st.octets += HDR.size + size
                continue
            if magic == b"S3DJ" and 12 < size <= 65536:
                corps = f.lire(size); st.octets += HDR.size + size
                pos, total, crc = struct.unpack_from("<III", corps)
                data = corps[12:]
                if not 0 < total <= 4_000_000 or pos + len(data) > total:
                    continue
                if pos == 0 or idx not in jpeg_en_cours:
                    jpeg_en_cours = {idx: [bytearray(total), 0, time.time()]}   # une seule photo à la fois
                e = jpeg_en_cours[idx]
                e[0][pos:pos + len(data)] = data; e[1] += len(data)
                if e[1] >= total:
                    del jpeg_en_cours[idx]
                    threading.Thread(target=enregistrer_jpeg, args=(e[0], crc, idx, w, h, time.time() - e[2], t_ms),
                                     daemon=True).start()
                continue
            if magic != b"S3DF" or size != w * h * 4:
                f.buf[0:0] = struct.pack("<4sIIHHI", magic, idx, t_ms, w, h, size)
                jetes, nuls = f.resync()
                st.resyncs += 1; st.parasites += jetes
                if web:
                    web.maj(abimees=web.etat["abimees"] + 1)
                print(f"  ! flux désaligné après la trame {st.dernier} : {jetes} octets jetés "
                      f"(dont {nuls} nuls) avant le prochain en-tête")
                continue
            payload = f.lire(size)
            st.trame(idx, t_ms, w, h, payload, HDR.size + size)
    except (ConnectionError, OSError) as e:
        dt = time.time() - st.t0
        print(f"Fin : {e}. {st.n} trames, {st.octets / 1e6:.2f} Mo en {dt:.1f} s "
              f"({st.octets * 8 / max(dt, 1e-3) / 1e6:.2f} Mbit/s moyen), perdues {st.perdues}, "
              f"resynchronisations {st.resyncs} ({st.parasites} octets jetés)"
              + (f", UDP {st.udp_dgram} datagrammes, {st.udp_incompletes} messages incomplets." if st.udp_dgram else "."))
        c.close()
        connecte.clear()
        if web:
            web.maj(connecte=False)
