#!/usr/bin/env python3
"""Essais de débit Wi-Fi du DK, enchaînés automatiquement (version_debit_wifi flashée).

Prérequis : récepteur lancé avec --web (http://127.0.0.1:8080), DK connecté au PC en Wi-Fi
et branché en USB (console). Usage :
    python3 essais_wifi.py            essais sans risque
    python3 essais_wifi.py --blocs    ajoute l'essai des blocs de 2920 o (risque de bloquer le module)
Résultats affichés à la fin et enregistrés dans ~/scan3d_build/version_debit_wifi/resultats_*.txt
"""
import glob, json, os, socket, sys, threading, time, urllib.request

PORT = 5001
ETAT = "http://127.0.0.1:8080/etat"
comptes = {"TCP": 0, "UDP": 0, "UDP_perdus": 0, "TCP_connexions": 0}
journal_console = []


def etat():
    return json.load(urllib.request.urlopen(ETAT, timeout=3))


def puits():
    """Puits TCP et UDP pour l'iperf du DK (même rôle que debit_pc.py)."""
    def tcp():
        s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind(("", PORT)); s.listen(4)
        while True:
            k, _ = s.accept(); comptes["TCP_connexions"] += 1
            while True:
                d = k.recv(65536)
                if not d:
                    break
                comptes["TCP"] += len(d)
            k.close()

    def udp():
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1 << 22); s.bind(("", PORT))
        attendu = None
        while True:
            d, _ = s.recvfrom(65536); comptes["UDP"] += len(d)
            if len(d) >= 4:
                n = int.from_bytes(d[:4], "big", signed=True)
                if n >= 0:
                    if attendu is not None and n > attendu:
                        comptes["UDP_perdus"] += n - attendu
                    attendu = n + 1
    threading.Thread(target=tcp, daemon=True).start()
    threading.Thread(target=udp, daemon=True).start()


def ouvrir_console():
    import fcntl, struct, termios
    p = glob.glob("/dev/cu.usbmodem*")
    if not p:
        sys.exit("DK non branché en USB (console introuvable)")
    fd = os.open(p[0], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    a = termios.tcgetattr(fd); a[0] = a[1] = a[3] = 0
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    termios.tcsetattr(fd, termios.TCSANOW, a)
    fcntl.ioctl(fd, 0x80085402, struct.pack("Q", 921600))
    return fd


def cmd(fd, texte, attente=1.0):
    print(f"  > {texte}", flush=True)
    for o in b"\r\n" + texte.encode() + b"\r\n":
        os.write(fd, bytes((o,))); time.sleep(0.01)
    time.sleep(attente)


def iperf(fd, mac, udp=False, duree=10):
    cle = "UDP" if udp else "TCP"
    comptes[cle] = 0; comptes["UDP_perdus"] = 0
    cmd(fd, f"iperf -c {mac} {'-u -b 20 ' if udp else ''}-t {duree} -i 1", 0.5)
    t0 = time.time(); debut = None; dernier = 0; vu = t0
    while time.time() - t0 < duree + 8:
        time.sleep(0.2)
        n = comptes[cle]
        if n != dernier:
            debut = debut or time.time(); vu = time.time(); dernier = n
        elif debut and time.time() - vu > 2:
            break
    try:                                  # lignes de la console du DK (vues par le récepteur)
        journal_console.append(f"--- iperf {cle} ---")
        journal_console.extend(l for l in etat()["lignes"][-60:] if "Camera:" not in l and "envoyees" not in l)
    except Exception:
        pass
    if not debut:
        return 0.0, 0
    return dernier * 8 / max(vu - debut, 1e-3) / 1e6, comptes["UDP_perdus"]


def demo(duree=15):
    """Débit de la démo (lidar + flux) relevé par le récepteur, moyenne sur `duree` s."""
    v = []
    for _ in range(duree):
        time.sleep(1)
        e = etat()
        if e["connecte"]:
            v.append((e["tps"], e["mbps"]))
    if not v:
        return 0.0, 0.0
    return sum(a for a, _ in v) / len(v), sum(b for _, b in v) / len(v)


def main():
    e = etat()
    if not e["connecte"]:
        sys.exit("Le DK n'est pas connecté au récepteur (attendre « connecté » sur la page)")
    dk = e["dk"]
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.connect((dk, 9)); mac = u.getsockname()[0]; u.close()
    print(f"DK {dk}, Mac {mac}")
    puits(); fd = ouvrir_console(); r = []

    if "--tcp" in sys.argv:              # essai court : un seul iperf TCP, pour comprendre l'échec
        cmd(fd, "s3d_pause 1", 3)
        d, _ = iperf(fd, mac)
        r.append(("iperf TCP seul", f"{d:.2f} Mbit/s, {comptes['TCP_connexions']} connexion(s) TCP reçue(s)"))
        cmd(fd, "s3d_pause 0", 3)
        return fin(r)
    print("1. Démo complète (lidar + flux couleur)")
    cmd(fd, "s3d_flux 100", 3); t, m = demo(); r.append(("Démo lidar + flux couleur", f"{m:.2f} Mbit/s, {t:.1f} trames/s"))
    print("2. Démo lidar seul")
    cmd(fd, "s3d_flux 0", 3); t, m = demo(); r.append(("Démo lidar seul", f"{m:.2f} Mbit/s, {t:.1f} trames/s"))
    print("3. iperf, envoi en pause (lidar et caméra actifs)")
    cmd(fd, "s3d_flux 100"); cmd(fd, "s3d_pause 1", 3)
    d, _ = iperf(fd, mac); r.append(("iperf TCP, SPI 40 MHz", f"{d:.2f} Mbit/s"))
    d, p = iperf(fd, mac, udp=True); r.append(("iperf UDP 20 demandés, SPI 40 MHz", f"{d:.2f} Mbit/s, {p} datagrammes perdus"))
    cmd(fd, "s3d_flux 0")
    d, _ = iperf(fd, mac); r.append(("iperf TCP, flux couleur coupé", f"{d:.2f} Mbit/s"))
    cmd(fd, "s3d_flux 100")
    print("4. SPI à 20 MHz")
    cmd(fd, "s3d_spi 4")
    d, _ = iperf(fd, mac); r.append(("iperf TCP, SPI 20 MHz", f"{d:.2f} Mbit/s"))
    d, p = iperf(fd, mac, udp=True); r.append(("iperf UDP, SPI 20 MHz", f"{d:.2f} Mbit/s, {p} perdus"))
    cmd(fd, "s3d_spi 2")
    cmd(fd, "s3d_pause 0", 5)
    if "--blocs" in sys.argv:
        print("5. Blocs de 2920 octets (démo)")
        cmd(fd, "s3d_bloc 2920", 3); t, m = demo(); r.append(("Démo, blocs 2920 o", f"{m:.2f} Mbit/s, {t:.1f} trames/s, abîmées {etat()['abimees']}"))
        cmd(fd, "s3d_bloc 1520", 3)

    return fin(r)


def fin(r):
    lignes = ["Essais Wi-Fi " + time.strftime("%Y-%m-%d %H:%M"), ""] + [f"{a:38s} {b}" for a, b in r]
    lignes += ["", f"Connexions TCP reçues par le puits : {comptes['TCP_connexions']}", "", "Console du DK :"] + journal_console
    print("\n".join(lignes))
    f = os.path.expanduser(time.strftime("~/scan3d_build/version_debit_wifi/resultats_%Y%m%d_%H%M.txt"))
    open(f, "w").write("\n".join(lignes) + "\n")
    print(f"\nEnregistré : {f}")


if __name__ == "__main__":
    main()
