#!/usr/bin/env python3
"""Ajoute au projet ST67W6X_Scan3D_Cam_DK (créé par
../test_wifi_67W61M1/demo_scan3d_camera/creer_projet_scan3d.py) :
  - le test de câblage lidar + IMU (firmware/capteurs_test.c) ;
  - si on donne le dossier du paquet ST X-CUBE-53L9A1, l'essai du lidar avec le
    driver ST (firmware/lidar/, en I2C sur D14/D15).

Usage :
  python3 ajouter_test_capteurs.py <projet ST67W6X_Scan3D_Cam_DK>
  python3 ajouter_test_capteurs.py <projet ST67W6X_Scan3D_Cam_DK> <STM32CubeExpansion_53L9A1_V1.1.0>

Au démarrage, la démo lance Capteurs_Test(), puis Lidar_Test(10) si le lidar est
ajouté, puis Scan3D_Start() comme avant. On peut relancer le script sans risque.
Les fichiers de ST sont copiés depuis ton paquet : ils ne sont pas redistribués ici.
"""
import pathlib, re, shutil, sys

ICI = pathlib.Path(__file__).resolve().parent
if len(sys.argv) not in (2, 3):
    sys.exit(__doc__)
dst = pathlib.Path(sys.argv[1]).resolve()
xcube = pathlib.Path(sys.argv[2]).resolve() if len(sys.argv) == 3 else None
app = dst / "FSBL/Appli/App"
conf = dst / "FSBL/Core/Inc/stm32n6xx_hal_conf.h"
mainapp = app / "main_app.c"
proj = dst / "STM32CubeIDE/FSBL/.project"
for p in (app, conf, mainapp, proj):
    if not p.exists():
        sys.exit(f"Introuvable : {p}\nDonner le dossier du projet ST67W6X_Scan3D_Cam_DK.")

def copier(src, nom=None):
    shutil.copy(src, app / (nom or src.name))
    print("copié :", nom or src.name)

# --- fichiers ---
nos_c = ["bus_i2c1.c", "capteurs_test.c"]
for f in ("bus_i2c1.c", "bus_i2c1.h", "capteurs_test.c", "capteurs_test.h"):
    copier(ICI / "firmware" / f)

if xcube:
    st = {
        "Drivers/BSP/Components/vl53l9": ["vl53l9.c", "vl53l9.h", "vl53l9_platform.h", "vl53l9_reg.h", "vl53l9_patch.h"],
        "Utilities/vl53l9-common": ["vl53l9_interface.h"],
        "Utilities/vl53l9-common/vl53l9": ["vl53l9_device.h", "vl53l9_utils.c", "vl53l9_utils.h"],
    }
    for d, fichiers in st.items():
        for f in fichiers:
            src = xcube / d / f
            if not src.exists():
                sys.exit(f"Introuvable dans le paquet ST : {src}")
            copier(src)
    for f in ("vl53l9_platform_n6.c", "vl53l9_device.c", "lidar_test.c", "lidar_test.h"):
        copier(ICI / "firmware/lidar" / f)
    # En I2C à 100 kHz et horloge AP_CLK fournie par le kit, les délais du driver ST
    # (écrits pour l'I3C) sont trop courts pour le démarrage : on les allonge dans la copie.
    drv = app / "vl53l9.c"
    s = drv.read_text()
    for avant, apres in (("_wait_for_state(p_dev, FSM_STATE_READY_TO_BOOT, 4)", "_wait_for_state(p_dev, FSM_STATE_READY_TO_BOOT, 100)"),
                         ("_write_cmd(p_dev, COMMAND_BOOT, 71)", "_write_cmd(p_dev, COMMAND_BOOT, 2000)"),
                         ("_wait_for_state(p_dev, FSM_STATE_STANDBY, 4)", "_wait_for_state(p_dev, FSM_STATE_STANDBY, 500)")):
        if avant in s:
            s = s.replace(avant, apres, 1)
        elif apres not in s:
            sys.exit(f"vl53l9.c : {avant} introuvable (version du paquet ST ?)")
    drv.write_text(s)
    print("modifié : vl53l9.c (délais de démarrage allongés)")
    nos_c += ["vl53l9.c", "vl53l9_utils.c", "vl53l9_platform_n6.c", "vl53l9_device.c", "lidar_test.c"]

# --- HAL I2C ---
t = conf.read_text()
if not re.search(r"^#define HAL_I2C_MODULE_ENABLED", t, re.M):
    t2, n = re.subn(r"/\*\s*#define HAL_I2C_MODULE_ENABLED\s*\*/", "#define HAL_I2C_MODULE_ENABLED", t)
    if n != 1:
        sys.exit(f"HAL_I2C_MODULE_ENABLED introuvable dans {conf}")
    conf.write_text(t2)
    print("modifié : stm32n6xx_hal_conf.h (HAL I2C activé)")

# --- appels au démarrage ---
t = mainapp.read_text()
if "Scan3D_Start();" not in t:
    sys.exit("Scan3D_Start(); introuvable dans main_app.c : lancer d'abord creer_projet_scan3d.py")
if "Capteurs_Test()" not in t:
    t = t.replace('#include "scan3d_demo.h"\n', '#include "scan3d_demo.h"\n#include "capteurs_test.h"\n', 1)
    t = t.replace("  Scan3D_Start();\n", "  (void)Capteurs_Test();\n  Scan3D_Start();\n", 1)
    print("modifié : main_app.c (Capteurs_Test())")
if xcube and "Lidar_Test(" not in t:
    t = t.replace('#include "capteurs_test.h"\n', '#include "capteurs_test.h"\n#include "lidar_test.h"\n', 1)
    t = t.replace("  (void)Capteurs_Test();\n", "  (void)Capteurs_Test();\n  (void)Lidar_Test(10U);\n", 1)
    print("modifié : main_app.c (Lidar_Test(10))")
mainapp.write_text(t)

# --- projet STM32CubeIDE ---
t = proj.read_text()
def lien(nom, uri):
    return (f"\t\t<link>\n\t\t\t<name>{nom}</name>\n\t\t\t<type>1</type>\n"
            f"\t\t\t<locationURI>{uri}</locationURI>\n\t\t</link>\n")
links = ""
for f in nos_c:
    if f"Appli/App/{f}<" not in t:
        links += lien(f"Application/User/Appli/App/{f}", f"PARENT-2-PROJECT_LOC/FSBL/Appli/App/{f}")
for f in ("i2c", "i2c_ex"):
    n = f"stm32n6xx_hal_{f}.c"
    if f"/{n}<" not in t:
        links += lien(f"Drivers/STM32N6xx_HAL_Driver/{n}", f"PARENT-7-PROJECT_LOC/Drivers/STM32N6xx_HAL_Driver/Src/{n}")
if links:
    proj.write_text(t.replace("\t<linkedResources>\n", "\t<linkedResources>\n" + links, 1))
    print("modifié : .project")

print("\nFait. Dans STM32CubeIDE : clic droit sur le projet > Refresh, compiler, signer et flasher "
      "comme d'habitude. Résultats sur la console à 921600 bauds au démarrage.")
