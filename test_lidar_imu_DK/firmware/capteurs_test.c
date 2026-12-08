/*
 * capteurs_test.c
 * Premier test du lidar et de l'IMU sur le STM32N6570-DK (voir capteurs_test.h).
 *
 * Ce test ne fait PAS tourner le lidar : il faut pour cela le driver ST
 * (X-CUBE-53L9A1), qui charge le firmware du capteur. Il vérifie le câblage :
 *   1. scan I2C1 avec XSHUT à 0 : l'IMU doit répondre, pas le lidar ;
 *   2. scan avec XSHUT à 1 : le lidar doit apparaître à 0x29 ;
 *   3. lecture WHO_AM_I de l'IMU (0x70) et de quelques mesures d'accélération.
 *
 * L'I2C1 (PH9 = SCL, PC1 = SDA) est ouvert par bus_i2c1.c, à 100 kHz pour ce test.
 */
#include "capteurs_test.h"
#include "main.h"
#include "logging.h"
#include "bus_i2c1.h"
#include <stdlib.h>

/* ---- Broches ---- */
#define XSHUT_PORT   GPIOD
#define XSHUT_PIN    GPIO_PIN_6     /* D7 */
#define INTR_PORT    GPIOH
#define INTR_PIN     GPIO_PIN_5     /* D4 */

/* ---- Adresses I2C 7 bits ---- */
#define ADDR_LIDAR       0x29U      /* VL53L9CX, adresse par défaut (datasheet) */
#define ADDR_IMU_SA0_0   0x6AU
#define ADDR_IMU_SA0_1   0x6BU

/* ---- Registres LSM6DSV16X (driver ST lsm6dsv16x-pid) ---- */
#define IMU_WHO_AM_I     0x0FU
#define IMU_WHO_AM_I_VAL 0x70U
#define IMU_CTRL1        0x10U      /* ODR accéléro */
#define IMU_CTRL3        0x12U      /* BDU b6, IF_INC b2 */
#define IMU_CTRL8        0x17U      /* FS accéléro */
#define IMU_STATUS       0x1EU
#define IMU_OUTX_L_A     0x28U

static I2C_HandleTypeDef *s_i2c;

static int present(uint8_t a7)
{
  return HAL_I2C_IsDeviceReady(s_i2c, (uint16_t)(a7 << 1), 2U, 10U) == HAL_OK;
}

/* Scan complet. Retourne un masque : bit 0 = lidar, bit 1 = LSM6DSV16X à 0x6A, bit 2 = LSM6DSV16X à 0x6B */
static uint32_t scan(const char *titre)
{
  uint32_t m = 0U;
  int n = 0;
  LogInfo("Capteurs: scan I2C1 (%s)\n", titre);
  for (uint8_t a = 0x08U; a < 0x78U; a++)
  {
    if (!present(a)) { continue; }
    n++;
    const char *nom = "";
    uint8_t who = 0U;
    int a_who = 0;
    if (a == ADDR_LIDAR)       { nom = " <- lidar VL53L9CX"; m |= 1U; }
    else if (a == 0x1AU)       { nom = " <- camera IMX335"; }
    else if ((a == ADDR_IMU_SA0_0) || (a == ADDR_IMU_SA0_1))
    {
      a_who = 1;
      (void)HAL_I2C_Mem_Read(s_i2c, (uint16_t)(a << 1), IMU_WHO_AM_I, I2C_MEMADD_SIZE_8BIT, &who, 1U, 50U);
      if (who == IMU_WHO_AM_I_VAL)  { nom = " <- IMU LSM6DSV16X"; m |= (a == ADDR_IMU_SA0_0) ? 2U : 4U; }
      else if (who == 0x6AU)        { nom = " <- IMU ISM330DLC du module camera"; }
      else                          { nom = " <- IMU inconnue"; }
    }
    if (a_who) { LogInfo("Capteurs:   0x%02X%s (WHO_AM_I 0x%02X)\n", a, nom, who); }
    else       { LogInfo("Capteurs:   0x%02X%s\n", a, nom); }
  }
  if (n == 0)
  {
    LogInfo("Capteurs:   aucun peripherique : SDA/SCL inverses ou debranches ?\n");
  }
  return m;
}

static HAL_StatusTypeDef imu_lire(uint8_t a7, uint8_t reg, uint8_t *d, uint16_t n)
{
  return HAL_I2C_Mem_Read(s_i2c, (uint16_t)(a7 << 1), reg, I2C_MEMADD_SIZE_8BIT, d, n, 50U);
}

static HAL_StatusTypeDef imu_ecrire(uint8_t a7, uint8_t reg, uint8_t v)
{
  return HAL_I2C_Mem_Write(s_i2c, (uint16_t)(a7 << 1), reg, I2C_MEMADD_SIZE_8BIT, &v, 1U, 50U);
}

static uint32_t test_imu(uint8_t a7)
{
  uint32_t ok = CAPT_OK_IMU_PRESENT;
  uint8_t who = 0U;

  if ((imu_lire(a7, IMU_WHO_AM_I, &who, 1U) != HAL_OK) || (who != IMU_WHO_AM_I_VAL))
  {
    LogInfo("Capteurs: IMU WHO_AM_I = 0x%02X (attendu 0x70)\n", who);
    return ok;
  }
  ok |= CAPT_OK_IMU_WHOAMI;
  LogInfo("Capteurs: IMU WHO_AM_I = 0x70, OK\n");

  /* BDU + incrément d'adresse, ±2 g, accéléro 30 Hz haute performance */
  (void)imu_ecrire(a7, IMU_CTRL3, 0x44U);
  (void)imu_ecrire(a7, IMU_CTRL8, 0x00U);
  (void)imu_ecrire(a7, IMU_CTRL1, 0x04U);
  HAL_Delay(100U);

  int32_t norme_max = 0, norme_min = 1000000;
  for (int i = 0; i < 5; i++)
  {
    uint8_t st = 0U, b[6];
    uint32_t t0 = HAL_GetTick();
    do { (void)imu_lire(a7, IMU_STATUS, &st, 1U); } while (((st & 1U) == 0U) && ((HAL_GetTick() - t0) < 100U));
    if ((st & 1U) == 0U || imu_lire(a7, IMU_OUTX_L_A, b, 6U) != HAL_OK)
    {
      LogInfo("Capteurs: IMU pas de donnee prete\n");
      return ok;
    }
    /* 0,061 mg/LSB à ±2 g */
    int32_t ax = ((int32_t)(int16_t)(b[0] | (b[1] << 8)) * 61) / 1000;
    int32_t ay = ((int32_t)(int16_t)(b[2] | (b[3] << 8)) * 61) / 1000;
    int32_t az = ((int32_t)(int16_t)(b[4] | (b[5] << 8)) * 61) / 1000;
    int32_t n2 = ax * ax + ay * ay + az * az;   /* mg² */
    int32_t n = 0;
    while ((n + 1) * (n + 1) <= n2) { n++; }   /* racine entière, n <= ~2000 */
    if (n > norme_max) { norme_max = n; }
    if (n < norme_min) { norme_min = n; }
    LogInfo("Capteurs: IMU accel mg  x %5ld  y %5ld  z %5ld  |a| %4ld\n",
            (long)ax, (long)ay, (long)az, (long)n);
  }
  if ((norme_min > 850) && (norme_max < 1150)) { ok |= CAPT_OK_IMU_GRAVITE; }
  (void)imu_ecrire(a7, IMU_CTRL1, 0x00U);      /* accéléro éteint */
  return ok;
}

uint32_t Capteurs_Test(void)
{
  uint32_t ok = 0U;
  GPIO_InitTypeDef g = {0};

  LogInfo("\nCapteurs: === test cablage lidar + IMU (I2C1 D14/D15, XSHUT D7, INTR D4) ===\n");

  BusI2C1_CouperTofCamera();   /* ToF VL53L5CX de la caméra, aussi à 0x29 */
  (void)HorlogeLidar_Demarrer(); /* AP_CLK sur D9, avant le cycle XSHUT */

  /* XSHUT à 0 : lidar en arrêt */
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  HAL_GPIO_WritePin(XSHUT_PORT, XSHUT_PIN, GPIO_PIN_RESET);
  g.Pin = XSHUT_PIN;
  g.Mode = GPIO_MODE_OUTPUT_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(XSHUT_PORT, &g);
  g.Pin = INTR_PIN;
  g.Mode = GPIO_MODE_INPUT;
  HAL_GPIO_Init(INTR_PORT, &g);
  HAL_Delay(10U);

  s_i2c = BusI2C1_Ouvrir(100000U);
  if (s_i2c == NULL)
  {
    LogInfo("Capteurs: echec d'initialisation de l'I2C1\n");
    return 0U;
  }

  uint32_t m0 = scan("XSHUT a 0, lidar arrete");

  HAL_GPIO_WritePin(XSHUT_PORT, XSHUT_PIN, GPIO_PIN_SET);
  HAL_Delay(50U);
  uint32_t m1 = scan("XSHUT a 1, lidar demarre");
  LogInfo("Capteurs: INTR (D4) = %d\n", (int)HAL_GPIO_ReadPin(INTR_PORT, INTR_PIN));

  /* Lidar */
  if ((m1 & 1U) != 0U)
  {
    ok |= CAPT_OK_LIDAR_PRESENT;
    if ((m0 & 1U) == 0U) { ok |= CAPT_OK_LIDAR_XSHUT; }
  }

  /* IMU */
  if ((m1 & 4U) != 0U)      { ok |= test_imu(ADDR_IMU_SA0_1); }
  else if ((m1 & 2U) != 0U) { ok |= test_imu(ADDR_IMU_SA0_0); }
  else
  {
    LogInfo("Capteurs: pas de LSM6DSV16X : mettre SDO/SA0 de la STEVAL-MKI227KA sur 3V3 (adresse 0x6B)\n");
  }


  LogInfo("Capteurs: --- bilan ---\n");
  LogInfo("Capteurs: lidar repond a 0x29 ........ %s\n", (ok & CAPT_OK_LIDAR_PRESENT) ? "OK" : "NON : P3V3/GND, J3 sur 3V3, SDA/SCL, XSHUT sur D7 ?");
  LogInfo("Capteurs: lidar s'eteint par XSHUT ... %s\n", (ok & CAPT_OK_LIDAR_XSHUT) ? "OK" : ((ok & CAPT_OK_LIDAR_PRESENT) ? "NON : XSHUT pas sur D7 ?" : "-"));
  LogInfo("Capteurs: IMU repond ................. %s\n", (ok & CAPT_OK_IMU_PRESENT) ? "OK" : "NON (pas branchee ?)");
  LogInfo("Capteurs: IMU WHO_AM_I 0x70 .......... %s\n", (ok & CAPT_OK_IMU_WHOAMI) ? "OK" : "-");
  LogInfo("Capteurs: IMU mesure 1 g au repos .... %s\n", (ok & CAPT_OK_IMU_GRAVITE) ? "OK" : "-");
  return ok;
}
