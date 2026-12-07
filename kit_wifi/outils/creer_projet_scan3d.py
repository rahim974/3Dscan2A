#!/usr/bin/env python3
"""Crée le projet STM32CubeIDE ST67W6X_Scan3D_Cam_DK (démo scanner 3D, version « caméra » :
découverte du PC avec code secret, image plein écran, bandeau et menus au bouton USER1).
Il coexiste avec le projet de la v7 (ST67W6X_Scan3D_DK), qui n'est pas modifié.

Prérequis : avoir cloné x-cube-st67w61 et lancé port_STM32N6570-DK.py
(le dossier ST67W6X_CLI_DK doit exister).

Usage (depuis n'importe où) :
    python3 creer_projet_scan3d.py <racine x-cube-st67w61> <wifi_secrets.h>

Le script :
  - copie ST67W6X_CLI_DK en ST67W6X_Scan3D_Cam_DK ;
  - récupère (git clone) le BSP LCD du STM32N6570-DK, le pilote RK050HR18, lcd.h et
    les polices ST, puis les copie dans FSBL/Appli/App avec firmware/*.c|h ;
  - ajoute les fichiers au projet Eclipse (.project), active LTDC/DMA2D/RIF dans la HAL ;
  - les framebuffers LCD sont en AXISRAM3-6 (0x34200000-0x3437B800), hors RAM du programme ;
  - lance la démo depuis main_app() (Scan3D_Start()).
wifi_secrets.h (SSID, mot de passe, code secret) n'est jamais versionné : voir
firmware/wifi_secrets_template.h.
"""
import pathlib, re, shutil, subprocess, sys

ICI = pathlib.Path(__file__).resolve().parent.parent   # dossier kit_wifi/
root = pathlib.Path(sys.argv[1]).resolve()
secrets = pathlib.Path(sys.argv[2]).resolve()
apps = root / "Projects/NUCLEO-N657X0-Q/Applications/ST67W6X"
src, dst = apps / "ST67W6X_CLI_DK", apps / "ST67W6X_Scan3D_Cam_DK"
if not src.exists():
    sys.exit(f"{src} introuvable : lancer d'abord port_STM32N6570-DK.py")
if dst.exists():
    sys.exit(f"{dst} existe déjà")
if not secrets.exists():
    sys.exit(f"{secrets} introuvable (copier firmware/wifi_secrets_template.h)")

# --- dépendances ST (licence BSD-3, téléchargées, non versionnées ici) ---------
ext = root / "_ext_scan3d"
ext.mkdir(exist_ok=True)
def clone(repo, sparse=None):
    d = ext / repo
    if not d.exists():
        cmd = ["git", "clone", "-q", "--depth", "1"]
        if sparse:
            cmd += ["--filter=blob:none", "--sparse"]
        subprocess.check_call(cmd + [f"https://github.com/STMicroelectronics/{repo}", str(d)])
        if sparse:
            subprocess.check_call(["git", "-C", str(d), "sparse-checkout", "set", *sparse])
    return d
bsp = clone("stm32n6570-dk-bsp")
rk = clone("stm32-rk050hr18")
common = clone("stm32-bsp-common")
fonts = clone("STM32CubeN6", ["Utilities/Fonts"]) / "Utilities/Fonts"

# --- caméra IMX335 : fichiers ST du projet de Seb, pris dans git (non versionnés ici) ---
REF_SEB = "origin/Note-de-Seb"
BASE_SEB = "firmware/camera_imx335"
def seb(chemin):
    r = subprocess.run(["git", "-C", str(ICI), "show", f"{REF_SEB}:{BASE_SEB}/{chemin}"], capture_output=True)
    if r.returncode != 0:
        sys.exit(f"{chemin} introuvable dans {REF_SEB} : faire git fetch origin Note-de-Seb")
    return r.stdout
_B, _I = "Drivers/BSP", "Middlewares/ST/STM32_ISP_Library"
CAM_C = [f"{_B}/Components/imx335/imx335.c", f"{_B}/Components/imx335/imx335_reg.c",
         f"{_B}/STM32N6570-DK/stm32n6570_discovery_bus.c",
         f"{_I}/isp/Src/isp_algo.c", f"{_I}/isp/Src/isp_core.c", f"{_I}/isp/Src/isp_services.c"]
CAM_H = [f"{_B}/Components/imx335/imx335.h", f"{_B}/Components/imx335/imx335_reg.h",
         f"{_B}/STM32N6570-DK/stm32n6570_discovery_bus.h", f"{_B}/STM32N6570-DK/isp_conf.h",
         "FSBL/Inc/imx335_E27_isp_param_conf.h"]
CAM_H += [f"{_I}/isp/Inc/{f}.h" for f in ("isp_algo", "isp_api", "isp_cmd_parser", "isp_core", "isp_platform", "isp_services", "isp_tool_com")]
CAM_H += [f"{_I}/evision/Inc/{f}.h" for f in ("evision-api-awb", "evision-api-st-ae", "evision-api-utils")]
CAM_LIB = [f"{_I}/evision/Lib/{f}.a" for f in ("libn6-evision-awb_gcc", "libn6-evision-st-ae_gcc")]
camera = {c.rsplit("/", 1)[1]: seb(c) for c in CAM_C + CAM_H + CAM_LIB}

shutil.copytree(src, dst, ignore=shutil.ignore_patterns("Release", "Debug"))
app = dst / "FSBL/Appli/App"
for f in (ICI / "firmware").iterdir():
    if f.suffix in (".c", ".h") and not f.name.startswith("wifi_secrets"):
        shutil.copy(f, app)
for nom, contenu in camera.items():
    (app / nom).write_bytes(contenu)
shutil.copy(secrets, app / "wifi_secrets.h")
_s = secrets.read_text()
if "ChangerCeCode2026" in _s:
    print("Attention : wifi_secrets.h garde le code secret du modèle, à changer.")
if "SCAN3D_SECRET" not in _s and "SCAN3D_PC_IP" not in _s:
    sys.exit("wifi_secrets.h : ajouter SCAN3D_SECRET (voir firmware/wifi_secrets_template.h)")
for f in ("stm32n6570_discovery_lcd.c", "stm32n6570_discovery_lcd.h", "stm32n6570_discovery_errno.h"):
    shutil.copy(bsp / f, app)
shutil.copy(rk / "rk050hr18.h", app)
shutil.copy(common / "lcd.h", app)
for f in ("fonts.h", "font24.c", "font20.c", "font16.c"):
    shutil.copy(fonts / f, app)

def patch(path, pairs):
    t = path.read_text()
    for old, new in pairs:
        if old not in t:
            sys.exit(f"Motif introuvable dans {path} :\n{old}")
        t = t.replace(old, new, 1)
    path.write_text(t)
    print("modifié :", path.relative_to(dst))

patch(app / "stm32n6570_discovery_lcd.h",
      [('#include "../Components/rk050hr18/rk050hr18.h"', '#include "rk050hr18.h"')])

patch(dst / "FSBL/Core/Inc/stm32n6xx_hal_conf.h", [
    ("/*#define HAL_DMA2D_MODULE_ENABLED   */", "#define HAL_DMA2D_MODULE_ENABLED"),
    ("/*#define HAL_LTDC_MODULE_ENABLED   */", "#define HAL_LTDC_MODULE_ENABLED"),
    ("/*#define HAL_RIF_MODULE_ENABLED   */", "#define HAL_RIF_MODULE_ENABLED"),
    ("/*#define HAL_DCMIPP_MODULE_ENABLED   */", "#define HAL_DCMIPP_MODULE_ENABLED"),
    ("/*#define HAL_I2C_MODULE_ENABLED   */", "#define HAL_I2C_MODULE_ENABLED"),
])

patch(app / "main_app.c", [
    ("/* USER CODE BEGIN Includes */\n", "/* USER CODE BEGIN Includes */\n#include \"scan3d_demo.h\"\n"),
    ("  /* USER CODE BEGIN main_app_1 */\n", "  /* USER CODE BEGIN main_app_1 */\n  /* Reset (IWDG, logiciel) : le module Wi-Fi peut être resté bloqué, le couper 200 ms */\n  HAL_GPIO_WritePin(CHIP_EN_GPIO_Port, CHIP_EN_Pin, GPIO_PIN_RESET);\n  vTaskDelay(pdMS_TO_TICKS(200));\n"),
    ("  /* USER CODE BEGIN main_app_3 */\n", "  /* USER CODE BEGIN main_app_3 */\n  Scan3D_Start();\n"),
])

# --- robustesse : port SPI du module Wi-Fi et boîte noire ---
# 1. HAL_SPI_ErrorCallback appelait Error_Handler() : IRQ coupées et boucle infinie, donc
#    toute la carte figée sans message à la moindre erreur SPI. On compte, et le pilote
#    voit son délai expirer.
# 2. Réception DMA dans un tampon aligné sur le cache, invalidé APRÈS le transfert, puis
#    recopié (les tampons du pilote viennent de pvPortMalloc, alignés sur 8 octets).
# 3. tx_dummy était sur la pile alors que la DMA le lit après le retour de la fonction.
sp = dst / "FSBL/ST67W6X/Target/spi_port.c"
patch(sp, [
    ("/* USER CODE BEGIN PV */\n", """/* USER CODE BEGIN PV */
#include "s3d_boite_noire.h"
#define S3D_RX_MAX 2048U
static uint8_t s3d_rx[S3D_RX_MAX] __attribute__((aligned(32)));
static uint8_t s3d_tx_zero[32] __attribute__((aligned(32)));
static void *s3d_rx_dest;
static uint32_t s3d_rx_len;
"""),
])
_t = sp.read_text()
_d = _t.index("int32_t spi_port_transfer_dma(")
_f, _g = _t[:_d], _t[_d:]
for old, new in [
    ("  SCB_CleanInvalidateDCache_by_Addr(rx_buf, len);\n", "  if (len > S3D_RX_MAX)\n  {\n    return -1;\n  }\n  s3d_rx_dest = rx_buf;\n  s3d_rx_len = len;\n  SCB_InvalidateDCache_by_Addr(s3d_rx, (int32_t)((len + 31U) & ~31U));\n"),
    ("HAL_SPI_TransmitReceive_DMA(&NCP_SPI_HANDLE, tx_buf, rx_buf, len)", "HAL_SPI_TransmitReceive_DMA(&NCP_SPI_HANDLE, tx_buf, s3d_rx, len)"),
    ("    uint8_t tx_dummy = 0;\n", "    SCB_CleanDCache_by_Addr(s3d_tx_zero, (int32_t)sizeof(s3d_tx_zero));\n"),
    ("HAL_SPI_TransmitReceive_DMA(&NCP_SPI_HANDLE, &tx_dummy, rx_buf, len)", "HAL_SPI_TransmitReceive_DMA(&NCP_SPI_HANDLE, s3d_tx_zero, s3d_rx, len)"),
    ("void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi)\n{\n  /* USER CODE BEGIN HAL_SPI_TxRxCpltCallback_1 */\n\n  /* USER CODE END HAL_SPI_TxRxCpltCallback_1 */\n  if (hspi == &NCP_SPI_HANDLE)\n  {\n    spi_port_transaction_complete_cb();", "void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *hspi)\n{\n  /* USER CODE BEGIN HAL_SPI_TxRxCpltCallback_1 */\n\n  /* USER CODE END HAL_SPI_TxRxCpltCallback_1 */\n  if (hspi == &NCP_SPI_HANDLE)\n  {\n    if (s3d_rx_dest != NULL)\n    {\n      SCB_InvalidateDCache_by_Addr(s3d_rx, (int32_t)((s3d_rx_len + 31U) & ~31U));\n      (void)spi_port_memcpy(s3d_rx_dest, s3d_rx, s3d_rx_len);\n      s3d_rx_dest = NULL;\n    }\n    spi_port_transaction_complete_cb();"),
    ("    Error_Handler();\n", "    s3d_rx_dest = NULL;\n    s3d_spi_erreurs++;\n    s3d_spi_dernier_code = hspi->ErrorCode;\n"),
]:
    if _g.count(old) != 1:
        sys.exit(f"spi_port.c : motif attendu une fois, vu {_g.count(old)} : {old}")
    _g = _g.replace(old, new)
sp.write_text(_f + _g)

it = dst / "FSBL/Core/Src/stm32n6xx_it.c"
patch(it, [("/* USER CODE BEGIN Includes */\n", "/* USER CODE BEGIN Includes */\n#include \"s3d_boite_noire.h\"\n")] + [
    (f"  /* USER CODE BEGIN {n}_IRQn 0 */\n", f"  /* USER CODE BEGIN {n}_IRQn 0 */\n  s3d_faute({c}, SCB->CFSR, SCB->BFAR);\n")
    for n, c in (("HardFault", "S3D_HARDFAULT"), ("MemoryManagement", "S3D_MEMMANAGE"), ("BusFault", "S3D_BUSFAULT"),
                 ("UsageFault", "S3D_USAGEFAULT"), ("SecureFault", "S3D_SECUREFAULT"))])
patch(dst / "FSBL/Core/Src/main.c", [
    ("/* USER CODE BEGIN Includes */\n", "/* USER CODE BEGIN Includes */\n#include \"s3d_boite_noire.h\"\n"),
    ("  /* USER CODE BEGIN Error_Handler_Debug */\n", "  /* USER CODE BEGIN Error_Handler_Debug */\n  s3d_faute(S3D_ERROR_HANDLER, 0U, (uint32_t)__builtin_return_address(0));\n"),
])
patch(dst / "FSBL/Core/Inc/FreeRTOSConfig.h", [
    ("#define configASSERT( x ) if (!(x)) {(void)taskDISABLE_INTERRUPTS(); for( ;; ){}}",
     "extern void s3d_faute(uint32_t code, uint32_t valeur, uint32_t adresse);\n"
     "#define configASSERT( x ) if (!(x)) { s3d_faute(6U, __LINE__, (uint32_t)__builtin_return_address(0)); }"),
])

links = ""
for f in ("scan3d_demo.c", "lcd_status.c", "s3d_decouverte.c", "scan3d_camera_imx335.c", "s3d_boite_noire.c",
          *[c.rsplit("/", 1)[1] for c in CAM_C], "stm32n6570_discovery_lcd.c", "font24.c", "font20.c", "font16.c"):
    links += (f"\t\t<link>\n\t\t\t<name>Application/User/Appli/App/{f}</name>\n\t\t\t<type>1</type>\n"
              f"\t\t\t<locationURI>PARENT-2-PROJECT_LOC/FSBL/Appli/App/{f}</locationURI>\n\t\t</link>\n")
for f in ("ltdc", "ltdc_ex", "dma2d", "rif", "dcmipp", "i2c", "i2c_ex"):
    n = f"stm32n6xx_hal_{f}.c"
    links += (f"\t\t<link>\n\t\t\t<name>Drivers/STM32N6xx_HAL_Driver/{n}</name>\n\t\t\t<type>1</type>\n"
              f"\t\t\t<locationURI>PARENT-7-PROJECT_LOC/Drivers/STM32N6xx_HAL_Driver/Src/{n}</locationURI>\n\t\t</link>\n")
patch(dst / "STM32CubeIDE/FSBL/.project", [
    ("<name>ST67W6X_CLI_FSBL</name>", "<name>ST67W6X_Scan3D_Cam_FSBL</name>"),
    ("\t<linkedResources>\n", "\t<linkedResources>\n" + links),
])

# Bibliothèques ISP evision de ST : options -L et -l de l'éditeur de liens (Debug et Release)
cproj = dst / "STM32CubeIDE/FSBL/.cproject"
_t, _n = cproj.read_text(), 0
_sc = "com.st.stm32cube.ide.mcu.gnu.managedbuild.tool.c.linker.option"
for _m in reversed(list(re.finditer(r'<option id="' + re.escape(_sc) + r'\.script\.[^>]*/>', _t))):
    _n += 1
    _libs = "".join(f'<listOptionValue builtIn="false" value=":{c.rsplit("/", 1)[1]}"/>' for c in CAM_LIB)
    _t = (_t[:_m.end()] +
          f'<option id="{_sc}.directories.77000{_n}" superClass="{_sc}.directories" valueType="libPaths">'
          '<listOptionValue builtIn="false" value="../../../FSBL/Appli/App"/></option>'
          f'<option id="{_sc}.libraries.77100{_n}" superClass="{_sc}.libraries" valueType="libs">{_libs}</option>' +
          _t[_m.end():])
if _n == 0:
    sys.exit("Éditeur de liens introuvable dans .cproject")
cproj.write_text(_t)

print(f"\nProjet prêt : {dst}\nCompiler le projet Eclipse STM32CubeIDE/FSBL (nom ST67W6X_Scan3D_Cam_FSBL), "
      "puis signer et flasher comme ST67W6X_CLI_DK.")
