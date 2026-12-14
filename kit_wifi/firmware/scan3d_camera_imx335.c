/**
  * Caméra IMX335 du STM32N6570-DK, branchée sur la démo (prise : scan3d_camera.h).
  *
  * Adapté de firmware/camera_imx335 (branche Note-de-Seb, commit 1016418 : camera_source.c
  * et HAL_DCMIPP_MspInit). Ce qui change par rapport au code de Seb :
  *  - une tâche FreeRTOS (priorité 14) remplace la boucle while (1) ;
  *  - aucune erreur ne bloque la carte (pas d'Error_Handler) : la caméra reste « non
  *    branchee », le fond simulé et le Wi-Fi continuent ;
  *  - horloges recalculées : PLL1 = 1600 MHz ici (1200 MHz chez Seb) ;
  *  - seul le pipe 1 (image en continu à 0x34200000) est repris. La photo figée (pipe 2) ne
  *    l'est pas : son tampon 0x342E0000 chevauche la couche de statut de l'écran ;
  *  - interruptions CSI/DCMIPP à la priorité 8 (7 chez Seb).
  */
#include <inttypes.h>
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "logging.h"
#include "scan3d_camera.h"
#include "stm32n6570_discovery_bus.h"
#include "imx335.h"
#include "lidar_test.h"
#include "bus_i3c1.h"
#include "isp_api.h"
#include "isp_services.h"
#include "shell.h"
#include <stdlib.h>
#include "imx335_E27_isp_param_conf.h"

#define CAM_ADRESSE        0x34U
#define CAM_W              800U
#define CAM_H              480U
#define CAM_PRIO           14U          /* entre l'écran (12) et le capteur simulé (18) */
#define CAM_PILE           8192U        /* octets : algorithmes ISP en virgule flottante */
#define CAM_IRQ_PRIO       8U
/* Sens de l'image. Caméra tournée à l'opposé de l'écran : aucun miroir (Seb : IMX335_MIRROR,
 * caméra du côté de l'écran). Tête en bas : IMX335_MIRROR_FLIP. */
#define CAM_SENS           IMX335_MIRROR_FLIP_NONE

/* Facteurs de réduction 2592x1944 -> 800x480 (repris de Seb) */
#define DIV_FACTOR(SRC, DST) (((uint32_t)((1024U * (DST)) / (SRC))) > 1023U ? 1023U : ((uint32_t)((1024U * (DST)) / (SRC))))
#define RATIO(SRC, DST)      ((uint32_t)(((float)(SRC) / (float)(DST)) * 8192.0f))

static DCMIPP_HandleTypeDef hdcmipp;
static ISP_HandleTypeDef hisp;
static IMX335_Object_t capteur;
static volatile int32_t isp_gain, isp_expo;
/* Photo : tampon en AXISRAM1 (RAM du programme), aligné sur le cache */
enum { PHOTO_LIBRE, PHOTO_DEMANDEE, PHOTO_CAPTURE, PHOTO_FINIE, PHOTO_PRETE };
static volatile uint32_t photo_etat = PHOTO_LIBRE;
static uint32_t photo_t0;
static uint8_t photo[S3D_PHOTO_OCTETS] __attribute__((aligned(32)));
_Static_assert((S3D_PHOTO_OCTETS % 32U) == 0U, "photo : taille multiple d'une ligne de cache");

/* Réglages demandés par la console, appliqués par la tâche caméra (-1 = rien) */
static volatile int32_t dem_sens = -1, dem_bayer = -1, dem_awb = -1;

#define ESSAI(appel, quoi)  do { int32_t e_ = (int32_t)(appel); if (e_ != 0) { \
  LogError("Camera: %s a échoué (%" PRIi32 ")\n", (quoi), e_); return -1; } } while (0)

/* --------------------------- Matériel (MSP DCMIPP) ---------------------------- */
void HAL_DCMIPP_MspInit(DCMIPP_HandleTypeDef *h)
{
  RCC_PeriphCLKInitTypeDef clk = {0};
  RIMC_MasterConfig_t rimc = {0};
  if (h->Instance != DCMIPP) return;

  /* PLL1 = 1600 MHz : DCMIPP 1600/6 = 267 MHz, CSI 1600/80 = 20 MHz */
  clk.PeriphClockSelection = RCC_PERIPHCLK_DCMIPP;
  clk.DcmippClockSelection = RCC_DCMIPPCLKSOURCE_IC17;
  clk.ICSelection[RCC_IC17].ClockSelection = RCC_ICCLKSOURCE_PLL1;
  clk.ICSelection[RCC_IC17].ClockDivider = 6;
  if (HAL_RCCEx_PeriphCLKConfig(&clk) != HAL_OK) LogError("Camera: horloge DCMIPP\n");
  clk.PeriphClockSelection = RCC_PERIPHCLK_CSI;
  clk.ICSelection[RCC_IC18].ClockSelection = RCC_ICCLKSOURCE_PLL1;
  clk.ICSelection[RCC_IC18].ClockDivider = 80;
  if (HAL_RCCEx_PeriphCLKConfig(&clk) != HAL_OK) LogError("Camera: horloge CSI\n");

  __HAL_RCC_DCMIPP_CLK_ENABLE();
  __HAL_RCC_DCMIPP_FORCE_RESET();
  __HAL_RCC_DCMIPP_RELEASE_RESET();
  __HAL_RCC_CSI_CLK_ENABLE();
  __HAL_RCC_CSI_FORCE_RESET();
  __HAL_RCC_CSI_RELEASE_RESET();

  /* Maître AXI sécurisé/privilégié, comme le LTDC (framebuffer en 0x34xxxxxx) */
  __HAL_RCC_RIFSC_CLK_ENABLE();
  rimc.MasterCID = RIF_CID_1;
  rimc.SecPriv = RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV;
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_DCMIPP, &rimc);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_DCMIPP, RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);

  HAL_NVIC_SetPriority(DCMIPP_IRQn, CAM_IRQ_PRIO, 0);
  HAL_NVIC_EnableIRQ(DCMIPP_IRQn);
  HAL_NVIC_SetPriority(CSI_IRQn, CAM_IRQ_PRIO, 0);
  HAL_NVIC_EnableIRQ(CSI_IRQn);
}

void CSI_IRQHandler(void)    { HAL_DCMIPP_CSI_IRQHandler(&hdcmipp); }
void DCMIPP_IRQHandler(void) { HAL_DCMIPP_IRQHandler(&hdcmipp); }

/* Alimentation et reset du capteur : PC8 = NRST, PD2 = EN */
static void capteur_reset(void)
{
  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  g.Mode = GPIO_MODE_OUTPUT_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  g.Pin = GPIO_PIN_8;
  HAL_GPIO_Init(GPIOC, &g);
  g.Pin = GPIO_PIN_2;
  HAL_GPIO_Init(GPIOD, &g);
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_8, GPIO_PIN_SET);
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_2, GPIO_PIN_RESET);
  vTaskDelay(pdMS_TO_TICKS(200));
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_2, GPIO_PIN_SET);
  vTaskDelay(pdMS_TO_TICKS(5));
}

static int dcmipp_init(void)
{
  DCMIPP_PipeConfTypeDef pipe = {0};
  DCMIPP_CSI_PIPE_ConfTypeDef csi_pipe = {0};
  DCMIPP_CSI_ConfTypeDef csi = {0};
  DCMIPP_DownsizeTypeDef ds = {0};

  hdcmipp.Instance = DCMIPP;
  ESSAI(HAL_DCMIPP_Init(&hdcmipp), "HAL_DCMIPP_Init");

  csi.DataLaneMapping = DCMIPP_CSI_PHYSICAL_DATA_LANES;
  csi.NumberOfLanes = DCMIPP_CSI_TWO_DATA_LANES;
  csi.PHYBitrate = DCMIPP_CSI_PHY_BT_1600;
  ESSAI(HAL_DCMIPP_CSI_SetConfig(&hdcmipp, &csi), "CSI_SetConfig");
  ESSAI(HAL_DCMIPP_CSI_SetVCConfig(&hdcmipp, DCMIPP_VIRTUAL_CHANNEL0, DCMIPP_CSI_DT_BPP10), "CSI_SetVCConfig");

  csi_pipe.DataTypeMode = DCMIPP_DTMODE_DTIDA;
  csi_pipe.DataTypeIDA = DCMIPP_DT_RAW10;
  csi_pipe.DataTypeIDB = DCMIPP_DT_RAW10;
  ESSAI(HAL_DCMIPP_CSI_PIPE_SetConfig(&hdcmipp, DCMIPP_PIPE1, &csi_pipe), "CSI_PIPE_SetConfig");

  pipe.FrameRate = DCMIPP_FRAME_RATE_ALL;
  pipe.PixelPackerFormat = DCMIPP_PIXEL_PACKER_FORMAT_RGB565_1;
  pipe.PixelPipePitch = CAM_W * 2U;
  ESSAI(HAL_DCMIPP_PIPE_SetConfig(&hdcmipp, DCMIPP_PIPE1, &pipe), "PIPE_SetConfig");

  ds.HSize = CAM_W;
  ds.VSize = CAM_H;
  ds.HRatio = RATIO(IMX335_WIDTH, CAM_W);
  ds.VRatio = RATIO(IMX335_HEIGHT, CAM_H);
  ds.HDivFactor = DIV_FACTOR(IMX335_WIDTH, CAM_W);
  ds.VDivFactor = DIV_FACTOR(IMX335_HEIGHT, CAM_H);
  ESSAI(HAL_DCMIPP_PIPE_SetDownsizeConfig(&hdcmipp, DCMIPP_PIPE1, &ds), "SetDownsizeConfig");
  ESSAI(HAL_DCMIPP_PIPE_EnableDownsize(&hdcmipp, DCMIPP_PIPE1), "EnableDownsize");

  /* Pipe 2 : partage l'entrée (après ISP) du pipe 1, pour la photo figée (comme Seb, P03) */
  pipe.PixelPipePitch = S3D_PHOTO_W * 2U;
  ds.HSize = S3D_PHOTO_W;
  ds.VSize = S3D_PHOTO_H;
  ds.HRatio = RATIO(IMX335_WIDTH, S3D_PHOTO_W);
  ds.VRatio = RATIO(IMX335_HEIGHT, S3D_PHOTO_H);
  ds.HDivFactor = DIV_FACTOR(IMX335_WIDTH, S3D_PHOTO_W);
  ds.VDivFactor = DIV_FACTOR(IMX335_HEIGHT, S3D_PHOTO_H);
  ESSAI(HAL_DCMIPP_PIPE_CSI_EnableShare(&hdcmipp, DCMIPP_PIPE2), "pipe 2 EnableShare");
  ESSAI(HAL_DCMIPP_PIPE_SetConfig(&hdcmipp, DCMIPP_PIPE2, &pipe), "pipe 2 SetConfig");
  ESSAI(HAL_DCMIPP_PIPE_SetDownsizeConfig(&hdcmipp, DCMIPP_PIPE2, &ds), "pipe 2 Downsize");
  ESSAI(HAL_DCMIPP_PIPE_EnableDownsize(&hdcmipp, DCMIPP_PIPE2), "pipe 2 EnableDownsize");
  ESSAI(HAL_DCMIPP_PIPE_EnableGammaConversion(&hdcmipp, DCMIPP_PIPE2), "pipe 2 gamma");
  return 0;
}

static int capteur_init(void)
{
  IMX335_IO_t io = {0};
  uint32_t id = 0U;
  io.Address = CAM_ADRESSE;
#if LIDAR_BUS_I3C && !BUS_I3C_SEPARE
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
  io.GetTick = BSP_GetTick;
  ESSAI(IMX335_RegisterBusIO(&capteur, &io), "I2C1");
  ESSAI(IMX335_ReadID(&capteur, &id), "lecture de l'identifiant IMX335 (nappe branchée ?)");
  if (id != (uint32_t)IMX335_CHIP_ID)
  {
    LogError("Camera: identifiant 0x%" PRIx32 " inattendu\n", id);
    return -1;
  }
  ESSAI(IMX335_Init(&capteur, IMX335_R2592_1944, IMX335_RAW_RGGB10), "IMX335_Init");
  ESSAI(IMX335_SetFrequency(&capteur, IMX335_INCK_24MHZ), "IMX335_SetFrequency");
  ESSAI(IMX335_MirrorFlipConfig(&capteur, CAM_SENS), "IMX335_MirrorFlipConfig");
  return 0;
}

/* ------------------------------ Liens avec l'ISP ------------------------------ */
static ISP_StatusTypeDef isp_info(uint32_t i, ISP_SensorInfoTypeDef *s)
{
  (void)i;
  return (ISP_StatusTypeDef)IMX335_GetSensorInfo(&capteur, (IMX335_SensorInfo_t *)s);
}
static ISP_StatusTypeDef isp_set_gain(uint32_t i, int32_t g)
{
  (void)i;
  isp_gain = g;
  return (ISP_StatusTypeDef)IMX335_SetGain(&capteur, g);
}
static ISP_StatusTypeDef isp_get_gain(uint32_t i, int32_t *g) { (void)i; *g = isp_gain; return ISP_OK; }
static ISP_StatusTypeDef isp_set_expo(uint32_t i, int32_t e)
{
  (void)i;
  isp_expo = e;
  return (ISP_StatusTypeDef)IMX335_SetExposure(&capteur, e);
}
static ISP_StatusTypeDef isp_get_expo(uint32_t i, int32_t *e) { (void)i; *e = isp_expo; return ISP_OK; }

/* ------------------------------ Interruptions --------------------------------- */
void HAL_DCMIPP_PIPE_FrameEventCallback(DCMIPP_HandleTypeDef *h, uint32_t pipe)
{
  (void)h;
  if (pipe == DCMIPP_PIPE1) s3d_camera.images++;
  else if ((pipe == DCMIPP_PIPE2) && (photo_etat == PHOTO_CAPTURE)) photo_etat = PHOTO_FINIE;
}

void HAL_DCMIPP_PIPE_VsyncEventCallback(DCMIPP_HandleTypeDef *h, uint32_t pipe)
{
  (void)h;
  if (pipe == DCMIPP_PIPE1)
  {
    ISP_IncMainFrameId(&hisp);
    ISP_GatherStatistics(&hisp);
  }
}

void HAL_DCMIPP_PIPE_ErrorCallback(DCMIPP_HandleTypeDef *h, uint32_t pipe) { (void)h; (void)pipe; s3d_camera.perdues++; }
void HAL_DCMIPP_ErrorCallback(DCMIPP_HandleTypeDef *h) { (void)h; s3d_camera.erreurs++; }
void HAL_DCMIPP_CSI_LineErrorCallback(DCMIPP_HandleTypeDef *h, uint32_t lane) { (void)h; (void)lane; s3d_camera.erreurs++; }

/* ---------------------------------- Tâche ------------------------------------- */
static int camera_demarrer(void)
{
  ISP_AppliHelpersTypeDef aide = {0};

  capteur_reset();
  /* Le capteur d'abord : sans caméra, on n'allume ni le CSI ni le DCMIPP */
  if (capteur_init() != 0) return -1;
  if (dcmipp_init() != 0) return -1;

  aide.GetSensorInfo = isp_info;
  aide.SetSensorGain = isp_set_gain;
  aide.GetSensorGain = isp_get_gain;
  aide.SetSensorExposure = isp_set_expo;
  aide.GetSensorExposure = isp_get_expo;
  ESSAI(ISP_Init(&hisp, &hdcmipp, 0, &aide, ISP_IQParamCacheInit[0]), "ISP_Init");
  ESSAI(HAL_DCMIPP_CSI_PIPE_Start(&hdcmipp, DCMIPP_PIPE1, DCMIPP_VIRTUAL_CHANNEL0,
                                  (uint32_t)Scan3D_CameraFond(), DCMIPP_MODE_CONTINUOUS), "PIPE_Start");
  ESSAI(ISP_Start(&hisp), "ISP_Start");
  return 0;
}

/* Balance des blancs continue : l'algorithme de ST choisit un des 3 profils (2810, 4015,
 * 6650 K) et donne une teinte jaune quand la lumière est entre deux. Ici on interpole
 * gains et matrice entre profils voisins, au point où les moyennes R et B s'égalisent.
 * Mesures après dématriçage, donc après gains et avant matrice. Appel toutes les 500 ms. */
#define NB_PROFILS 3U
static uint32_t awb_continu = 1U;
static float awb_k = 1.0f;                     /* correction R et B par rapport au vert */
static float awb_pos = -1.0f;                  /* 0 = 2810 K, 1 = 4015 K, 2 = 6650 K */

static float interp(int32_t a, int32_t b, float f) { return (float)a + ((float)b - (float)a) * f; }

static void balance_continue(void)
{
  ISP_IQParamTypeDef *iq = ISP_SVC_IQParam_Get(&hisp);
  ISP_ISPGainTypeDef g = {0};
  ISP_ColorConvTypeDef cc = {0};
  ISP_SVC_StatStateTypeDef s = {0};

  if ((ISP_SVC_ISP_GetGain(&hisp, &g) != ISP_OK) || (ISP_SVC_Stats_GetLatest(&hisp, &s) != ISP_OK)) return;
  /* Trop sombre, saturé ou gains inconnus : mesure inutilisable, on garde le réglage */
  if ((g.ispGainR == 0U) || (g.ispGainB == 0U) || (s.down.averageR < 8U) || (s.down.averageB < 8U) ||
      (s.down.averageR > 230U) || (s.down.averageB > 230U)) return;

  /* On cherche gR/gB = (B/gB actuel) / (R/gR actuel), c'est-à-dire R = B après gains */
  float voulu = ((float)s.down.averageB / (float)g.ispGainB) / ((float)s.down.averageR / (float)g.ispGainR);
  float cible = 0.0f;
  for (uint32_t i = 0; i < (NB_PROFILS - 1U); i++)
  {
    float r0 = (float)iq->AWBAlgo.ispGainR[i] / (float)iq->AWBAlgo.ispGainB[i];
    float r1 = (float)iq->AWBAlgo.ispGainR[i + 1U] / (float)iq->AWBAlgo.ispGainB[i + 1U];
    if (voulu >= r0) cible = (float)i + ((voulu >= r1) ? 1.0f : ((voulu - r0) / (r1 - r0)));
  }
  awb_pos = (awb_pos < 0.0f) ? cible : (awb_pos + 0.2f * (cible - awb_pos));   /* lissage */

  /* Le vert restait 7 % au-dessus de R et B (blanc jaune-vert) : on monte R et B pour que les
   * trois moyennes s'égalisent, dans une plage bornée. */
  float k = awb_k * (float)s.down.averageG / (0.5f * ((float)s.down.averageR + (float)s.down.averageB));
  if (k < 0.85f) k = 0.85f;
  if (k > 1.20f) k = 1.20f;
  awb_k += 0.2f * (k - awb_k);

  uint32_t i = (awb_pos >= 1.0f) ? 1U : 0U;
  float f = awb_pos - (float)i;
  iq->AWBAlgo.enable = 0;
  g.enable = 1;
  g.ispGainR = (uint32_t)(awb_k * interp((int32_t)iq->AWBAlgo.ispGainR[i], (int32_t)iq->AWBAlgo.ispGainR[i + 1U], f));
  g.ispGainG = (uint32_t)interp((int32_t)iq->AWBAlgo.ispGainG[i], (int32_t)iq->AWBAlgo.ispGainG[i + 1U], f);
  g.ispGainB = (uint32_t)(awb_k * interp((int32_t)iq->AWBAlgo.ispGainB[i], (int32_t)iq->AWBAlgo.ispGainB[i + 1U], f));
  cc.enable = 1;
  for (uint32_t l = 0; l < 3U; l++)
  {
    for (uint32_t c = 0; c < 3U; c++)
    {
      cc.coeff[l][c] = (int32_t)interp(iq->AWBAlgo.coeff[i][l][c], iq->AWBAlgo.coeff[i + 1U][l][c], f);
    }
  }
  (void)ISP_SVC_ISP_SetGain(&hisp, &g);
  (void)ISP_SVC_ISP_SetColorConv(&hisp, &cc);
}

static void appliquer_reglages(void)
{
  ISP_IQParamTypeDef *iq = ISP_SVC_IQParam_Get(&hisp);
  if (dem_sens >= 0)
  {
    int32_t v = dem_sens; dem_sens = -1;
    LogInfo("Camera: sens %ld -> %ld\n", (long)v, (long)IMX335_MirrorFlipConfig(&capteur, (uint32_t)v));
  }
  if (dem_bayer >= 0)
  {
    int32_t v = dem_bayer; dem_bayer = -1;
    iq->demosaicing.type = (ISP_DemosTypeTypeDef)v;
    LogInfo("Camera: bayer %ld -> %ld\n", (long)v, (long)ISP_SVC_ISP_SetDemosaicing(&hisp, &iq->demosaicing));
  }
  if (dem_awb >= 0)
  {
    int32_t v = dem_awb; dem_awb = -1;
    ISP_StatusTypeDef r = ISP_OK;
    awb_continu = (v == 1) ? 1U : 0U;
    awb_pos = -1.0f;
    awb_k = 1.0f;
    if (v != 1) r = ISP_SetWBRefMode(&hisp, (v == 0) ? 1U : 0U, (uint32_t)v);
    LogInfo("Camera: balance des blancs %ld (1 continue, 0 auto ST, sinon K) -> %ld\n", (long)v, (long)r);
  }
}

/* ---------------------------------- Photo ------------------------------------- */
/* Compression JPEG par l'encodeur matériel du N6 (HAL JPEG, mode scrutation, sans DMA ni
 * interruption) : le pipe 2 donne du RGB565, converti ici en MCU YCbCr 4:2:0 (16x16 pixels,
 * 4 blocs Y + Cb + Cr = 384 octets), une rangée de 50 MCU à la fois. 800x600 -> ~60 Ko. */
#define JPG_QUALITE        75U
#define JPG_MCU_LIGNE      ((S3D_PHOTO_W / 16U) * 384U)       /* une rangée de MCU : 19200 o */
#define JPG_RANGEES        ((S3D_PHOTO_H + 15U) / 16U)          /* 38 (600 n'est pas multiple de 16) */
#define JPG_SORTIE_MAX     (160U * 1024U)
_Static_assert((S3D_PHOTO_W % 16U) == 0U, "largeur photo multiple de 16");
static JPEG_HandleTypeDef hjpeg;
static uint8_t jpg_mcu[JPG_MCU_LIGNE] __attribute__((aligned(32)));
static uint8_t jpg_sortie[JPG_SORTIE_MAX] __attribute__((aligned(32)));
static uint32_t jpg_taille, jpg_rangee, jpg_ok, jpg_init;
/* Source de l'encodage en cours : image RGB565 src (largeur src_w), échantillonnée d'un pixel
 * sur pas_x / pas_y, pour une image JPEG de l x h (h ramené à la dernière ligne si besoin). */
static struct { const uint16_t *src; uint32_t src_w, sw, sh, l, h, rangees; uint8_t *sortie; uint32_t max; } jc;
static volatile uint32_t jpg_actif = 1U;          /* commande console : s3d_jpeg 0|1 */
volatile uint32_t s3d_jpeg_ms, s3d_jpeg_octets;   /* dernière mesure (console) */

static inline uint8_t sat8(int32_t v) { return (uint8_t)((v < 0) ? 0 : ((v > 255) ? 255 : v)); }

/* Convertit la rangée de MCU r (lignes 16r à 16r+15) en YCbCr 4:2:0 dans jpg_mcu */
static void jpg_rangee_mcu(uint32_t r)
{
  for (uint32_t m = 0; m < (jc.l / 16U); m++)
  {
    uint8_t *mcu = &jpg_mcu[m * 384U];
    int32_t cb_acc[64] = {0}, cr_acc[64] = {0};
    for (uint32_t y = 0; y < 16U; y++)
    {
      uint32_t ly = (r * 16U) + y;
      if (ly >= jc.h) ly = jc.h - 1U;                   /* dernière rangée : on répète la ligne */
      const uint16_t *ligne = &jc.src[((ly * jc.sh) / jc.h) * jc.src_w];
      for (uint32_t x = 0; x < 16U; x++)
      {
        uint32_t p = ligne[(((m * 16U) + x) * jc.sw) / jc.l];
        int32_t R = (int32_t)(((p >> 11) & 31U) * 255U / 31U);
        int32_t G = (int32_t)(((p >> 5) & 63U) * 255U / 63U);
        int32_t B = (int32_t)((p & 31U) * 255U / 31U);
        uint32_t bloc = ((y >> 3) * 2U) + (x >> 3);     /* Y0 Y1 / Y2 Y3 */
        mcu[(bloc * 64U) + ((y & 7U) * 8U) + (x & 7U)] = sat8((77 * R + 150 * G + 29 * B + 128) >> 8);
        uint32_t c = ((y >> 1) * 8U) + (x >> 1);
        cb_acc[c] += ((-43 * R) - (85 * G) + (128 * B));
        cr_acc[c] += ((128 * R) - (107 * G) - (21 * B));
      }
    }
    for (uint32_t c = 0; c < 64U; c++)
    {
      mcu[256U + c] = sat8(((cb_acc[c] + 512) >> 10) + 128);    /* moyenne 2x2 puis /256 */
      mcu[320U + c] = sat8(((cr_acc[c] + 512) >> 10) + 128);
    }
  }
}

void HAL_JPEG_GetDataCallback(JPEG_HandleTypeDef *h, uint32_t n)
{
  (void)n;
  if (++jpg_rangee < jc.rangees)
  {
    jpg_rangee_mcu(jpg_rangee);
    HAL_JPEG_ConfigInputBuffer(h, jpg_mcu, (jc.l / 16U) * 384U);
  }
  else HAL_JPEG_ConfigInputBuffer(h, jpg_mcu, 0U);          /* fin des données */
}
void HAL_JPEG_DataReadyCallback(JPEG_HandleTypeDef *h, uint8_t *p, uint32_t n)
{
  (void)p;
  jpg_taille += n;
  if (jpg_taille >= jc.max)
  {
    jpg_ok = 0U;                       /* tampon plein : on vide la sortie au début, image perdue */
    jpg_taille = 0U;
  }
  HAL_JPEG_ConfigOutputBuffer(h, &jc.sortie[jpg_taille], jc.max - jpg_taille);
}
void HAL_JPEG_EncodeCpltCallback(JPEG_HandleTypeDef *h) { (void)h; }

/* Retourne 0 si l'image décrite par jc est compressée dans jc.sortie (jpg_taille octets) */
static int jpg_encoder(uint32_t qualite)
{
  if (jpg_init == 0U)
  {
    __HAL_RCC_JPEG_CLK_ENABLE();
    __HAL_RCC_JPEG_FORCE_RESET();
    __HAL_RCC_JPEG_RELEASE_RESET();
    hjpeg.Instance = JPEG;
    if (HAL_JPEG_Init(&hjpeg) != HAL_OK) { LogError("Camera: HAL_JPEG_Init a échoué\n"); return -1; }
    jpg_init = 1U;
  }
  JPEG_ConfTypeDef conf = {0};
  conf.ColorSpace = JPEG_YCBCR_COLORSPACE;
  conf.ChromaSubsampling = JPEG_420_SUBSAMPLING;
  conf.ImageWidth = jc.l;
  conf.ImageHeight = jc.h;
  conf.ImageQuality = qualite;
  if (HAL_JPEG_ConfigEncoding(&hjpeg, &conf) != HAL_OK) { LogError("Camera: JPEG ConfigEncoding\n"); return -1; }
  jc.rangees = (jc.h + 15U) / 16U;
  jpg_taille = 0U; jpg_rangee = 0U; jpg_ok = 1U;
  jpg_rangee_mcu(0U);
  HAL_StatusTypeDef r = HAL_JPEG_Encode(&hjpeg, jpg_mcu, (jc.l / 16U) * 384U, jc.sortie, jc.max, 2000U);
  if ((r != HAL_OK) || (jpg_ok == 0U) || (jpg_taille < 4U) || (jc.sortie[0] != 0xFFU) || (jc.sortie[1] != 0xD8U))
  {
    jpg_ok = 0U;
    LogError("Camera: encodage JPEG %lux%lu en échec (r=%d, ok=%lu, %lu o, err 0x%lx)\n", (unsigned long)jc.l, (unsigned long)jc.h, (int)r,
             (unsigned long)jpg_ok, (unsigned long)jpg_taille, (unsigned long)hjpeg.ErrorCode);
    (void)HAL_JPEG_Abort(&hjpeg);
    return -1;
  }
  return 0;
}

void Scan3D_PhotoDemander(void)
{
  if ((photo_etat == PHOTO_LIBRE) && (s3d_camera.branchee != 0U)) photo_etat = PHOTO_DEMANDEE;
}
static uint32_t photo_jpeg_ok, photo_jpeg_taille;
const uint8_t *Scan3D_PhotoPrete(uint32_t *taille, uint32_t *jpeg)
{
  if (photo_etat != PHOTO_PRETE) return NULL;
  if (photo_jpeg_ok != 0U) { *taille = photo_jpeg_taille; *jpeg = 1U; return jpg_sortie; }
  *taille = S3D_PHOTO_OCTETS; *jpeg = 0U; return photo;
}
void Scan3D_PhotoLiberer(void) { if (photo_etat == PHOTO_PRETE) photo_etat = PHOTO_LIBRE; }

static void photo_gerer(void)
{
  if (photo_etat == PHOTO_DEMANDEE)
  {
    SCB_CleanInvalidateDCache_by_Addr((void *)photo, (int32_t)sizeof(photo));
    photo_t0 = HAL_GetTick();
    photo_etat = PHOTO_CAPTURE;
    if (HAL_DCMIPP_CSI_PIPE_Start(&hdcmipp, DCMIPP_PIPE2, DCMIPP_VIRTUAL_CHANNEL0, (uint32_t)photo,
                                  DCMIPP_MODE_SNAPSHOT) != HAL_OK)
    {
      LogError("Camera: photo, démarrage du pipe 2 refusé\n");
      photo_etat = PHOTO_LIBRE;
    }
  }
  else if (photo_etat == PHOTO_FINIE)
  {
    SCB_InvalidateDCache_by_Addr((void *)photo, (int32_t)sizeof(photo));
    LogInfo("Camera: photo prise en %lu ms\n", (unsigned long)(HAL_GetTick() - photo_t0));
    photo_jpeg_ok = 0U;
    if (jpg_actif != 0U)
    {
      uint32_t t = HAL_GetTick();
      jc.src = (const uint16_t *)photo; jc.src_w = S3D_PHOTO_W; jc.sw = S3D_PHOTO_W; jc.sh = S3D_PHOTO_H;
      jc.l = S3D_PHOTO_W; jc.h = S3D_PHOTO_H; jc.sortie = jpg_sortie; jc.max = JPG_SORTIE_MAX;
      if (jpg_encoder(JPG_QUALITE) == 0)
      {
        photo_jpeg_ok = 1U; photo_jpeg_taille = jpg_taille;
        s3d_jpeg_ms = HAL_GetTick() - t;
        s3d_jpeg_octets = jpg_taille;
        LogInfo("Camera: JPEG %lu octets (qualité %u) encodé en %lu ms\n", (unsigned long)jpg_taille,
                (unsigned)JPG_QUALITE, (unsigned long)s3d_jpeg_ms);
      }
    }
    photo_etat = PHOTO_PRETE;
  }
  else if ((photo_etat == PHOTO_CAPTURE) && ((HAL_GetTick() - photo_t0) > 1000U))
  {
    LogError("Camera: photo, aucune image en 1 s\n");
    (void)HAL_DCMIPP_CSI_PIPE_Stop(&hdcmipp, DCMIPP_PIPE2, DCMIPP_VIRTUAL_CHANNEL0);
    photo_etat = PHOTO_LIBRE;
  }
}

/* ------------------------- Flux couleur 160x120 ------------------------------ */
/* Petites images JPEG en continu pour colorier le nuage de points sur le PC. Source : la sortie
 * du pipe 1 (800x480, image en continu de l'écran), un pixel sur 5 en largeur et sur 4 en
 * hauteur -> 160x120 au format 4:3 du capteur. Le pipe 2 reste libre pour la photo 800x600.
 * Deux tampons : la caméra encode dans l'un pendant que le réseau envoie l'autre. */
#define FLUX_MAX (40U * 1024U)
static volatile uint32_t flux_l = 320U, flux_h = 240U;   /* commande s3d_flux <ms> <qualité> <largeur> */
static uint8_t flux_jpg[2][FLUX_MAX] __attribute__((aligned(32)));
static uint32_t flux_taille[2], flux_t[2], flux_num, flux_dim[2];
static volatile int32_t flux_pret = -1;            /* tampon prêt à envoyer, -1 = aucun */
static volatile int32_t flux_envoi = -1;           /* tampon en cours d'envoi */
static volatile uint32_t flux_periode = 100U;      /* ms, 0 = arrêté ; commande s3d_flux */
static volatile uint32_t flux_qualite = 60U;
static uint32_t flux_t_dernier, flux_compte, flux_octets, flux_ms_cumul;

const uint8_t *Scan3D_FluxPret(uint32_t *taille, uint32_t *t_ms, uint32_t *numero, uint16_t *l, uint16_t *h)
{
  taskENTER_CRITICAL();
  int32_t i = flux_pret;
  if ((i < 0) || (flux_envoi >= 0)) { taskEXIT_CRITICAL(); return NULL; }
  flux_envoi = i; flux_pret = -1;
  taskEXIT_CRITICAL();
  *taille = flux_taille[i]; *t_ms = flux_t[i]; *numero = flux_num;
  *l = (uint16_t)(flux_dim[i] >> 16); *h = (uint16_t)(flux_dim[i] & 0xFFFFU);
  return flux_jpg[i];
}
void Scan3D_FluxLiberer(void) { flux_envoi = -1; }

static void flux_gerer(void)
{
  uint32_t t = HAL_GetTick();
  if ((flux_periode == 0U) || (s3d_camera.branchee == 0U) || ((t - flux_t_dernier) < flux_periode)) return;
  if ((photo_etat == PHOTO_FINIE)) return;             /* la photo 800x600 passe d'abord */
  taskENTER_CRITICAL();
  int32_t i = (flux_envoi == 0) ? 1 : 0;              /* jamais le tampon en cours d'envoi */
  if (flux_pret == i) flux_pret = -1;                  /* image pas encore partie : remplacée */
  taskEXIT_CRITICAL();
  flux_t_dernier = t;
  uint16_t *src = Scan3D_CameraFond();
  SCB_InvalidateDCache_by_Addr((void *)src, (int32_t)(CAM_W * CAM_H * 2U));
  /* l'image de l'écran est le capteur 4:3 étiré en 800x480 : on la ramène en 4:3 */
  jc.src = src; jc.src_w = CAM_W; jc.sw = CAM_W; jc.sh = CAM_H;
  jc.l = flux_l; jc.h = flux_h; jc.sortie = flux_jpg[i]; jc.max = FLUX_MAX;
  if (jpg_encoder(flux_qualite) != 0) return;
  flux_taille[i] = jpg_taille; flux_t[i] = t; flux_num++; flux_dim[i] = (jc.l << 16) | jc.h;
  flux_pret = i;
  flux_compte++; flux_octets += jpg_taille; flux_ms_cumul += HAL_GetTick() - t;
}

static int32_t s3d_flux(int32_t argc, char **argv)
{
  if (argc > 1) flux_periode = (uint32_t)atoi(argv[1]);
  if ((argc > 2) && (atoi(argv[2]) >= 10) && (atoi(argv[2]) <= 95)) flux_qualite = (uint32_t)atoi(argv[2]);
  if (argc > 3)
  {
    int l = atoi(argv[3]);           /* 160, 320, 480 ou 640 (multiple de 16), hauteur = 3/4 */
    if ((l >= 160) && (l <= 640) && ((l % 160) == 0)) { flux_l = (uint32_t)l; flux_h = (uint32_t)l * 3U / 4U; }
  }
  LogInfo("Scan3D: flux couleur %lux%lu %s, période %lu ms, qualité %lu ; %lu images, %lu o en moyenne, encodage %lu ms en moyenne\n",
          (unsigned long)flux_l, (unsigned long)flux_h, (flux_periode != 0U) ? "actif" : "arrêté", (unsigned long)flux_periode,
          (unsigned long)flux_qualite, (unsigned long)flux_compte,
          (unsigned long)(flux_octets / ((flux_compte != 0U) ? flux_compte : 1U)),
          (unsigned long)(flux_ms_cumul / ((flux_compte != 0U) ? flux_compte : 1U)));
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_flux, s3d_flux, s3d_flux [ms 0=arret] [qualite] [largeur 160..640]. Flux couleur JPEG);

static int32_t s3d_jpeg(int32_t argc, char **argv)
{
  if (argc > 1) jpg_actif = (atoi(argv[1]) != 0) ? 1U : 0U;
  LogInfo("Scan3D: JPEG %s (dernier : %lu octets en %lu ms)\n", (jpg_actif != 0U) ? "actif" : "coupé (photo brute)",
          (unsigned long)s3d_jpeg_octets, (unsigned long)s3d_jpeg_ms);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_jpeg, s3d_jpeg, s3d_jpeg [0|1]. Compression JPEG des photos);

static void tache_camera(void *arg)
{
  (void)arg;
  if (camera_demarrer() != 0)
  {
    LogWarn("Camera: absente ou en échec, la démo continue sans elle\n");
    vTaskDelete(NULL);
  }

  uint32_t t0 = HAL_GetTick();
  uint32_t erreurs_isp = 0U, t_log = t0, t_awb = t0;
  for (;;)
  {
    if (ISP_BackgroundProcess(&hisp) != ISP_OK) erreurs_isp++;
    appliquer_reglages();
    photo_gerer();
    flux_gerer();

    uint32_t t = HAL_GetTick();
    if ((awb_continu != 0U) && ((t - t0) > 1500U) && ((t - t_awb) >= 500U))
    {
      t_awb = t;
      balance_continue();
    }
    if (s3d_camera.branchee == 0U)
    {
      if (s3d_camera.images >= 3U) Scan3D_CameraBranchee(CAM_W, CAM_H);
      else if ((t - t0) > 3000U)
      {
        LogError("Camera: aucune image en 3 s (erreurs %lu)\n", (unsigned long)s3d_camera.erreurs);
        (void)HAL_DCMIPP_CSI_PIPE_Stop(&hdcmipp, DCMIPP_PIPE1, DCMIPP_VIRTUAL_CHANNEL0);
        vTaskDelete(NULL);
      }
    }
    /* Indication grossière (seuils non validés) : pose longue et gain >= 30 dB */
    s3d_camera.lumiere = ((isp_expo > 30000) && (isp_gain >= 30000)) ? S3D_LUMIERE_FAIBLE : S3D_LUMIERE_OK;

    if ((t - t_log) >= 5000U)
    {
      t_log = t;
      LogInfo("Camera: images %lu perdues %lu erreurs %lu isp %lu | gain %ld mdB pose %ld us | pile libre %lu\n",
              (unsigned long)s3d_camera.images, (unsigned long)s3d_camera.perdues,
              (unsigned long)s3d_camera.erreurs, (unsigned long)erreurs_isp, (long)isp_gain, (long)isp_expo,
              (unsigned long)uxTaskGetStackHighWaterMark(NULL) * 4UL);
      ISP_ISPGainTypeDef g = {0};
      ISP_SVC_StatStateTypeDef stat = {0};
      (void)ISP_SVC_ISP_GetGain(&hisp, &g);
      (void)ISP_SVC_Stats_GetLatest(&hisp, &stat);
      LogInfo("Camera: gains R %lu G %lu B %lu (%%) | moyennes R %u G %u B %u | blanc %ld/100\n",
              (unsigned long)(g.ispGainR / 1000000U), (unsigned long)(g.ispGainG / 1000000U),
              (unsigned long)(g.ispGainB / 1000000U), (unsigned)stat.down.averageR,
              (unsigned)stat.down.averageG, (unsigned)stat.down.averageB, (long)(awb_pos * 100.0f));
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void Scan3D_CameraStart(void)
{
  if (xTaskCreate(tache_camera, "s3d_cam", CAM_PILE / 4U, NULL, CAM_PRIO, NULL) != pdPASS)
  {
    LogError("Camera: création de la tâche impossible\n");
  }
}

/* ----------------------- Commandes console (réglage de l'image) ---------------- */
static int32_t s3d_sens(int32_t argc, char **argv)
{
  if (argc > 1) { int32_t v = atoi(argv[1]); if ((v >= 0) && (v <= 3)) dem_sens = v; }
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_sens, s3d_sens, s3d_sens [ 0:normal ; 1:retourne ; 2:miroir ; 3:les deux ]. Sens de l image);

static int32_t s3d_bayer(int32_t argc, char **argv)
{
  if (argc > 1) { int32_t v = atoi(argv[1]); if ((v >= 0) && (v <= 3)) dem_bayer = v; }
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_bayer, s3d_bayer, s3d_bayer [ 0:RGGB ; 1:GRBG ; 2:GBRG ; 3:BGGR ]. Motif de couleur);

static int32_t s3d_awb(int32_t argc, char **argv)
{
  if (argc > 1) { int32_t v = atoi(argv[1]); if (v >= 0) dem_awb = v; }
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_awb, s3d_awb, s3d_awb [ 1:continue ; 0:auto ST ; 2810 ; 4015 ; 6650 ]. Balance des blancs);

static int32_t s3d_photo(int32_t argc, char **argv)
{
  (void)argc; (void)argv;
  Scan3D_PhotoDemander();
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_photo, s3d_photo, s3d_photo. Prend une photo et l envoie au PC);
