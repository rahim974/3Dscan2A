@echo off
rem Lanceur du recepteur Scan3D pour Windows (double-clic).
rem Prealable : Python 3 (python.org), et le PC connecte au Wi-Fi "Scan3D-DK".
rem Code secret : celui de demo du depot (firmware\wifi_secrets_demo.h), sauf variable SCAN3D_SECRET.
cd /d "%~dp0"
start "" cmd /c "timeout /t 3 >nul & start http://127.0.0.1:8080"
set PY=python
where py >nul 2>nul && set PY=py -3
%PY% -u recepteur_scan3d.py 5002 --web
pause
