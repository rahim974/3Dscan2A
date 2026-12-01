#!/usr/bin/env python3
"""Nuage de points coloré à partir d'UNE photo et de sa profondeur devinée par l'IA.

Usage : python3 nuage.py photo.png photo_profondeur.bin sortie   ->  sortie.ply et sortie.html
(le .bin vient de profondeur_photo.swift ; numpy et Pillow requis)

La profondeur de Depth Anything est relative et inverse (1 = proche). Pour en faire un relief il
faut deux hypothèses ARBITRAIRES : le rapport entre le point le plus loin et le plus proche
(LOIN) et le champ de vue horizontal de la caméra (CHAMP). Le relief est donc déformé et sans mm.
"""
import sys, math, base64, pathlib
import numpy as np
from PIL import Image

LOIN, CHAMP = 2.5, 60.0
photo, brut, sortie = sys.argv[1:4]
d = pathlib.Path(brut).read_bytes()
w, h = np.frombuffer(d, "<u4", 2)
v = np.frombuffer(d, "<f4", int(w) * int(h), 8).reshape(int(h), int(w))
v = (v - v.min()) / max(float(v.max() - v.min()), 1e-6)
z = 1.0 / (1.0 / LOIN + v * (1.0 - 1.0 / LOIN))            # 1 (proche) à LOIN
rgb = np.asarray(Image.open(photo).convert("RGB").resize((int(w), int(h)), Image.LANCZOS))
f = (w / 2) / math.tan(math.radians(CHAMP / 2))
x, y = np.meshgrid(np.arange(w) - (w - 1) / 2, np.arange(h) - (h - 1) / 2)
# Les bords d'objets donnent des points « volants » entre l'objet et le fond : on les retire
gy, gx = np.gradient(z)
garde = np.hypot(gx, gy) < 0.03
P = np.stack([x * z / f, -y * z / f, -z], -1)[garde].astype("<f4")
C = rgb[garde]
P -= (P.min(0) + P.max(0)) / 2
P *= 2.0 / float(np.abs(P).max() * 2)

with open(sortie + ".ply", "wb") as g:
    g.write((f"ply\nformat binary_little_endian 1.0\ncomment relief relatif, sans echelle\nelement vertex {len(P)}\n"
             "property float x\nproperty float y\nproperty float z\nproperty uchar red\nproperty uchar green\n"
             "property uchar blue\nend_header\n").encode())
    t = np.empty(len(P), dtype=[("p", "<f4", 3), ("c", "u1", 3)])
    t["p"], t["c"] = P, C
    g.write(t.tobytes())

PAGE = """<!doctype html><html lang="fr"><head><meta charset="utf-8"><title>Relief d'une photo</title>
<meta name="viewport" content="width=device-width,initial-scale=1"><style>
html,body{margin:0;height:100%;background:#14191f;color:#e6edf3;font:14px system-ui,sans-serif;overflow:hidden}
canvas{width:100%;height:100%;display:block;cursor:grab;touch-action:none}#t{position:fixed;left:16px;top:12px;max-width:70ch;pointer-events:none;text-shadow:0 1px 3px #000}</style></head>
<body><canvas id="c"></canvas><div id="t"><b>Relief deviné à partir d'une seule photo</b><br>Glisser pour tourner, molette pour zoomer. Sans échelle (pas de mm), un seul côté visible.</div><script>
const b=s=>Uint8Array.from(atob(s),c=>c.charCodeAt(0)),P=new Float32Array(b("@P@").buffer),C=b("@C@"),N=P.length/3;
const c=document.getElementById('c'),g=c.getContext('webgl');
const sh=(t,s)=>{const o=g.createShader(t);g.shaderSource(o,s);g.compileShader(o);return o},p=g.createProgram();
g.attachShader(p,sh(g.VERTEX_SHADER,'attribute vec3 a;attribute vec3 k;uniform vec2 r;uniform float d,q,s;varying vec3 v;void main(){float cy=cos(r.x),sy=sin(r.x),cx=cos(r.y),sx=sin(r.y);vec3 o=vec3(a.x*cy+a.z*sy,a.y,-a.x*sy+a.z*cy);o=vec3(o.x,o.y*cx-o.z*sx,o.y*sx+o.z*cx);float w=d-o.z;gl_Position=vec4(o.x*1.9/q,o.y*1.9,(w-d)*0.3,w);gl_PointSize=s/w;v=k;}'));
g.attachShader(p,sh(g.FRAGMENT_SHADER,'precision mediump float;varying vec3 v;void main(){gl_FragColor=vec4(v,1.);}'));g.linkProgram(p);g.useProgram(p);
const at=(n,d,k,t,z)=>{g.bindBuffer(g.ARRAY_BUFFER,g.createBuffer());g.bufferData(g.ARRAY_BUFFER,d,g.STATIC_DRAW);const l=g.getAttribLocation(p,n);g.enableVertexAttribArray(l);g.vertexAttribPointer(l,k,t,z,0,0)};
at('a',P,3,g.FLOAT,false);at('k',C,3,g.UNSIGNED_BYTE,true);g.enable(g.DEPTH_TEST);const u=n=>g.getUniformLocation(p,n);
let r=[0.35,0.2],d=2.6,m=null,auto=true,t0=performance.now();
function dessine(t){if(auto)r[0]=0.5*Math.sin((t-t0)/2500);const e=devicePixelRatio||1,W=c.clientWidth*e,H=c.clientHeight*e;if(c.width!==W||c.height!==H){c.width=W;c.height=H}
g.viewport(0,0,W,H);g.clearColor(.078,.098,.122,1);g.clear(g.COLOR_BUFFER_BIT|g.DEPTH_BUFFER_BIT);g.uniform2f(u('r'),r[0],r[1]);g.uniform1f(u('d'),d);g.uniform1f(u('q'),W/H);g.uniform1f(u('s'),H/130);g.drawArrays(g.POINTS,0,N);requestAnimationFrame(dessine)}
c.onpointerdown=e=>{m=[e.clientX,e.clientY];auto=false;c.setPointerCapture(e.pointerId)};c.onpointerup=()=>m=null;
c.onpointermove=e=>{if(!m)return;r[0]+=(e.clientX-m[0])/200;r[1]+=(e.clientY-m[1])/200;m=[e.clientX,e.clientY]};
c.addEventListener('wheel',e=>{e.preventDefault();d=Math.max(1.3,Math.min(6,d*Math.exp(e.deltaY/800)))},{passive:false});requestAnimationFrame(dessine);
</script></body></html>"""
b64 = lambda a: base64.b64encode(a.tobytes()).decode()
pathlib.Path(sortie + ".html").write_text(PAGE.replace("@P@", b64(P)).replace("@C@", b64(np.ascontiguousarray(C))), encoding="utf-8")
print(f"{len(P)} points sur {int(w) * int(h)} : {sortie}.ply et {sortie}.html")
