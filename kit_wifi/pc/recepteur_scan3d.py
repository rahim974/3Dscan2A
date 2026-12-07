#!/usr/bin/env python3
"""Récepteur PC des trames lidar simulées envoyées par le DK (démo Scanner 3D).

Usage :  python3 recepteur_scan3d.py [port] [--save dossier] [--secret CODE] [--dk IP] [--web] [--photos DOSSIER]
  - répond à la découverte du DK en UDP (port 5003), avec le code secret de
    wifi_secrets.h (SCAN3D_SECRET) : --secret CODE, ou variable d'environnement
    SCAN3D_SECRET. Le DK ne se connecte qu'à un PC qui connaît ce code ;
  - --secrets FICHIER : prend le code dans un wifi_secrets.h ;
  - --photos DOSSIER : où ranger les photos de la caméra (défaut ~/scan3d_photos, PNG) ;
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
    def __init__(self, c):
        self.c, self.buf = c, bytearray()

    def lire(self, n):
        while len(self.buf) < n:
            d = self.c.recv(65536)
            if not d:
                raise ConnectionError("connexion fermée par le DK")
            self.buf += d
        out = bytes(self.buf[:n]); del self.buf[:n]
        return out

    def resync(self):
        """Jette les octets jusqu'au prochain "S3DF" ou "S3DP". Retourne (jetés, dont nuls)."""
        jetes = nuls = 0
        while True:
            i = min((k for k in (self.buf.find(b"S3DF"), self.buf.find(b"S3DP")) if k >= 0), default=-1)
            if i >= 0:
                nuls += self.buf[:i].count(0); jetes += i; del self.buf[:i]
                return jetes, nuls
            k = max(0, len(self.buf) - 3)
            nuls += self.buf[:k].count(0); jetes += k; del self.buf[:k]
            d = self.c.recv(65536)
            if not d:
                raise ConnectionError("connexion fermée par le DK")
            self.buf += d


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


while True:
    c, addr = srv.accept()
    print(f"DK connecté depuis {addr[0]}")
    connecte.set()
    if web:
        web.maj(connecte=True, dk=addr[0], debut=time.time(), connexions=web.etat["connexions"] + 1)
    c.settimeout(5.0)   # plus rien depuis 5 s : connexion morte, on attend la suivante
    f = Flux(c)
    t0 = t_ref = time.time(); n = n_ref = 0; octets = oct_ref = 0
    perdues = 0; dernier = None; t_save = 0; resyncs = 0; parasites = 0
    try:
        while True:
            magic, idx, t_ms, w, h, size = HDR.unpack(f.lire(HDR.size))
            if magic == b"S3DP" and 4 < size <= 4_000_000 and size == w * h * 2 + 4:
                corps = f.lire(size); octets += HDR.size + size
                threading.Thread(target=enregistrer_photo, args=(w, h, corps, idx), daemon=True).start()
                continue
            if magic != b"S3DF" or size != w * h * 4:
                f.buf[0:0] = struct.pack("<4sIIHHI", magic, idx, t_ms, w, h, size)
                jetes, nuls = f.resync()
                resyncs += 1; parasites += jetes
                if web:
                    web.maj(abimees=web.etat["abimees"] + 1)
                print(f"  ! flux désaligné après la trame {dernier} : {jetes} octets jetés "
                      f"(dont {nuls} nuls) avant le prochain en-tête")
                continue
            payload = f.lire(size)
            if dernier is not None and idx != dernier + 1:
                perdues += idx - dernier - 1
            dernier = idx; n += 1; octets += HDR.size + size
            if web:
                web.nouvelle_trame(idx, w, h, payload)
            now = time.time()
            if now - t_ref >= 1.0:
                dt = now - t_ref
                centre = struct.unpack_from("<H", payload, ((h // 2) * w + w // 2) * 4)[0]
                print(f"[{now - t0:6.1f} s] trame {idx:6d} | {(n - n_ref) / dt:5.1f} trames/s | "
                      f"{(octets - oct_ref) * 8 / dt / 1e6:5.2f} Mbit/s | perdues {perdues} | "
                      f"resync {resyncs} | {w}x{h} | centre {centre} mm")
                if web:
                    web.maj(tps=(n - n_ref) / dt, mbps=(octets - oct_ref) * 8 / dt / 1e6, trame=idx,
                            recues=web.etat["recues"] + n - n_ref, centre=centre)
                t_ref, n_ref, oct_ref = now, n, octets
            if save_dir and now - t_save >= 5.0:
                save_csv(w, h, payload, save_dir / "derniere_trame.csv"); t_save = now
    except (ConnectionError, OSError) as e:
        dt = time.time() - t0
        print(f"Fin : {e}. {n} trames, {octets / 1e6:.2f} Mo en {dt:.1f} s "
              f"({octets * 8 / max(dt, 1e-3) / 1e6:.2f} Mbit/s moyen), perdues {perdues}, "
              f"resynchronisations {resyncs} ({parasites} octets jetés).")
        c.close()
        connecte.clear()
        if web:
            web.maj(connecte=False)
