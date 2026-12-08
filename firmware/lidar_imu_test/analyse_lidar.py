"""Analyse un enregistrement serie : py analyse_lidar.py mesures_lidar_imu.txt image.png
Aucune bibliotheque a installer. Image : mediane des cartes a 400 kHz, clair = proche, fonce = loin."""
import statistics as st, struct, sys, zlib

W, H = 54, 42
txt = open(sys.argv[1], encoding="utf8", errors="replace").read()
txt = txt[max(txt.rfind("=== TEST"), 0):]              # ignore les restes du programme precedent
L, C, I = [], [], []
for ligne in txt.splitlines():
    p = ligne.split(";")
    try:
        if p[0] == "L" and len(p) == 13: L.append([int(x) for x in p[1:]])
        if p[0] == "C" and len(p) == 4 + W * H: C.append((int(p[1]), [int(x) for x in p[4:]]))
        if p[0] == "I" and len(p) == 8: I.append([int(x) for x in p[1:]])
    except ValueError:
        pass                                           # ligne coupee en fin d'enregistrement

print(f"Images : {len(L)}, numeros manquants : {sum(b[1] - a[1] != 1 for a, b in zip(L, L[1:]))}, "
      f"erreurs I2C : {sum(x[11] for x in L)}, erreurs capteur : {sum(x[3] != 0 for x in L)}")
for nom, g in (("100 kHz", [x for x in L if x[8] > 800]), ("400 kHz", [x for x in L if x[8] <= 800])):
    per = [x[9] for x in g if x[9] > 0]
    if per:
        print(f"Bus a {nom} : lecture {st.median(x[8] for x in g):.0f} ms, periode {st.median(per):.0f} ms, "
              f"soit {1000 / st.median(per):.2f} image/s, etalonnage {st.median(x[10] for x in g) / 1000:.1f} ms")
rapides = {x[1] for x in L if x[8] <= 800}
cartes = [c for n, c in C if n in rapides] or [c for _, c in C]
centre = [c[H // 2 * W + W // 2] for c in cartes]
print(f"Centre : {st.mean(centre):.0f} mm, ecart-type {st.pstdev(centre):.1f} mm, sur {len(cartes)} images")
zones = [[v for v in z if v > 0] for z in zip(*cartes)]
ecarts = [st.pstdev(z) for z in zones if len(z) > 1]
print(f"Ecart-type median d'une zone : {st.median(ecarts):.1f} mm, zones invalides par image : "
      f"{st.mean(c.count(0) for c in cartes):.1f} sur {W * H}")
if I:
    print(f"IMU : {len(I)} mesures, acceleration totale {st.mean((a*a + b*b + c*c) ** .5 for _, a, b, c, *_ in I):.0f} mg")

if len(sys.argv) > 2:
    med = [st.median(z) if z else 0 for z in zones]
    tri = sorted(v for v in med if v)
    lo, hi = tri[len(tri) // 100], tri[-1 - len(tri) // 100]
    clair, fonce, k = (222, 235, 247), (8, 48, 107), 14
    data = b""
    for y in range(H):
        rang = b""
        for v in med[y * W:(y + 1) * W]:
            t = min(max((v - lo) / max(hi - lo, 1), 0), 1)
            rang += bytes(round(a + (b - a) * t) for a, b in zip(clair, fonce)) * k if v else bytes((200, 60, 60)) * k
        data += (b"\0" + rang) * k
    bloc = lambda n, d: struct.pack(">I", len(d)) + n + d + struct.pack(">I", zlib.crc32(n + d))
    with open(sys.argv[2], "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + bloc(b"IHDR", struct.pack(">IIBBBBB", W * k, H * k, 8, 2, 0, 0, 0))
                + bloc(b"IDAT", zlib.compress(data, 9)) + bloc(b"IEND", b""))
    print(f"Image : clair = {lo:.0f} mm, fonce = {hi:.0f} mm, rouge = invalide")
