#!/usr/bin/env python3
"""Ajoute au projet ST67W6X_Scan3D_Cam_DK (créé par
../test_wifi_67W61M1/demo_scan3d_camera/creer_projet_scan3d.py) :
  - le test de câblage lidar + IMU (firmware/capteurs_test.c) ;
  - si on donne le dossier du paquet ST X-CUBE-53L9A1, l'essai du lidar avec le
    driver ST (firmware/lidar/, en I2C sur D14/D15).

Usage :
  python3 ajouter_test_capteurs.py <projet ST67W6X_Scan3D_Cam_DK>
  python3 ajouter_test_capteurs.py <projet ST67W6X_Scan3D_Cam_DK> <STM32CubeExpansion_53L9A1_V1.1.0>
  python3 ajouter_test_capteurs.py <projet> <STM32CubeExpansion_53L9A1_V1.1.0> --i3c
     (lidar en I3C sur les mêmes fils D14/D15 ; débrancher le module caméra)

Au démarrage, la démo lance Capteurs_Test(), puis Lidar_Test(10) si le lidar est
ajouté, puis Scan3D_Start() comme avant. On peut relancer le script sans risque.
Les fichiers de ST sont copiés depuis ton paquet : ils ne sont pas redistribués ici.
"""
import pathlib, re, shutil, sys

ICI = pathlib.Path(__file__).resolve().parent
I3C = "--i3c" in sys.argv
sys.argv = [a for a in sys.argv if a != "--i3c"]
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
    for f in ("vl53l9_platform_n6.c", "vl53l9_device.c", "lidar_test.c", "lidar_test.h", "bus_i3c1.c", "bus_i3c1.h"):
        copier(ICI / "firmware/lidar" / f)
    # bus du lidar : I2C par défaut, I3C avec --i3c (réglage écrit dans la copie de lidar_test.h)
    lt = app / "lidar_test.h"
    t = lt.read_text()
    t = t.replace("#ifndef LIDAR_BUS_I3C\n#define LIDAR_BUS_I3C      0\n",
                  "#ifndef LIDAR_BUS_I3C\n#define LIDAR_BUS_I3C      %d\n" % (1 if I3C else 0), 1)
    lt.write_text(t)
    print("bus du lidar :", "I3C" if I3C else "I2C")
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
    nos_c += ["vl53l9.c", "vl53l9_utils.c", "vl53l9_platform_n6.c", "vl53l9_device.c", "lidar_test.c", "bus_i3c1.c"]

# --- HAL I2C ---
t = conf.read_text()
if not re.search(r"^#define HAL_I2C_MODULE_ENABLED", t, re.M):
    t2, n = re.subn(r"/\*\s*#define HAL_I2C_MODULE_ENABLED\s*\*/", "#define HAL_I2C_MODULE_ENABLED", t)
    if n != 1:
        sys.exit(f"HAL_I2C_MODULE_ENABLED introuvable dans {conf}")
    conf.write_text(t2)
    print("modifié : stm32n6xx_hal_conf.h (HAL I2C activé)")
t = conf.read_text()
if xcube and not re.search(r"^#define HAL_I3C_MODULE_ENABLED", t, re.M):
    t2, n = re.subn(r"/\*\s*#define HAL_I3C_MODULE_ENABLED\s*\*/", "#define HAL_I3C_MODULE_ENABLED", t)
    if n != 1:
        sys.exit(f"HAL_I3C_MODULE_ENABLED introuvable dans {conf}")
    conf.write_text(t2)
    print("modifié : stm32n6xx_hal_conf.h (HAL I3C activé)")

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

# --- démo Wi-Fi : vraies trames du lidar à la place du capteur simulé ---
demo = app / "scan3d_demo.c"
if xcube and demo.exists():
    t = demo.read_text()
    if "Lidar_Flux_Lire" not in t:
        remplacements = [
            ('#include "lcd_status.h"\n', '#include "lcd_status.h"\n#include "lidar_test.h"\n'),
            # tâche capteur : lidar réel si Lidar_Test a réussi, sinon carte simulée comme avant
            ("""static void tache_capteur(void *arg)
{
  (void)arg;
  TickType_t wake = xTaskGetTickCount();
  for (;;)
  {
    xSemaphoreTake(mtx, portMAX_DELAY);
    build_frame(trame_capteur, trames_produites);""",
             """static volatile int lidar_reel;            /* 1 : trames du vrai lidar (Lidar_Flux_*) */
static uint8_t trame_lidar[FRAME_SIZE];    /* lue hors mutex (lecture I2C lente) */
static uint32_t lidar_erreurs;

static void tache_capteur_lidar(void)
{
  uint32_t echecs_suite = 0U;
  for (;;)
  {
    uint32_t cpt = 0U;
    int r = Lidar_Flux_Lire(&trame_lidar[HEADER_SIZE], SCAN_W, SCAN_H, &cpt);
    if (r != 0)
    {
      lidar_erreurs++;
      echecs_suite++;
      LogInfo("Scan3D: lecture lidar en echec (code %d, %lu echec(s) de suite)\\n", r, (unsigned long)echecs_suite);
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (echecs_suite != 0U) { LogInfo("Scan3D: lidar de nouveau OK\\n"); }
    echecs_suite = 0U;
    memcpy(trame_lidar, "S3DF", 4);
    xSemaphoreTake(mtx, portMAX_DELAY);
    put32(&trame_lidar[4], trames_produites);
    put32(&trame_lidar[8], HAL_GetTick());
    put16(&trame_lidar[12], SCAN_W);
    put16(&trame_lidar[14], SCAN_H);
    put32(&trame_lidar[16], PAYLOAD_SIZE);
    memcpy(trame_capteur, trame_lidar, FRAME_SIZE);
    trames_produites++;
    xSemaphoreGive(mtx);
    xTaskNotifyGive(h_reseau);            /* nouvelle trame disponible */
    if ((trames_produites % 100U) == 1U)
    {
      LogInfo("Scan3D: trame lidar %lu (compteur capteur %lu), centre %u\\n", (unsigned long)trames_produites,
              (unsigned long)cpt, (unsigned)(trame_lidar[HEADER_SIZE + ((SCAN_H / 2U) * SCAN_W + SCAN_W / 2U) * 4U] |
              (trame_lidar[HEADER_SIZE + ((SCAN_H / 2U) * SCAN_W + SCAN_W / 2U) * 4U + 1U] << 8)));
    }
    taskYIELD();
  }
}

static void tache_capteur(void *arg)
{
  (void)arg;
  if (lidar_reel != 0) { tache_capteur_lidar(); }
  TickType_t wake = xTaskGetTickCount();
  for (;;)
  {
    xSemaphoreTake(mtx, portMAX_DELAY);
    build_frame(trame_capteur, trames_produites);"""),
            # la tâche capteur appelle le driver : plus de pile
            ('xTaskCreate(tache_capteur, "s3d_capt", 2048U / 4U,', 'xTaskCreate(tache_capteur, "s3d_capt", 4096U / 4U,'),
            # lidar avant les tâches ; la caméra partage I2C1 avec le lidar : pas les deux à la fois
            ("""  mtx = xSemaphoreCreateMutex();
  if ((mtx == NULL) ||""", """  lidar_reel = (Lidar_Flux_Demarrer() == 0) ? 1 : 0;
  LogInfo("Scan3D: trames %s\\n", (lidar_reel != 0) ? "du VRAI lidar (camera desactivee : I2C1 partage)" : "SIMULEES (lidar absent ou en panne)");
  mtx = xSemaphoreCreateMutex();
  if ((mtx == NULL) ||"""),
            ("""#if SCAN3D_ECRAN
  Scan3D_CameraStart();
#endif""", """#if SCAN3D_ECRAN
  if ((lidar_reel == 0) || (LIDAR_BUS_I3C != 0)) { Scan3D_CameraStart(); }   /* en I3C, bus partagé avec la caméra */
#endif"""),
        ]
        for avant, apres in remplacements:
            if t.count(avant) != 1:
                sys.exit(f"scan3d_demo.c : passage introuvable (version de la démo ?) :\n{avant[:80]}")
            t = t.replace(avant, apres, 1)
        demo.write_text(t)
        print("modifié : scan3d_demo.c (vraies trames du lidar envoyées en Wi-Fi)")
    # mise à jour d'un projet déjà modifié : caméra + lidar ensemble en I3C
    t = demo.read_text()
    vieux = "  if (lidar_reel == 0) { Scan3D_CameraStart(); }\n"
    if vieux in t:
        t = t.replace(vieux, "  if ((lidar_reel == 0) || (LIDAR_BUS_I3C != 0)) { Scan3D_CameraStart(); }   /* en I3C, bus partagé avec la caméra */\n", 1)
        t = t.replace('"du VRAI lidar (camera desactivee : I2C1 partage)"', '(LIDAR_BUS_I3C != 0) ? "du VRAI lidar (I3C, camera sur le meme bus)" : "du VRAI lidar (camera desactivee : I2C1 partage)"', 1)
        demo.write_text(t)
        print("modifié : scan3d_demo.c (caméra et lidar ensemble en I3C)")

    # écran : nuage de points du vrai lidar à la place de la carte simulée
    t = demo.read_text()
    vieux = "        LcdStatus_FondProfondeur(&trame_ecran[HEADER_SIZE], SCAN_W, SCAN_H, ZONE_BYTES);\n"
    if ("Lidar_Ecran_Dessiner" not in t) and (t.count(vieux) == 1):
        t = t.replace(vieux, """        if (lidar_reel != 0)
        {
          static int efface;
          if (efface == 0) { memset(Scan3D_CameraFond(), 0, 800U * 480U * 2U); efface = 1; }
          Lidar_Ecran_Dessiner(Scan3D_CameraFond(), &trame_ecran[HEADER_SIZE], SCAN_W, SCAN_H, ZONE_BYTES);
        }
        else
        {
          LcdStatus_FondProfondeur(&trame_ecran[HEADER_SIZE], SCAN_W, SCAN_H, ZONE_BYTES);
        }
""", 1)
        t = t.replace("#define LCD_PERIOD_MS       250U", "#define LCD_PERIOD_MS       100U   /* 10 images/s : nuage du lidar */", 1)
        demo.write_text(t)
        print("modifié : scan3d_demo.c (nuage de points du lidar sur l'écran)")

    # la caméra s'initialise avant que le lidar ne lise en continu (IMX335_Init échouait sinon)
    t = demo.read_text()
    vieux = """static void tache_capteur_lidar(void)
{
  uint32_t echecs_suite = 0U;
"""
    if ("attente de la camera" not in t) and (t.count(vieux) == 1):
        t = t.replace(vieux, vieux + """  /* attente de la camera : son initialisation (IMX335_Init, ~200 écritures I2C) échouait
   * quand le lidar lisait déjà ses trames à 30/s ; 4 s au plus (caméra absente) */
  for (uint32_t i = 0U; (i < 40U) && (s3d_camera.branchee == 0U); i++) { vTaskDelay(pdMS_TO_TICKS(100)); }
  LogInfo("Scan3D: lidar en continu, camera %s\\n", (s3d_camera.branchee != 0U) ? "prete" : "absente");
""", 1)
        demo.write_text(t)
        print("modifié : scan3d_demo.c (le lidar attend la caméra)")

    t = demo.read_text()
    v = "    if ((trames_produites % 10U) == 1U)\n    {\n      LogInfo(\"Scan3D: trame lidar"
    if v in t:
        demo.write_text(t.replace(v, v.replace("% 10U", "% 100U"), 1))
        print("modifié : scan3d_demo.c (une ligne de log toutes les 100 trames lidar)")

    # écran : avec la caméra, carte de profondeur 2D du lidar en incrustation (couche de statut)
    t = demo.read_text()
    vieux = "        LcdStatus_Draw(&st, vue, reste);\n"
    if ("Lidar_Ecran_Incrustation" not in t) and (t.count(vieux) == 1):
        t = t.replace(vieux, vieux + """        if ((lidar_reel != 0) && (s3d_camera.branchee != 0U))
        {
          xSemaphoreTake(mtx, portMAX_DELAY);
          memcpy(trame_ecran, trame_capteur, FRAME_SIZE);
          xSemaphoreGive(mtx);
          Lidar_Ecran_Incrustation(NULL, &trame_ecran[HEADER_SIZE], SCAN_W, SCAN_H, ZONE_BYTES);
        }
""", 1)
        demo.write_text(t)
        print("modifié : scan3d_demo.c (incrustation 2D du lidar sur l'image caméra)")

# --- caméra : en I3C, l'IMX335 passe par le contrôleur I3C (I2C classique sur bus mixte) ---
cam = app / "scan3d_camera_imx335.c"
if xcube and cam.exists():
    t = cam.read_text()
    if "BusI3C1_I2C_Lire16" not in t:
        remplacements = [
            ('#include "imx335.h"\n', '#include "imx335.h"\n#include "lidar_test.h"\n#include "bus_i3c1.h"\n'),
            ("""  io.Init = BSP_I2C1_Init;
  io.DeInit = BSP_I2C1_DeInit;
  io.ReadReg = BSP_I2C1_ReadReg16;
  io.WriteReg = BSP_I2C1_WriteReg16;
""", """#if LIDAR_BUS_I3C && !BUS_I3C_SEPARE
  /* bus I3C partagé avec le lidar : l'IMX335 y reste en I2C classique */
  io.Init = BusI3C1_I2C_Init;
  io.DeInit = BusI3C1_I2C_DeInit;
  io.ReadReg = BusI3C1_I2C_Lire16;
  io.WriteReg = BusI3C1_I2C_Ecrire16;
#else
  io.Init = BSP_I2C1_Init;
  io.DeInit = BSP_I2C1_DeInit;
  io.ReadReg = BSP_I2C1_ReadReg16;
  io.WriteReg = BSP_I2C1_WriteReg16;
#endif
"""),
        ]
        for avant, apres in remplacements:
            if t.count(avant) != 1:
                sys.exit(f"scan3d_camera_imx335.c : passage introuvable :\n{avant[:80]}")
            t = t.replace(avant, apres, 1)
        cam.write_text(t)
        print("modifié : scan3d_camera_imx335.c (IMX335 sur le bus I3C partagé)")
    t = cam.read_text()
    vieux = "#if LIDAR_BUS_I3C\n  /* bus I3C partagé avec le lidar"
    if vieux in t:
        cam.write_text(t.replace(vieux, "#if LIDAR_BUS_I3C && !BUS_I3C_SEPARE\n  /* bus I3C partagé avec le lidar", 1))
        print("modifié : scan3d_camera_imx335.c (caméra sur l'I2C1 de ST si le lidar a son propre bus I3C2)")

# --- projet STM32CubeIDE ---
t = proj.read_text()
def lien(nom, uri):
    return (f"\t\t<link>\n\t\t\t<name>{nom}</name>\n\t\t\t<type>1</type>\n"
            f"\t\t\t<locationURI>{uri}</locationURI>\n\t\t</link>\n")
links = ""
for f in nos_c:
    if f"Appli/App/{f}<" not in t:
        links += lien(f"Application/User/Appli/App/{f}", f"PARENT-2-PROJECT_LOC/FSBL/Appli/App/{f}")
for f in ("i2c", "i2c_ex") + (("i3c",) if xcube else ()):
    n = f"stm32n6xx_hal_{f}.c"
    if f"/{n}<" not in t:
        links += lien(f"Drivers/STM32N6xx_HAL_Driver/{n}", f"PARENT-7-PROJECT_LOC/Drivers/STM32N6xx_HAL_Driver/Src/{n}")
if links:
    proj.write_text(t.replace("\t<linkedResources>\n", "\t<linkedResources>\n" + links, 1))
    print("modifié : .project")

print("\nFait. Dans STM32CubeIDE : clic droit sur le projet > Refresh, compiler, signer et flasher "
      "comme d'habitude. Résultats sur la console à 921600 bauds au démarrage.")
