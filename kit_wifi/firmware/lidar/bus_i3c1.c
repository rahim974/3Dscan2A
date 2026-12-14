/*
 * bus_i3c1.c  (voir bus_i3c1.h)
 * Transferts calqués sur interface/vl53l9/vl53l9_platform.c du projet ST
 * vl53l9-stm32n6570-dk (version en scrutation, sans DMA).
 */
#include "bus_i3c1.h"

#ifdef HAL_I3C_MODULE_ENABLED

#include <string.h>
#include "bus_i2c1.h"
#include "logging.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#define I3C1_OD_BAS_NS    1250U         /* open-drain bas : aussi le bas de SCL en I2C classique (>= 1,3 µs en 400 kHz) */
#define I3C1_OD_ENTDAA_NS 500U
#define I3C_ECRITURE_MAX  (2U + 256U)   /* registre + bloc (vl53l9_platform_n6.c découpe par 256) */

#if BUS_I3C_SEPARE
#define I3C_INST          I3C2
#define I3C_CLK_SEL       RCC_PERIPHCLK_I3C2
#else
#define I3C_INST          I3C1
#define I3C_CLK_SEL       RCC_PERIPHCLK_I3C1
#endif

static I3C_HandleTypeDef s_i3c;
static uint32_t s_fpp = 1000000U;      /* vitesse push-pull en cours */
static uint32_t s_nb_reprises;
static uint8_t s_tx[I3C_ECRITURE_MAX];
static int s_ouvert;                   /* 1 : contrôleur prêt (BusI3C1_Ouvrir fait) */

/* Bus partagé entre le lidar (I3C) et la caméra (IMX335 en I2C classique, tâche ISP) :
 * un verrou FreeRTOS, utilisé seulement une fois l'ordonnanceur lancé. */
static SemaphoreHandle_t s_verrou;
static int prendre(void)
{
  if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) { return 0; }
  if (s_verrou == NULL) { return 0; }
  return (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(500)) == pdTRUE) ? 0 : -1;
}
static void rendre(void)
{
  if ((xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) && (s_verrou != NULL)) { (void)xSemaphoreGive(s_verrou); }
}

/* durée en ns -> nombre de cycles de l'horloge noyau, moins 1, borné à 8 bits */
static uint32_t cycles(uint32_t f_hz, uint32_t ns)
{
  uint32_t c = (uint32_t)(((uint64_t)f_hz * ns + 999999999ULL) / 1000000000ULL);
  if (c > 0U) { c--; }
  return (c > 255U) ? 255U : c;
}

static uint32_t s_derniere_erreur;
static int s_silence;
static int initialiser(uint32_t f_pp_hz, uint32_t od_low_ns);
static int initialiser_silencieux(uint32_t f)
{
  s_silence = 1;
  int r = initialiser(f, I3C1_OD_BAS_NS);
  s_silence = 0;
  return r;
}

static int initialiser(uint32_t f_pp_hz, uint32_t od_low_ns)
{
  uint32_t f = HAL_RCCEx_GetPeriphCLKFreq(I3C_CLK_SEL);
  if ((f == 0U) || (f_pp_hz == 0U)) { return -1; }
  /* Bus mixte : les circuits I2C classiques (caméra IMX335, IMU du module caméra)
   * ignorent les impulsions de moins de 50 ns. On garde donc le niveau haut de SCL
   * à 40 ns en push-pull et on règle la vitesse avec le niveau bas, comme le prévoit
   * la norme I3C (le projet ST : 50 ns / 50 ns à 10 MHz, sans circuit I2C sur le bus). */
  uint32_t periode = (uint32_t)(1000000000UL / f_pp_hz);   /* ns */
  uint32_t haut_ns = 40U;
  if ((od_low_ns == I3C1_OD_ENTDAA_NS) || (BUS_I3C_SEPARE != 0) || (I3C1_BUS_MIXTE == 0)) { haut_ns = periode / 2U; }   /* sans circuit I2C sur le bus : réglage symétrique ST */
  if (haut_ns < 40U) { haut_ns = 40U; }   /* adressage ENTDAA : réglage symétrique du projet ST, qui marche */
  uint32_t bas_ns = (periode > (haut_ns + 50U)) ? (periode - haut_ns) : 50U;

  if (s_i3c.State != HAL_I3C_STATE_RESET) { (void)HAL_I3C_DeInit(&s_i3c); }
  s_i3c.Instance = I3C_INST;
  s_i3c.Mode = HAL_I3C_MODE_CONTROLLER;
  s_i3c.Init.CtrlBusCharacteristic.SDAHoldTime = HAL_I3C_SDA_HOLD_TIME_1_5;
  s_i3c.Init.CtrlBusCharacteristic.WaitTime = HAL_I3C_OWN_ACTIVITY_STATE_0;
  s_i3c.Init.CtrlBusCharacteristic.SCLPPLowDuration = (uint8_t)cycles(f, bas_ns);
  s_i3c.Init.CtrlBusCharacteristic.SCLI3CHighDuration = (uint8_t)cycles(f, haut_ns);
  s_i3c.Init.CtrlBusCharacteristic.SCLODLowDuration = (uint8_t)cycles(f, od_low_ns);
  /* I2C classique (caméra) : bas = SCLODLowDuration, haut = SCLI2CHighDuration ; ~400 kHz */
  s_i3c.Init.CtrlBusCharacteristic.SCLI2CHighDuration = (uint8_t)cycles(f, 1250U);
  s_i3c.Init.CtrlBusCharacteristic.BusFreeDuration = (uint8_t)cycles(f, 200U);
  s_i3c.Init.CtrlBusCharacteristic.BusIdleDuration = (uint8_t)cycles(f, 1000U);
  if (HAL_I3C_Init(&s_i3c) != HAL_OK) { return -1; }

  I3C_FifoConfTypeDef fifo = {0};
  fifo.RxFifoThreshold = HAL_I3C_RXFIFO_THRESHOLD_1_4;
  fifo.TxFifoThreshold = HAL_I3C_TXFIFO_THRESHOLD_1_4;
  fifo.ControlFifo = HAL_I3C_CONTROLFIFO_DISABLE;
  fifo.StatusFifo = HAL_I3C_STATUSFIFO_DISABLE;
  if (HAL_I3C_SetConfigFifo(&s_i3c, &fifo) != HAL_OK) { return -1; }

  I3C_CtrlConfTypeDef ctrl = {0};
  ctrl.DynamicAddr = 0U;
  ctrl.StallTime = 0x00U;
  ctrl.HotJoinAllowed = DISABLE;
  ctrl.ACKStallState = DISABLE;
  ctrl.CCCStallState = DISABLE;
  ctrl.TxStallState = DISABLE;
  ctrl.RxStallState = DISABLE;
  ctrl.HighKeeperSDA = DISABLE;
  if (HAL_I3C_Ctrl_Config(&s_i3c, &ctrl) != HAL_OK) { return -1; }

  if (s_silence == 0) LogInfo("I3C1: horloge %lu Hz, push-pull %lu Hz (bas %u / haut %u cycles), open-drain bas %u cycles\n",
          (unsigned long)f, (unsigned long)f_pp_hz,
          (unsigned)s_i3c.Init.CtrlBusCharacteristic.SCLPPLowDuration + 1U,
          (unsigned)s_i3c.Init.CtrlBusCharacteristic.SCLI3CHighDuration + 1U,
          (unsigned)s_i3c.Init.CtrlBusCharacteristic.SCLODLowDuration + 1U);
  return 0;
}

I3C_HandleTypeDef *BusI3C1_Ouvrir(uint32_t f_pp_hz)
{
  RCC_PeriphCLKInitTypeDef clk = {0};
  GPIO_InitTypeDef g = {0};
  HAL_PWREx_EnableVddIO4();
  g.Mode = GPIO_MODE_AF_PP;
  g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
#if BUS_I3C_SEPARE
  /* I3C2 sur le connecteur STMod+ : SCL = PH7 (broche 8), SDA = PC11 (broche 11).
   * Pas de résistance de tirage sur la carte : celles du STM32 (open-drain lent). */
  clk.PeriphClockSelection = RCC_PERIPHCLK_I3C2;
  clk.I3c2ClockSelection = RCC_I3C2CLKSOURCE_PCLK1;
  if (HAL_RCCEx_PeriphCLKConfig(&clk) != HAL_OK) { return NULL; }
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_I3C2_CLK_ENABLE();
  __HAL_RCC_I3C2_FORCE_RESET();
  __HAL_RCC_I3C2_RELEASE_RESET();
  g.Pull = GPIO_PULLUP;
  g.Alternate = GPIO_AF2_I3C2;
  g.Pin = GPIO_PIN_7;
  HAL_GPIO_Init(GPIOH, &g);             /* PH7 = SCL */
  g.Pin = GPIO_PIN_11;
  HAL_GPIO_Init(GPIOC, &g);             /* PC11 = SDA */
  LogInfo("I3C2: lidar sur le connecteur STMod+ (SCL PH7 broche 8, SDA PC11 broche 11)\n");
#else
  BusI2C1_Fermer();
  clk.PeriphClockSelection = RCC_PERIPHCLK_I3C1;
  clk.I3c1ClockSelection = RCC_I3C1CLKSOURCE_PCLK1;
  if (HAL_RCCEx_PeriphCLKConfig(&clk) != HAL_OK) { return NULL; }
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_I3C1_CLK_ENABLE();
  __HAL_RCC_I3C1_FORCE_RESET();
  __HAL_RCC_I3C1_RELEASE_RESET();
  g.Pull = GPIO_NOPULL;
  g.Alternate = GPIO_AF7_I3C1;
  g.Pin = GPIO_PIN_9;
  HAL_GPIO_Init(GPIOH, &g);             /* PH9 = SCL = D15 */
  g.Pin = GPIO_PIN_1;
  HAL_GPIO_Init(GPIOC, &g);             /* PC1 = SDA = D14 */
#endif

  s_fpp = f_pp_hz;
  if (s_verrou == NULL) { s_verrou = xSemaphoreCreateMutex(); }
  if (initialiser(f_pp_hz, I3C1_OD_BAS_NS) != 0) { return NULL; }
  s_ouvert = 1;
  return &s_i3c;
}

int BusI3C1_AdresseDynamique(uint8_t adr7, uint32_t f_pp_hz, uint64_t *pid)
{
  /* ~1 MHz pendant l'adressage (open-drain lent), comme le projet ST */
  if (initialiser(1000000U, (BUS_I3C_SEPARE != 0) ? I3C1_OD_BAS_NS : I3C1_OD_ENTDAA_NS) != 0) { return -1; }

  int n = 0;
  HAL_StatusTypeDef st;
  uint64_t payload = 0U;
  do
  {
    st = HAL_I3C_Ctrl_DynAddrAssign(&s_i3c, &payload, I3C_RSTDAA_THEN_ENTDAA, 5000U);
    if (st == HAL_BUSY)
    {
      (void)HAL_I3C_Ctrl_SetDynAddr(&s_i3c, (uint8_t)(adr7 + (uint8_t)n));
      if ((n == 0) && (pid != NULL)) { *pid = payload; }
      n++;
    }
  } while ((st == HAL_BUSY) && (n < 4));
  LogInfo("I3C1: ENTDAA : %d capteur(s) adresse(s) (a partir de 0x%02X), statut %d, erreur 0x%08lX, PID 0x%04lX%08lX\n",
          n, adr7, (int)st, (unsigned long)HAL_I3C_GetError(&s_i3c),
          (unsigned long)((payload >> 32) & 0xFFFFU), (unsigned long)(payload & 0xFFFFFFFFUL));

  s_fpp = f_pp_hz;
  if (initialiser(f_pp_hz, I3C1_OD_BAS_NS) != 0) { return -1; }
  return n;
}

/* Après une erreur (parasite sur le bus : CE1, délai dépassé...), le contrôleur peut
 * rester bloqué et tous les transferts suivants échouent : on le réinitialise.
 * Le capteur garde son adresse dynamique. */
static int reprise(int code)
{
  uint32_t e = HAL_I3C_GetError(&s_i3c);
  if (s_nb_reprises++ < 5U)
  {
    LogInfo("I3C1: erreur %d (0x%08lX), reinitialisation du controleur\n", code, (unsigned long)e);
  }
  (void)initialiser_silencieux(s_fpp);
  s_derniere_erreur = e;
  return code;
}

static int attendre_pret(uint32_t timeout_ms)
{
  uint32_t t0 = HAL_GetTick();
  while ((HAL_I3C_GetState(&s_i3c) != HAL_I3C_STATE_READY) &&
         (HAL_I3C_GetState(&s_i3c) != HAL_I3C_STATE_LISTEN))
  {
    if ((HAL_GetTick() - t0) > timeout_ms) { return -1; }
  }
  return 0;
}

static int lire_i3c(uint8_t adr7, uint16_t reg, uint8_t *d, uint32_t n)
{
  uint8_t r[2] = { (uint8_t)(reg >> 8), (uint8_t)reg };
  uint32_t cb[2], sb[2];
  uint32_t t = 50U + (n / 100U);     /* large : ~1 µs/octet à 10 MHz, 4 µs à 2,5 MHz */
  I3C_PrivateTypeDef pd[2] = { { adr7, { r, 2U }, { NULL, 0U }, HAL_I3C_DIRECTION_WRITE },
                               { adr7, { NULL, 0U }, { d, n }, HAL_I3C_DIRECTION_READ } };
  I3C_XferTypeDef x[2] = { { { &cb[0], 1U }, { &sb[0], 1U }, { r, 2U }, { NULL, 0U } },
                           { { &cb[1], 1U }, { &sb[1], 1U }, { NULL, 0U }, { d, n } } };

  if (HAL_I3C_AddDescToFrame(&s_i3c, NULL, &pd[0], &x[0], x[0].CtrlBuf.Size, I3C_PRIVATE_WITHOUT_ARB_RESTART) != HAL_OK) { return reprise(-1); }
  if (HAL_I3C_Ctrl_Transmit(&s_i3c, &x[0], t) != HAL_OK) { return reprise(-2); }
  if (attendre_pret(t) != 0) { return reprise(-3); }
  if (HAL_I3C_AddDescToFrame(&s_i3c, NULL, &pd[1], &x[1], x[1].CtrlBuf.Size, I3C_PRIVATE_WITHOUT_ARB_STOP) != HAL_OK) { return reprise(-4); }
  if (HAL_I3C_Ctrl_Receive(&s_i3c, &x[1], t) != HAL_OK) { return reprise(-5); }
  return 0;
}

static int ecrire_i3c(uint8_t adr7, uint16_t reg, const uint8_t *d, uint32_t n)
{
  if ((n + 2U) > sizeof(s_tx)) { return -1; }
  s_tx[0] = (uint8_t)(reg >> 8);
  s_tx[1] = (uint8_t)reg;
  memcpy(&s_tx[2], d, n);
  uint32_t cb[1], sb[1];
  I3C_PrivateTypeDef pd[1] = { { adr7, { s_tx, n + 2U }, { NULL, 0U }, HAL_I3C_DIRECTION_WRITE } };
  I3C_XferTypeDef x[1] = { { { &cb[0], 1U }, { &sb[0], 1U }, { s_tx, n + 2U }, { NULL, 0U } } };
  if (HAL_I3C_AddDescToFrame(&s_i3c, NULL, &pd[0], &x[0], x[0].CtrlBuf.Size, I3C_PRIVATE_WITHOUT_ARB_STOP) != HAL_OK) { return reprise(-2); }
  if (HAL_I3C_Ctrl_Transmit(&s_i3c, &x[0], 50U) != HAL_OK) { return reprise(-3); }
  return 0;
}

int BusI3C1_Vitesse(uint32_t f_pp_hz)
{
  if (prendre() != 0) { return -20; }
  s_fpp = f_pp_hz;
  int r = initialiser(f_pp_hz, I3C1_OD_BAS_NS);
  rendre();
  return r;
}

uint32_t BusI3C1_VitesseActuelle(void)
{
  return s_fpp;
}

uint32_t BusI3C1_NbReprises(void)
{
  return s_nb_reprises;
}

/* I2C classique sur le bus I3C (circuits « legacy » : IMX335 de la caméra) */
static int lire_i2c(uint8_t adr7, uint16_t reg, uint8_t *d, uint32_t n)
{
  uint8_t r[2] = { (uint8_t)(reg >> 8), (uint8_t)reg };
  uint32_t cb[2], sb[2];
  uint32_t t = 20U + (n / 20U);
  I3C_PrivateTypeDef pd[2] = { { adr7, { r, 2U }, { NULL, 0U }, HAL_I3C_DIRECTION_WRITE },
                               { adr7, { NULL, 0U }, { d, n }, HAL_I3C_DIRECTION_READ } };
  I3C_XferTypeDef x[2] = { { { &cb[0], 1U }, { &sb[0], 1U }, { r, 2U }, { NULL, 0U } },
                           { { &cb[1], 1U }, { &sb[1], 1U }, { NULL, 0U }, { d, n } } };
  if (HAL_I3C_AddDescToFrame(&s_i3c, NULL, &pd[0], &x[0], x[0].CtrlBuf.Size, I2C_PRIVATE_WITHOUT_ARB_RESTART) != HAL_OK) { return reprise(-11); }
  if (HAL_I3C_Ctrl_Transmit(&s_i3c, &x[0], t) != HAL_OK) { return reprise(-12); }
  if (attendre_pret(t) != 0) { return reprise(-13); }
  if (HAL_I3C_AddDescToFrame(&s_i3c, NULL, &pd[1], &x[1], x[1].CtrlBuf.Size, I2C_PRIVATE_WITHOUT_ARB_STOP) != HAL_OK) { return reprise(-14); }
  if (HAL_I3C_Ctrl_Receive(&s_i3c, &x[1], t) != HAL_OK) { return reprise(-15); }
  return 0;
}

static int ecrire_i2c(uint8_t adr7, uint16_t reg, const uint8_t *d, uint32_t n)
{
  if ((n + 2U) > sizeof(s_tx)) { return -1; }
  s_tx[0] = (uint8_t)(reg >> 8);
  s_tx[1] = (uint8_t)reg;
  memcpy(&s_tx[2], d, n);
  uint32_t cb[1], sb[1];
  I3C_PrivateTypeDef pd[1] = { { adr7, { s_tx, n + 2U }, { NULL, 0U }, HAL_I3C_DIRECTION_WRITE } };
  I3C_XferTypeDef x[1] = { { { &cb[0], 1U }, { &sb[0], 1U }, { s_tx, n + 2U }, { NULL, 0U } } };
  if (HAL_I3C_AddDescToFrame(&s_i3c, NULL, &pd[0], &x[0], x[0].CtrlBuf.Size, I2C_PRIVATE_WITHOUT_ARB_STOP) != HAL_OK) { return reprise(-16); }
  if (HAL_I3C_Ctrl_Transmit(&s_i3c, &x[0], 20U + (n / 20U)) != HAL_OK) { return reprise(-17); }
  return 0;
}

int BusI3C1_Lire(uint8_t adr7, uint16_t reg, uint8_t *d, uint32_t n)
{
  if (prendre() != 0) { return -20; }
  int r = lire_i3c(adr7, reg, d, n);
  rendre();
  return r;
}

int BusI3C1_Ecrire(uint8_t adr7, uint16_t reg, const uint8_t *d, uint32_t n)
{
  if (prendre() != 0) { return -20; }
  int r = ecrire_i3c(adr7, reg, d, n);
  rendre();
  return r;
}

/* Interface IMX335_IO_t (adresse 8 bits, registre 16 bits) */
int32_t BusI3C1_I2C_Init(void)
{
  if (s_ouvert != 0) { return 0; }
  return (BusI3C1_Ouvrir(s_fpp) != NULL) ? 0 : -1;
}

int32_t BusI3C1_I2C_DeInit(void)
{
  return 0;   /* le bus reste au lidar */
}

int32_t BusI3C1_I2C_Lire16(uint16_t adr8, uint16_t reg, uint8_t *d, uint16_t n)
{
  if (prendre() != 0) { return -20; }
  int r = lire_i2c((uint8_t)(adr8 >> 1), reg, d, n);
  rendre();
  return r;
}

int32_t BusI3C1_I2C_Ecrire16(uint16_t adr8, uint16_t reg, uint8_t *d, uint16_t n)
{
  if (prendre() != 0) { return -20; }
  int r = ecrire_i2c((uint8_t)(adr8 >> 1), reg, d, n);
  rendre();
  return r;
}

uint32_t BusI3C1_Erreur(void)
{
  return s_derniere_erreur;
}

void BusI3C1_Fermer(void)
{
  if (s_i3c.State != HAL_I3C_STATE_RESET) { (void)HAL_I3C_DeInit(&s_i3c); }
  s_ouvert = 0;
}

#endif /* HAL_I3C_MODULE_ENABLED */
