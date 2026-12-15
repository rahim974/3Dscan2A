"""Interface web locale du récepteur : python3 recepteur_scan3d.py --web  (http://127.0.0.1:8080)

Servie seulement sur cette machine (127.0.0.1). Aucune dépendance. Montre en direct la carte
de profondeur reçue, le débit, le journal du récepteur et, si le DK est branché en USB,
sa console (lecture seule).
"""
import collections, glob, http.server, json, os, select, struct, sys, threading, time
try:                                   # console ST-LINK : Mac seulement (absente sous Windows)
    import fcntl, termios
except ImportError:
    fcntl = termios = None

verrou = threading.Lock()
etat = {"connecte": False, "dk": "-", "debut": 0.0, "tps": 0.0, "mbps": 0.0, "trame": 0, "recues": 0,
        "abimees": 0, "connexions": 0, "centre": 0, "console": "non branchée",
        "perdues": 0, "udp_incompletes": 0, "ips": 0.0}
historique = collections.deque(maxlen=120)            # trames/s, une valeur par seconde
journal = collections.deque(maxlen=300)
console = collections.deque(maxlen=400)
photo = {"n": 0, "png": b"", "t": 0, "chemin": None}
port_console = None                                   # descripteur de la console, pour "Prendre une photo"
trame = {"n": 0, "w": 0, "h": 0, "t": 0, "data": b""}
couleurs = collections.deque(maxlen=40)               # flux couleur : (numéro, t_ms, l, h, jpeg)


def maj(**kv):
    with verrou:
        etat.update(kv)
        if "tps" in kv:
            historique.append(round(kv["tps"], 1))


def nouvelle_trame(n, w, h, data, t=0):
    with verrou:
        trame.update(n=n, w=w, h=h, t=t, data=data)


def nouvelle_couleur(n, t, w, h, jpeg):
    with verrou:
        couleurs.append((n, t, w, h, jpeg))


def nouvelle_photo(png, t=0, chemin=None):
    """t : instant de la photo (horloge de la carte) ; chemin : fichier enregistré."""
    with verrou:
        photo.update(n=photo["n"] + 1, png=png, t=t, chemin=chemin)


class Double:
    """Écrit à la fois dans le terminal et dans le journal de la page."""
    def __init__(self, f):
        self.f = f

    def write(self, s):
        self.f.write(s)
        for l in s.splitlines():
            if l.strip() and not l.startswith("["):   # les lignes par seconde sont déjà en chiffres
                with verrou:
                    journal.append(time.strftime("%H:%M:%S ") + l)
        return len(s)

    def flush(self):
        self.f.flush()


def lire_console():
    """Console du DK par le ST-LINK (macOS), 921600 bauds. Se rebranche toute seule."""
    global port_console
    fd, reste = None, b""
    while True:
        try:
            if fd is None:
                ports = glob.glob("/dev/cu.usbmodem*")
                if not ports:
                    maj(console="non branchée")
                    time.sleep(1)
                    continue
                fd = os.open(ports[0], os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
                a = termios.tcgetattr(fd)
                a[0] = a[1] = a[3] = 0
                a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
                termios.tcsetattr(fd, termios.TCSANOW, a)
                fcntl.ioctl(fd, 0x80085402, struct.pack("Q", 921600))   # IOSSIOSPEED
                port_console = fd
                maj(console=os.path.basename(ports[0]))
            if select.select([fd], [], [], 1)[0]:
                d = os.read(fd, 4096)
                if not d:
                    raise OSError("fin")
                *lignes, reste = (reste + d).split(b"\n")
                for l in lignes:
                    s = l.decode(errors="replace").strip()
                    if s and "No data received" not in s:
                        with verrou:
                            console.append(time.strftime("%H:%M:%S ") + s)
        except BlockingIOError:
            pass
        except (OSError, termios.error):
            port_console = None
            if fd is not None:
                os.close(fd)
            fd, reste = None, b""
            time.sleep(1)


class Page(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _envoyer(self, corps, genre):
        self.send_response(200)
        self.send_header("Content-Type", genre)
        self.send_header("Content-Length", str(len(corps)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(corps)

    def do_GET(self):
        # Seulement cette machine (évite qu'un site ouvert dans le navigateur lise la page)
        if self.headers.get("Host", "").split(":")[0] not in ("127.0.0.1", "localhost"):
            self.send_error(403)
            return
        try:
            if self.path.startswith("/photo.png"):
                with verrou:
                    png = photo["png"]
                if png:
                    self._envoyer(png, "image/jpeg" if png[:2] == b"\xff\xd8" else "image/png")
                else:
                    self.send_error(404)
            elif self.path == "/":
                self._envoyer(HTML.encode(), "text/html; charset=utf-8")
            elif self.path == "/etat":
                with verrou:
                    d = dict(etat, histo=list(historique), journal=list(journal), lignes=list(console))
                d["photo"] = photo["n"]
                d["photo_t"] = photo["t"]
                d["duree"] = time.time() - d["debut"] if d["connecte"] else 0
                self._envoyer(json.dumps(d).encode(), "application/json")
            elif self.path == "/trame":
                with verrou:
                    c = struct.pack("<IHHI", trame["n"], trame["w"], trame["h"], trame["t"]) + trame["data"]
                self._envoyer(c, "application/octet-stream")
            elif self.path.startswith("/couleur"):
                # image du flux couleur la plus proche (en temps) de la trame lidar t ; 204 si déjà vue (n)
                q = dict(a.split("=", 1) for a in self.path.partition("?")[2].split("&") if "=" in a)
                with verrou:
                    c = list(couleurs)
                if not c:
                    self.send_error(404)
                    return
                t_v = int(q.get("t", "0") or 0)
                im = min(c, key=lambda e: abs(((e[1] - t_v + 2**31) % 2**32) - 2**31)) if t_v else c[-1]
                if str(im[0]) == q.get("n"):
                    self.send_response(204); self.send_header("Cache-Control", "no-store"); self.end_headers()
                    return
                self.send_response(200)
                for k, v in (("Content-Type", "image/jpeg"), ("Content-Length", str(len(im[4]))), ("Cache-Control", "no-store"),
                             ("X-N", str(im[0])), ("X-T", str(im[1])), ("X-Ecart", str(abs(im[1] - t_v) if t_v else 0))):
                    self.send_header(k, v)
                self.end_headers()
                self.wfile.write(im[4])
            else:
                self.send_error(404)
        except (BrokenPipeError, ConnectionResetError):
            pass


def _photo3d(self):
    """Range à côté de la photo la surface OBJ calculée par la page (noms choisis ici)."""
    taille = int(self.headers.get("Content-Length") or 0)
    with verrou:
        f, n = photo["chemin"], photo["n"]
    if f is None or self.path != f"/photo3d?n={n}" or not 0 < taille <= 2_000_000:
        self.send_error(400)
        return
    corps = self.rfile.read(taille)
    f.with_suffix(".mtl").write_text(f"newmtl photo\nKd 1 1 1\nmap_Kd {f.name}\n")
    f.with_suffix(".obj").write_bytes(f"mtllib {f.stem}.mtl\nusemtl photo\n".encode() + corps)
    self._envoyer(f"Photo 3D : {f.with_suffix('.obj')}".encode(), "text/plain; charset=utf-8")


def _post(self):
    """Deux actions : demander une photo au DK par la console USB, ou enregistrer la photo 3D.
    L'en-tête X-Scan3D empêche un autre site de les déclencher depuis le navigateur."""
    ok = (self.headers.get("Host", "").split(":")[0] in ("127.0.0.1", "localhost")
          and self.headers.get("X-Scan3D") == "1")
    if ok and self.path.startswith("/photo3d?"):
        _photo3d(self)
        return
    if not ok or self.path != "/prendre":
        self.send_error(403)
        return
    fd = port_console
    if fd is None:
        self._envoyer("DK non branché en USB : appui long sur USER1".encode(), "text/plain; charset=utf-8")
        return
    try:
        for o in b"\r\ns3d_photo\r\n":
            os.write(fd, bytes((o,)))
            time.sleep(0.01)
        self._envoyer("Photo demandée".encode(), "text/plain; charset=utf-8")
    except OSError as e:
        self._envoyer(f"Console : {e}".encode(), "text/plain; charset=utf-8")


Page.do_POST = _post


def demarrer(port=8080, avec_console=True):
    sys.stdout = Double(sys.stdout)
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", port), Page)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    if avec_console and termios is not None and sys.platform == "darwin":
        threading.Thread(target=lire_console, daemon=True).start()
    print(f"Interface : http://127.0.0.1:{port}")


HTML = """<!doctype html><html lang="fr"><head><meta charset="utf-8"><title>Scan3D en direct</title>
<meta name="viewport" content="width=device-width,initial-scale=1"><style>
:root{--f:#0e1318;--c:#161d24;--t:#e6edf3;--d:#93a1ad;--b:#2a343e;--a:#3bc9db;--ok:#2b8a3e;--er:#c92a2a;color-scheme:dark}
*{box-sizing:border-box}body{margin:0;padding:12px;background:var(--f);color:var(--t);font:14px/1.45 system-ui,sans-serif}
header{display:flex;gap:12px;align-items:center;flex-wrap:wrap;margin-bottom:10px}h1{font-size:19px;margin:0}
#p{padding:3px 10px;border-radius:99px;color:#fff;background:var(--er)}#p.ok{background:var(--ok)}
.tete{margin-left:auto;display:flex;gap:8px;flex-wrap:wrap}
.tete div,.k div{border:1px solid var(--b);border-radius:8px;padding:4px 12px;background:var(--c);min-width:104px}
.tete b,.k b{display:block;font-size:20px;font-variant-numeric:tabular-nums}.tete span,.k span{color:var(--d);font-size:12px}
#al{margin-bottom:10px;padding:8px 12px;border-radius:8px;background:var(--er);color:#fff;font-weight:600}
.vieux canvas{opacity:.4}
.g{display:grid;gap:10px;grid-template-columns:minmax(0,2fr) minmax(0,1fr);align-items:start}@media(max-width:900px){.g{grid-template-columns:minmax(0,1fr)}}
.col{display:grid;gap:10px;min-width:0}
section,details{background:var(--c);border:1px solid var(--b);border-radius:8px;padding:12px;min-width:0}details{margin-top:10px}
h2{font-size:13px;margin:0 0 8px;color:var(--d)}summary{cursor:pointer;font-weight:600}details[open] summary{margin-bottom:10px}
canvas{width:100%;display:block;border-radius:4px;background:#000}#z{image-rendering:pixelated}#h,#lg{background:none}
input,select,button{font:inherit;color:var(--t);background:var(--f);border:1px solid var(--b);border-radius:6px;padding:2px 6px}button{cursor:pointer}
.ligne{margin-top:8px;line-height:2.4}
.k{display:flex;gap:8px;flex-wrap:wrap;margin-bottom:12px}
.duo{display:grid;gap:10px;grid-template-columns:repeat(auto-fit,minmax(380px,1fr))}
pre{margin:0;height:260px;overflow:auto;font:12px/1.5 ui-monospace,Menlo,monospace;white-space:pre-wrap;overflow-wrap:anywhere}
</style></head><body>
<header><h1>Scan3D en direct</h1><span id="p">en attente</span><span id="i"></span>
<div class="tete"><div><b id="tps">-</b><span>trames/s</span></div><div><b id="ips">-</b><span>images couleur/s</span></div><div><b id="pe">-</b><span>trames perdues</span></div><div><b id="ce">-</b><span>centre (mm)</span></div></div></header>
<div id="al" role="status">En attente de la première trame</div>
<div class="g" id="vues">
<section><h2>Nuage de points 3D (glisser pour tourner, molette pour zoomer, double-clic pour revenir de face)</h2><canvas id="n" width="960" height="640" style="cursor:grab;touch-action:none"></canvas>
<div class="ligne">Couleur des points <select id="mc"><option value="d">dégradé de distance</option><option value="c">caméra</option></select></div></section>
<div class="col">
<section><h2>Carte de profondeur : rouge = proche, bleu = loin <span id="ech"></span></h2><canvas id="z" width="54" height="42"></canvas><canvas id="lg" width="512" height="14" style="height:14px;margin-top:4px;border-radius:2px"></canvas><div style="display:flex;justify-content:space-between;font-size:12px;color:var(--d)"><span id="lmin"></span><span id="lmid"></span><span id="lmax"></span></div></section>
<section><h2>Caméra en direct (flux couleur) <span id="cn"></span></h2><canvas id="cv" width="160" height="120" style="image-rendering:pixelated"></canvas></section>
</div></div>
<section style="margin-top:10px"><h2>Dernière photo de la caméra <button id="bp">Prendre une photo</button> <span id="pm"></span></h2><img id="ph" alt="aucune photo reçue" style="max-width:min(100%,640px);border-radius:4px"></section>
<details id="reglages"><summary>Réglages : échelle des couleurs et calibrage caméra</summary>
<div>Échelle <select id="em"><option value="a">auto</option><option value="f">fixe</option></select> de <input id="dmin" type="number" value="200" step="50" style="width:80px"> à <input id="dmax" type="number" value="3000" step="50" style="width:80px"> mm · Courbe <select id="ec"><option value="l">linéaire</option><option value="g">logarithmique</option></select> · Palette <select id="ep"><option value="t">turbo</option><option value="r">rouge-jaune-bleu</option></select></div>
<div class="ligne">Champ caméra <input id="cf" type="number" value="70" step="1" style="width:64px">° (horizontal) · miroir <label><input id="mh" type="checkbox">H</label> <label><input id="mv" type="checkbox">V</label><br>
Décalage lidar → caméra x <input id="dx" type="number" value="0" step="5" style="width:72px"> y <input id="dy" type="number" value="0" step="5" style="width:72px"> z <input id="dz" type="number" value="0" step="5" style="width:72px"> mm
· rotation x <input id="rx" type="number" value="0" step="0.5" style="width:64px"> y <input id="ry" type="number" value="0" step="0.5" style="width:64px"> z <input id="rz" type="number" value="0" step="0.5" style="width:64px">°
<button id="rz0">valeurs par défaut</button> <span id="cinfo" style="color:var(--d)"></span></div></details>
<details id="diag"><summary>Diagnostic : compteurs, cadence, console et journal</summary>
<div class="k"><div><b id="mb">-</b><span>Mbit/s</span></div><div><b id="du">-</b><span>connecté depuis</span></div><div><b id="re">-</b><span>trames reçues</span></div><div><b id="ab">-</b><span>trames abîmées</span></div><div><b id="co">-</b><span>connexions</span></div><div><b id="ui">-</b><span>messages UDP incomplets</span></div></div>
<h2>Trames/s, 2 dernières minutes</h2><canvas id="h" width="480" height="110" style="max-width:720px"></canvas>
<div class="duo" style="margin-top:12px"><div><h2>Console du DK (<span id="us"></span>)</h2><pre id="c"></pre></div><div><h2>Journal du récepteur</h2><pre id="j"></pre></div></div></details>
<script>
const $=i=>document.getElementById(i),z=$('z').getContext('2d'),h=$('h').getContext('2d');let vu={};
function txt(e,l){const s=l.join('\\n');if(vu[e.id]===s)return;vu[e.id]=s;const bas=e.scrollHeight-e.scrollTop-e.clientHeight<30;e.textContent=s;if(bas)e.scrollTop=e.scrollHeight}
async function etat(){try{const d=await(await fetch('/etat')).json();
$('p').textContent=d.connecte?'connecté':'en attente du DK';$('p').className=d.connecte?'ok':'';$('i').textContent=d.connecte?d.dk:'';
$('tps').textContent=d.connecte?d.tps.toFixed(1):'-';$('mb').textContent=d.connecte?d.mbps.toFixed(2):'-';$('du').textContent=d.connecte?Math.floor(d.duree/60)+' min '+Math.floor(d.duree%60)+' s':'-';
$('re').textContent=d.recues;$('ab').textContent=d.abimees;$('co').textContent=d.connexions;$('ce').textContent=d.connecte?d.centre:'-';$('ips').textContent=d.connecte?d.ips.toFixed(1):'-';$('pe').textContent=d.perdues;$('ui').textContent=d.udp_incompletes;$('us').textContent=d.console;if(d.photo&&d.photo!==vu.photo){vu.photo=d.photo;$('ph').src='/photo.png?'+d.photo;$('pm').textContent='photo '+d.photo;photo3d(d.photo,d.photo_t)}
alerte();txt($('c'),d.lignes);txt($('j'),d.journal);const s=getComputedStyle(document.documentElement);h.clearRect(0,0,480,110);h.strokeStyle=s.getPropertyValue('--b');h.fillStyle=s.getPropertyValue('--d');h.font='11px system-ui';
for(const v of[20,40,60]){const y=105-v*1.6;h.beginPath();h.moveTo(22,y);h.lineTo(480,y);h.stroke();h.fillText(v,2,y+4)}
h.strokeStyle=s.getPropertyValue('--a');h.lineWidth=2;h.beginPath();d.histo.forEach((v,i)=>{const x=22+i*3.83,y=105-Math.min(v,64)*1.6;i?h.lineTo(x,y):h.moveTo(x,y)});h.stroke();h.lineWidth=1;
}catch(e){$('p').textContent='récepteur arrêté';$('p').className='';alerte()}setTimeout(etat,500)}
let der=-1,tDer=0,bas=0,haut=0,rot={y:0.5,x:0.3,z:1},pts=null;const nc=$('n'),nx=nc.getContext('2d');
function rjb(t){return t<128?[255,t*2,0]:[255-(t-128)*2,255-(t-128)*2,(t-128)*2]}
function turbo(x){x=0.92-0.84*x;const r=34.61+x*(1172.33-x*(10793.56-x*(33300.12-x*(38394.49-x*14825.05)))),g=23.31+x*(557.33+x*(1225.33-x*(3574.96-x*(1073.77+x*707.56)))),b=27.2+x*(3211.1-x*(15327.97-x*(27814-x*(22569.18-x*6838.66))));const c=v=>Math.max(0,Math.min(255,Math.round(v)));return[c(r),c(g),c(b)]}
function couleur(t){return $('ep').value==='t'?turbo(t/255):rjb(t)}
function pos(d,lo,hi){if(d<=lo)return 0;if(d>=hi)return 1;if($('ec').value==='g'){const a=Math.log(Math.max(lo,1)),c=Math.log(Math.max(hi,2));return(Math.log(d)-a)/Math.max(1e-6,c-a)}return(d-lo)/Math.max(1,hi-lo)}
function legende(lo,hi){const g=$('lg').getContext('2d');for(let i=0;i<512;i++){const c=couleur(i/511*255);g.fillStyle='rgb('+c+')';g.fillRect(i,0,1,14)}
const inv=u=>$('ec').value==='g'?Math.exp(Math.log(Math.max(lo,1))+u*(Math.log(Math.max(hi,2))-Math.log(Math.max(lo,1)))):lo+u*(hi-lo);
$('lmin').textContent=Math.round(lo)+' mm';$('lmid').textContent=Math.round(inv(0.5))+' mm';$('lmax').textContent=Math.round(hi)+' mm'}
const O=12;   // en-tête de /trame : n, w, h, t_ms
// --- Flux couleur : image la plus proche de la trame lidar, projection des points sur l'image ---
let cam=null,camN='',camW=160,camH=120,camOcc=false;const cvx=$('cv').getContext('2d',{willReadFrequently:true});
const REG=['mc','cf','mh','mv','dx','dy','dz','rx','ry','rz'],DEF={};REG.forEach(i=>{const e=$(i);DEF[i]=e.type==='checkbox'?e.checked:e.value});
try{const s=JSON.parse(localStorage.getItem('scan3d_cam')||'{}');REG.forEach(i=>{if(i in s){const e=$(i);if(e.type==='checkbox')e.checked=s[i];else e.value=s[i]}})}catch(e){}
function garder(){const s={};REG.forEach(i=>{const e=$(i);s[i]=e.type==='checkbox'?e.checked:e.value});localStorage.setItem('scan3d_cam',JSON.stringify(s));nuage()}
REG.forEach(i=>$(i).addEventListener('input',garder));$('rz0').onclick=()=>{REG.forEach(i=>{const e=$(i);if(e.type==='checkbox')e.checked=DEF[i];else e.value=DEF[i]});garder()};
async function couleurCam(T){if(camOcc)return;camOcc=true;try{const r=await fetch('/couleur?t='+T+'&n='+camN);
if(r.status===200){camN=r.headers.get('X-N');const ec=r.headers.get('X-Ecart');const im=await createImageBitmap(await r.blob());camW=im.width;camH=im.height;
if(cvx.canvas.width!==camW){cvx.canvas.width=camW;cvx.canvas.height=camH}cvx.drawImage(im,0,0);cam=cvx.getImageData(0,0,camW,camH).data;
$('cn').textContent='image '+camN+' ('+camW+'x'+camH+'), écart avec la trame lidar '+ec+' ms';if($('mc').value==='c')nuage()}
else if(r.status===404){$('cn').textContent='aucune image reçue (s3d_flux 100 dans la console du DK)'}}catch(e){}camOcc=false}
function projeter(p){const t=uv(deplacer(p),camW,camH);if(!t)return null;const k=(Math.floor(t[1])*camW+Math.floor(t[0]))*4;return[cam[k],cam[k+1],cam[k+2]]}
function deplacer(p){   // p = [x, y, z] en mm dans le repère du lidar (x droite, y bas, z devant)
const g=Math.PI/180,a=+$('rx').value*g,b=+$('ry').value*g,c=+$('rz').value*g;let x=p[0],y=p[1],zz=p[2];
let y1=y*Math.cos(a)-zz*Math.sin(a),z1=y*Math.sin(a)+zz*Math.cos(a);y=y1;zz=z1;
let x2=x*Math.cos(b)+zz*Math.sin(b),z2=-x*Math.sin(b)+zz*Math.cos(b);x=x2;zz=z2;
let x3=x*Math.cos(c)-y*Math.sin(c),y3=x*Math.sin(c)+y*Math.cos(c);x=x3+(+$('dx').value);y=y3+(+$('dy').value);zz+=+$('dz').value;
return[x,y,zz]}
function uv(p,W,Hh){const[x,y,z]=p;if(z<=1)return null;const fx=(W/2)/Math.tan(Math.max(5,Math.min(170,+$('cf').value))*Math.PI/360);
let u=fx*x/z+W/2,v=fx*y/z+Hh/2;if($('mh').checked)u=W-1-u;if($('mv').checked)v=Hh-1-v;return(u<0||v<0||u>=W||v>=Hh)?null:[u,v]}
// --- Photo 3D : surface OBJ tendue entre les zones voisines, texturée par la photo ---
const hist=[];
function maillage(T){let m=null,e=2000;for(const f of hist){const x=Math.abs(f.T-T);if(x<e){e=x;m=f}}if(!m)return null;
const{w,H,d}=m,ind=[],S=[],F=[];let n=0;for(let k=0;k<w*H;k++){if(!d[k])continue;const ax=((k%w)-w/2+0.5)*Math.PI/180,ay=(Math.floor(k/w)-H/2+0.5)*Math.PI/180,p=[d[k]*Math.tan(ax),d[k]*Math.tan(ay),d[k]],t=uv(deplacer(p),800,600);
if(!t)continue;ind[k]=++n;S.push('v '+(p[0]/1000).toFixed(4)+' '+(-p[1]/1000).toFixed(4)+' '+(-p[2]/1000).toFixed(4),'vt '+(t[0]/800).toFixed(5)+' '+(1-t[1]/600).toFixed(5))}
const tri=(...k)=>{if(k.some(i=>!ind[i]))return;const z=k.map(i=>d[i]),lo=Math.min(...z);if(Math.max(...z)-lo>lo*0.1)return;F.push('f '+k.map(i=>ind[i]+'/'+ind[i]).join(' '))};
for(let y=0;y<H-1;y++)for(let x=0;x<w-1;x++){const k=y*w+x;tri(k,k+w,k+1);tri(k+1,k+w,k+w+1)}
return F.length?S.concat(F).join('\\n')+'\\n':null}
async function photo3d(n,T){const o=maillage(T);if(!o){$('pm').textContent='photo '+n+' (pas de mesure lidar au même instant : pas de 3D)';return}
try{const r=await fetch('/photo3d?n='+n,{method:'POST',headers:{'X-Scan3D':'1'},body:o});if(r.ok)$('pm').textContent=await r.text()}catch(e){}}
async function carte(){try{const b=new DataView(await(await fetch('/trame')).arrayBuffer()),n=b.getUint32(0,true),w=b.getUint16(4,true),H=b.getUint16(6,true);
if(n!==der&&w&&b.byteLength>=O+w*H*4){der=n;tDer=Date.now();if(z.canvas.width!==w||z.canvas.height!==H){z.canvas.width=w;z.canvas.height=H}
const T=b.getUint32(8,true);couleurCam(T);const dz=new Uint16Array(w*H);for(let k=0;k<w*H;k++)if(b.getUint8(O+k*4+3)!==0)dz[k]=b.getUint16(O+k*4,true);hist.push({T,w,H,d:dz});if(hist.length>200)hist.shift();const v=[];for(let k=0;k<w*H;k++){const d=b.getUint16(O+k*4,true);if(d>0&&b.getUint8(O+k*4+3)!==0)v.push(d)}v.sort((a,c)=>a-c);
if($('em').value==='f'){bas=+$('dmin').value||0;haut=Math.max(bas+50,+$('dmax').value||bas+50)}else if(v.length>10){const a=v[Math.floor(v.length*0.02)],c=v[Math.floor(v.length*0.98)];if(!haut){bas=a;haut=c}else{bas+=(a-bas)*0.3;haut+=(c-haut)*0.3}}
const e=Math.max(50,haut-bas);$('ech').textContent=v.length?'('+v.length+' zones valides)':'(aucune zone valide)';legende(bas,bas+e);
const m=z.createImageData(w,H);pts=[];for(let k=0;k<w*H;k++){const d=b.getUint16(O+k*4,true),ok=d>0&&b.getUint8(O+k*4+3)!==0;
const hors=$('em').value==='f'&&(d<bas||d>bas+e),t=pos(d,bas,bas+e)*255,col=ok&&!hors?couleur(t):[40,40,40];m.data[k*4]=col[0];m.data[k*4+1]=col[1];m.data[k*4+2]=col[2];m.data[k*4+3]=255;
if(ok){const ax=((k%w)-w/2+0.5)*Math.PI/180,ay=(Math.floor(k/w)-H/2+0.5)*Math.PI/180;pts.push([d*Math.tan(ax),d*Math.tan(ay),d,col])}}
z.putImageData(m,0,0);nuage()}}catch(e){}setTimeout(carte,100)}
function nuage(){const W=nc.width,Hh=nc.height;nx.fillStyle='#000';nx.fillRect(0,0,W,Hh);if(!pts||!pts.length){nx.fillStyle='#888';nx.font='14px system-ui';nx.fillText('aucun point valide',20,30);return}
const mz=(bas+haut)/2||1000,cy=Math.cos(rot.y),sy=Math.sin(rot.y),cx=Math.cos(rot.x),sx=Math.sin(rot.x),f=W*0.9*rot.z,q=[];
const avecCam=$('mc').value==='c'&&cam;let dehors=0;
for(const p of pts){let X=p[0],Y=p[1],Z=p[2]-mz;let col=p[3];if(avecCam){col=projeter(p);if(!col){col=[90,90,90];dehors++}}let x1=X*cy+Z*sy,z1=-X*sy+Z*cy;let y2=Y*cx-z1*sx,z2=Y*sx+z1*cx;const zz=z2+mz*1.6;if(zz<=1)continue;q.push([W/2+x1*f/zz,Hh/2+y2*f/zz,zz,col])}
q.sort((a,c)=>c[2]-a[2]);const r=Math.max(2,Math.min(6,W/90*rot.z));for(const p of q){nx.fillStyle='rgb('+p[3][0]+','+p[3][1]+','+p[3][2]+')';nx.fillRect(p[0]-r/2,p[1]-r/2,r,r)}
nx.fillStyle='#aaa';nx.font='12px system-ui';nx.fillText(pts.length+' points'+(avecCam?' · '+dehors+' hors image (gris)':($('mc').value==='c'?' · pas encore d’image caméra':'')),8,Hh-8)}
let glisse=null;nc.onpointerdown=e=>{glisse=[e.clientX,e.clientY];nc.setPointerCapture(e.pointerId);nc.style.cursor='grabbing'};
nc.onpointermove=e=>{if(!glisse)return;rot.y+=(e.clientX-glisse[0])*0.01;rot.x+=(e.clientY-glisse[1])*0.01;rot.x=Math.max(-1.5,Math.min(1.5,rot.x));glisse=[e.clientX,e.clientY];nuage()};
nc.onpointerup=()=>{glisse=null;nc.style.cursor='grab'};nc.ondblclick=()=>{rot={y:0,x:0,z:1};nuage()};
nc.onwheel=e=>{e.preventDefault();rot.z=Math.max(0.3,Math.min(5,rot.z*(e.deltaY<0?1.1:0.9)));nuage()};
function alerte(){const age=tDer?(Date.now()-tDer)/1000:-1,vieux=age>2;
$('al').hidden=tDer>0&&!vieux;$('al').textContent=vieux?'Liaison perdue : image figée, dernière trame il y a '+Math.round(age)+' s':'En attente de la première trame';$('vues').classList.toggle('vieux',vieux);
if(vieux&&$('p').className==='ok'){$('p').textContent='liaison perdue';$('p').className=''}}
for(const i of['reglages','diag']){const e=$(i);try{e.open=localStorage.getItem('scan3d_'+i)==='1'}catch(x){}e.ontoggle=()=>{try{localStorage.setItem('scan3d_'+i,e.open?'1':'0')}catch(x){}}}
for(const i of['em','dmin','dmax','ec','ep'])$(i).addEventListener('input',()=>{der=-1});
$('bp').onclick=async()=>{$('pm').textContent='...';try{$('pm').textContent=await(await fetch('/prendre',{method:'POST',headers:{'X-Scan3D':'1'}})).text()}catch(e){$('pm').textContent='récepteur arrêté'}};etat();carte();</script></body></html>"""
