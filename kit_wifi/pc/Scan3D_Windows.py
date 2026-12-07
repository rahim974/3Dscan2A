"""Lanceur du récepteur Scan3D pour Windows : double-clic sur ce fichier.

Remplace l'ancien Scan3D.bat, que Windows bloquait comme une menace.
Préalable : Python 3 (python.org), et le PC connecté au Wi-Fi « Scan3D-DK ».
Code secret : celui de démo du dépôt (firmware/wifi_secrets_demo.h), sauf variable SCAN3D_SECRET.
Marche aussi sur Mac : python3 Scan3D_Windows.py
"""
import os
import subprocess
import sys
import threading
import webbrowser

ICI = os.path.dirname(os.path.abspath(__file__))
threading.Timer(3, lambda: webbrowser.open("http://127.0.0.1:8080")).start()
try:
    subprocess.call([sys.executable, "-u", os.path.join(ICI, "recepteur_scan3d.py"), "5002", "--web"], cwd=ICI)
except KeyboardInterrupt:
    pass
input("\nRécepteur arrêté. Appuyer sur Entrée pour fermer cette fenêtre.")
