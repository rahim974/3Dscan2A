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
        "abimees": 0, "connexions": 0, "centre": 0, "console": "non branchée"}
historique = collections.deque(maxlen=120)            # trames/s, une valeur par seconde
journal = collections.deque(maxlen=300)
console = collections.deque(maxlen=400)
photo = {"n": 0, "png": b""}
port_console = None                                   # descripteur de la console, pour "Prendre une photo"
trame = {"n": 0, "w": 0, "h": 0, "data": b""}


def maj(**kv):
    with verrou:
        etat.update(kv)
        if "tps" in kv:
            historique.append(round(kv["tps"], 1))


def nouvelle_trame(n, w, h, data):
    with verrou:
        trame.update(n=n, w=w, h=h, data=data)


def nouvelle_photo(png):
    with verrou:
        photo.update(n=photo["n"] + 1, png=png)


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
                    self._envoyer(png, "image/png")
                else:
                    self.send_error(404)
            elif self.path == "/":
                self._envoyer(HTML.encode(), "text/html; charset=utf-8")
            elif self.path == "/etat":
                with verrou:
                    d = dict(etat, histo=list(historique), journal=list(journal), lignes=list(console))
                d["photo"] = photo["n"]
                d["duree"] = time.time() - d["debut"] if d["connecte"] else 0
                self._envoyer(json.dumps(d).encode(), "application/json")
            elif self.path == "/trame":
                with verrou:
                    c = struct.pack("<IHH", trame["n"], trame["w"], trame["h"]) + trame["data"]
                self._envoyer(c, "application/octet-stream")
            else:
                self.send_error(404)
        except (BrokenPipeError, ConnectionResetError):
            pass


def _post(self):
    """Seule action : demander une photo au DK par la console USB. L'en-tête X-Scan3D empêche
    un autre site de déclencher l'action depuis le navigateur."""
    ok = (self.headers.get("Host", "").split(":")[0] in ("127.0.0.1", "localhost")
          and self.headers.get("X-Scan3D") == "1" and self.path == "/prendre")
    if not ok:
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
:root{--f:#f4f6f8;--c:#fff;--t:#18222c;--d:#5d6b78;--b:#d9e0e6;--a:#0b7285;--ok:#2b8a3e;--er:#c92a2a}
@media(prefers-color-scheme:dark){:root{--f:#12181e;--c:#1b242c;--t:#e6edf3;--d:#93a1ad;--b:#2d3943;--a:#3bc9db;--ok:#69db7c;--er:#ff8787}}
*{box-sizing:border-box}body{margin:0;padding:16px;background:var(--f);color:var(--t);font:15px/1.45 system-ui,sans-serif}
header{display:flex;gap:12px;align-items:center;flex-wrap:wrap;margin-bottom:12px}h1{font-size:20px;margin:0}
#p{padding:3px 10px;border-radius:99px;color:#fff;background:var(--er)}#p.ok{background:var(--ok)}
.g{display:grid;gap:12px;grid-template-columns:minmax(0,3fr) minmax(0,2fr)}@media(max-width:900px){.g{grid-template-columns:minmax(0,1fr)}}
section{background:var(--c);border:1px solid var(--b);border-radius:8px;padding:12px;min-width:0}h2{font-size:14px;margin:0 0 8px;color:var(--d)}
canvas{width:100%;display:block;border-radius:4px}#z{image-rendering:pixelated;background:#000}
.k{display:grid;grid-template-columns:repeat(auto-fit,minmax(110px,1fr));gap:8px;margin-bottom:12px}
.k div{border:1px solid var(--b);border-radius:6px;padding:8px}.k b{display:block;font-size:20px;font-variant-numeric:tabular-nums}.k span{color:var(--d);font-size:12px}
pre{margin:0;height:220px;overflow:auto;font:12px/1.5 ui-monospace,Menlo,monospace;white-space:pre-wrap;overflow-wrap:anywhere}
</style></head><body><header><h1>Scan3D en direct</h1><span id="p">en attente</span><span id="i"></span></header>
<div class="g"><section><h2>Nuage de points 3D (glisser pour tourner, molette pour zoomer, double-clic pour revenir de face)</h2><canvas id="n" width="960" height="640" style="background:#000;cursor:grab;touch-action:none"></canvas></section><section><h2>Carte de profondeur : rouge = proche, bleu = loin <span id="ech"></span></h2><div style="font-size:13px;margin-bottom:6px">Échelle <select id="em"><option value="a">auto</option><option value="f">fixe</option></select> de <input id="dmin" type="number" value="200" step="50" style="width:70px"> à <input id="dmax" type="number" value="3000" step="50" style="width:70px"> mm · Courbe <select id="ec"><option value="l">linéaire</option><option value="g">logarithmique</option></select> · Palette <select id="ep"><option value="t">turbo</option><option value="r">rouge-jaune-bleu</option></select></div><canvas id="z" width="54" height="42"></canvas><canvas id="lg" width="512" height="14" style="width:100%;height:14px;margin-top:4px;border-radius:2px"></canvas><div style="display:flex;justify-content:space-between;font-size:12px;color:var(--d)"><span id="lmin"></span><span id="lmid"></span><span id="lmax"></span></div></section>
<section><div class="k"><div><b id="tps">-</b><span>trames/s</span></div><div><b id="mb">-</b><span>Mbit/s</span></div><div><b id="du">-</b><span>connecté depuis</span></div>
<div><b id="re">-</b><span>trames reçues</span></div><div><b id="ab">-</b><span>trames abîmées</span></div><div><b id="co">-</b><span>connexions</span></div><div><b id="ce">-</b><span>centre (mm)</span></div></div>
<h2>Trames/s, 2 dernières minutes</h2><canvas id="h" width="480" height="110"></canvas></section>
<section><h2>Dernière photo de la caméra <button id="bp">Prendre une photo</button> <span id="pm"></span></h2><img id="ph" alt="aucune photo reçue" style="max-width:100%;border-radius:4px"></section>
<section><h2>Console du DK (<span id="us"></span>)</h2><pre id="c"></pre></section><section><h2>Journal du récepteur</h2><pre id="j"></pre></section></div><script>
const $=i=>document.getElementById(i),z=$('z').getContext('2d'),h=$('h').getContext('2d');let vu={};
function txt(e,l){const s=l.join('\\n');if(vu[e.id]===s)return;vu[e.id]=s;const bas=e.scrollHeight-e.scrollTop-e.clientHeight<30;e.textContent=s;if(bas)e.scrollTop=e.scrollHeight}
async function etat(){try{const d=await(await fetch('/etat')).json();
$('p').textContent=d.connecte?'connecté':'en attente du DK';$('p').className=d.connecte?'ok':'';$('i').textContent=d.connecte?d.dk:'';
$('tps').textContent=d.connecte?d.tps.toFixed(1):'-';$('mb').textContent=d.connecte?d.mbps.toFixed(2):'-';$('du').textContent=d.connecte?Math.floor(d.duree/60)+' min '+Math.floor(d.duree%60)+' s':'-';
$('re').textContent=d.recues;$('ab').textContent=d.abimees;$('co').textContent=d.connexions;$('ce').textContent=d.connecte?d.centre:'-';$('us').textContent=d.console;if(d.photo&&d.photo!==vu.photo){vu.photo=d.photo;$('ph').src='/photo.png?'+d.photo;$('pm').textContent='photo '+d.photo}
txt($('c'),d.lignes);txt($('j'),d.journal);const s=getComputedStyle(document.documentElement);h.clearRect(0,0,480,110);h.strokeStyle=s.getPropertyValue('--b');h.fillStyle=s.getPropertyValue('--d');h.font='11px system-ui';
for(const v of[20,40,60]){const y=105-v*1.6;h.beginPath();h.moveTo(22,y);h.lineTo(480,y);h.stroke();h.fillText(v,2,y+4)}
h.strokeStyle=s.getPropertyValue('--a');h.lineWidth=2;h.beginPath();d.histo.forEach((v,i)=>{const x=22+i*3.83,y=105-Math.min(v,64)*1.6;i?h.lineTo(x,y):h.moveTo(x,y)});h.stroke();h.lineWidth=1;
}catch(e){$('p').textContent='récepteur arrêté';$('p').className=''}setTimeout(etat,500)}
let der=-1,bas=0,haut=0,rot={y:0.5,x:0.3,z:1},pts=null;const nc=$('n'),nx=nc.getContext('2d');
function rjb(t){return t<128?[255,t*2,0]:[255-(t-128)*2,255-(t-128)*2,(t-128)*2]}
function turbo(x){x=0.92-0.84*x;const r=34.61+x*(1172.33-x*(10793.56-x*(33300.12-x*(38394.49-x*14825.05)))),g=23.31+x*(557.33+x*(1225.33-x*(3574.96-x*(1073.77+x*707.56)))),b=27.2+x*(3211.1-x*(15327.97-x*(27814-x*(22569.18-x*6838.66))));const c=v=>Math.max(0,Math.min(255,Math.round(v)));return[c(r),c(g),c(b)]}
function couleur(t){return $('ep').value==='t'?turbo(t/255):rjb(t)}
function pos(d,lo,hi){if(d<=lo)return 0;if(d>=hi)return 1;if($('ec').value==='g'){const a=Math.log(Math.max(lo,1)),c=Math.log(Math.max(hi,2));return(Math.log(d)-a)/Math.max(1e-6,c-a)}return(d-lo)/Math.max(1,hi-lo)}
function legende(lo,hi){const g=$('lg').getContext('2d');for(let i=0;i<512;i++){const c=couleur(i/511*255);g.fillStyle='rgb('+c+')';g.fillRect(i,0,1,14)}
const inv=u=>$('ec').value==='g'?Math.exp(Math.log(Math.max(lo,1))+u*(Math.log(Math.max(hi,2))-Math.log(Math.max(lo,1)))):lo+u*(hi-lo);
$('lmin').textContent=Math.round(lo)+' mm';$('lmid').textContent=Math.round(inv(0.5))+' mm';$('lmax').textContent=Math.round(hi)+' mm'}
async function carte(){try{const b=new DataView(await(await fetch('/trame')).arrayBuffer()),n=b.getUint32(0,true),w=b.getUint16(4,true),H=b.getUint16(6,true);
if(n!==der&&w&&b.byteLength>=8+w*H*4){der=n;if(z.canvas.width!==w||z.canvas.height!==H){z.canvas.width=w;z.canvas.height=H}
const v=[];for(let k=0;k<w*H;k++){const d=b.getUint16(8+k*4,true);if(d>0&&b.getUint8(8+k*4+3)!==0)v.push(d)}v.sort((a,c)=>a-c);
if($('em').value==='f'){bas=+$('dmin').value||0;haut=Math.max(bas+50,+$('dmax').value||bas+50)}else if(v.length>10){const a=v[Math.floor(v.length*0.02)],c=v[Math.floor(v.length*0.98)];if(!haut){bas=a;haut=c}else{bas+=(a-bas)*0.3;haut+=(c-haut)*0.3}}
const e=Math.max(50,haut-bas);$('ech').textContent=v.length?'('+v.length+' zones valides)':'(aucune zone valide)';legende(bas,bas+e);
const m=z.createImageData(w,H);pts=[];for(let k=0;k<w*H;k++){const d=b.getUint16(8+k*4,true),ok=d>0&&b.getUint8(8+k*4+3)!==0;
const hors=$('em').value==='f'&&(d<bas||d>bas+e),t=pos(d,bas,bas+e)*255,col=ok&&!hors?couleur(t):[40,40,40];m.data[k*4]=col[0];m.data[k*4+1]=col[1];m.data[k*4+2]=col[2];m.data[k*4+3]=255;
if(ok){const ax=((k%w)-w/2+0.5)*Math.PI/180,ay=(Math.floor(k/w)-H/2+0.5)*Math.PI/180;pts.push([d*Math.tan(ax),d*Math.tan(ay),d,col])}}
z.putImageData(m,0,0);nuage()}}catch(e){}setTimeout(carte,100)}
function nuage(){const W=nc.width,Hh=nc.height;nx.fillStyle='#000';nx.fillRect(0,0,W,Hh);if(!pts||!pts.length){nx.fillStyle='#888';nx.font='14px system-ui';nx.fillText('aucun point valide',20,30);return}
const mz=(bas+haut)/2||1000,cy=Math.cos(rot.y),sy=Math.sin(rot.y),cx=Math.cos(rot.x),sx=Math.sin(rot.x),f=W*0.9*rot.z,q=[];
for(const p of pts){let X=p[0],Y=p[1],Z=p[2]-mz;let x1=X*cy+Z*sy,z1=-X*sy+Z*cy;let y2=Y*cx-z1*sx,z2=Y*sx+z1*cx;const zz=z2+mz*1.6;if(zz<=1)continue;q.push([W/2+x1*f/zz,Hh/2+y2*f/zz,zz,p[3]])}
q.sort((a,c)=>c[2]-a[2]);const r=Math.max(2,Math.min(6,W/90*rot.z));for(const p of q){nx.fillStyle='rgb('+p[3][0]+','+p[3][1]+','+p[3][2]+')';nx.fillRect(p[0]-r/2,p[1]-r/2,r,r)}
nx.fillStyle='#aaa';nx.font='12px system-ui';nx.fillText(pts.length+' points',8,Hh-8)}
let glisse=null;nc.onpointerdown=e=>{glisse=[e.clientX,e.clientY];nc.setPointerCapture(e.pointerId);nc.style.cursor='grabbing'};
nc.onpointermove=e=>{if(!glisse)return;rot.y+=(e.clientX-glisse[0])*0.01;rot.x+=(e.clientY-glisse[1])*0.01;rot.x=Math.max(-1.5,Math.min(1.5,rot.x));glisse=[e.clientX,e.clientY];nuage()};
nc.onpointerup=()=>{glisse=null;nc.style.cursor='grab'};nc.ondblclick=()=>{rot={y:0,x:0,z:1};nuage()};
nc.onwheel=e=>{e.preventDefault();rot.z=Math.max(0.3,Math.min(5,rot.z*(e.deltaY<0?1.1:0.9)));nuage()};
$('bp').onclick=async()=>{$('pm').textContent='...';try{$('pm').textContent=await(await fetch('/prendre',{method:'POST',headers:{'X-Scan3D':'1'}})).text()}catch(e){$('pm').textContent='récepteur arrêté'}};etat();carte();</script></body></html>"""
