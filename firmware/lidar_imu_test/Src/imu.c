/* IMU STEVAL-MKI227KA (LSM6DSV16X) en I2C : identifiant, autotest, mesures.
 * Meme test que firmware/imu_test, sans dependance au lidar. */
#include "imu.h"
#include "logging.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define IMU_ADDR_EXT      0x6Bu
#define IMU_ADDR_REF      0x6Au
#define IMU_ID_EXT        0x70u   /* LSM6DSV16X */
#define IMU_ID_REF        0x6Au   /* ISM330DLC du module camera */

#define IMU_WHO_AM_I      0x0Fu
#define IMU_CTRL1         0x10u
#define IMU_CTRL2         0x11u
#define IMU_CTRL3         0x12u
#define IMU_CTRL6         0x15u
#define IMU_CTRL8         0x17u
#define IMU_CTRL10        0x19u
#define IMU_STATUS        0x1Eu
#define IMU_OUT_TEMP      0x20u
#define IMU_OUT_G         0x22u
#define IMU_OUT_A         0x28u

/* Limites d'autotest (DS13510, caracteristiques mecaniques) */
#define IMU_ST_A_MIN_MG   50
#define IMU_ST_A_MAX_MG   1700
#define IMU_ST_G_MIN_MDPS 150000
#define IMU_ST_G_MAX_MDPS 700000

volatile ImuTestResult g_imu;

static I2C_HandleTypeDef *s_bus;

static bool ImuRead(uint8_t addr, uint8_t reg, uint8_t *data, uint16_t len)
{
  return HAL_I2C_Mem_Read(s_bus, (uint16_t)(addr << 1), reg, I2C_MEMADD_SIZE_8BIT, data, len, 50) == HAL_OK;
}

static bool ImuWrite(uint8_t addr, uint8_t reg, uint8_t val)
{
  return HAL_I2C_Mem_Write(s_bus, (uint16_t)(addr << 1), reg, I2C_MEMADD_SIZE_8BIT, &val, 1, 50) == HAL_OK;
}

static uint8_t ImuWhoAmI(uint8_t addr)
{
  uint8_t id = 0;
  return ImuRead(addr, IMU_WHO_AM_I, &id, 1) ? id : 0u;
}

static int32_t ImuLe16(const uint8_t *p)
{
  return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* Lit 3 axes bruts des que le bit "donnee prete" est a 1 (500 ms au maximum) */
static bool ImuReadAxes(uint8_t addr, uint8_t ready_bit, uint8_t reg, int32_t raw[3])
{
  uint8_t st = 0, b[6];
  uint32_t t0 = HAL_GetTick();
  do
  {
    if (!ImuRead(addr, IMU_STATUS, &st, 1)) { return false; }
    if ((HAL_GetTick() - t0) > 500u) { return false; }
  } while ((st & ready_bit) == 0u);
  if (!ImuRead(addr, reg, b, 6)) { return false; }
  for (int i = 0; i < 3; i++) { raw[i] = ImuLe16(&b[2 * i]); }
  return true;
}

/* Moyenne de n mesures, la premiere est ignoree */
static bool ImuAverage(uint8_t addr, uint8_t ready_bit, uint8_t reg, int32_t n, int32_t avg[3])
{
  int32_t raw[3];
  int32_t sum[3] = {0, 0, 0};
  if (!ImuReadAxes(addr, ready_bit, reg, raw)) { return false; }
  for (int32_t k = 0; k < n; k++)
  {
    if (!ImuReadAxes(addr, ready_bit, reg, raw)) { return false; }
    for (int i = 0; i < 3; i++) { sum[i] += raw[i]; }
  }
  for (int i = 0; i < 3; i++) { avg[i] = sum[i] / n; }
  return true;
}

static bool ImuResetExt(void)
{
  uint8_t v = 1;
  if (!ImuWrite(IMU_ADDR_EXT, IMU_CTRL3, 0x01u)) { return false; } /* SW_RESET */
  for (int i = 0; i < 50; i++)
  {
    HAL_Delay(2);
    if (ImuRead(IMU_ADDR_EXT, IMU_CTRL3, &v, 1) && ((v & 0x01u) == 0u)) { break; }
  }
  if ((v & 0x01u) != 0u) { return false; }
  if (!ImuWrite(IMU_ADDR_EXT, IMU_CTRL3, 0x44u)) { return false; } /* BDU, IF_INC */
  /* Relecture : prouve que l'ecriture fonctionne aussi */
  return ImuRead(IMU_ADDR_EXT, IMU_CTRL3, &v, 1) && (v == 0x44u);
}

/* Autotest : le capteur deplace lui-meme ses masses, on mesure l'ecart.
 * Meme sequence que l'exemple lsm6dsv16x_self_test.c de ST. Carte immobile. */
static bool ImuSelfTest(void)
{
  int32_t off[3], on[3];
  bool ok;

  /* Accelerometre : +/-4 g (0,122 mg/LSB), 60 Hz */
  ok = ImuWrite(IMU_ADDR_EXT, IMU_CTRL8, 0x01u) && ImuWrite(IMU_ADDR_EXT, IMU_CTRL1, 0x05u);
  HAL_Delay(100);
  ok = ok && ImuAverage(IMU_ADDR_EXT, 0x01u, IMU_OUT_A, 5, off);
  ok = ok && ImuWrite(IMU_ADDR_EXT, IMU_CTRL10, 0x02u);
  HAL_Delay(100);
  ok = ok && ImuAverage(IMU_ADDR_EXT, 0x01u, IMU_OUT_A, 5, on);
  ok = ImuWrite(IMU_ADDR_EXT, IMU_CTRL10, 0x00u) && ok;
  ok = ImuWrite(IMU_ADDR_EXT, IMU_CTRL1, 0x00u) && ok;
  if (!ok) { return false; }
  g_imu.selftest_a_ok = 1;
  for (int i = 0; i < 3; i++)
  {
    int32_t d = labs(on[i] - off[i]) * 122 / 1000;
    g_imu.selftest_a_mg[i] = d;
    if ((d < IMU_ST_A_MIN_MG) || (d > IMU_ST_A_MAX_MG)) { g_imu.selftest_a_ok = 0; }
  }

  /* Gyroscope : +/-2000 dps (70 mdps/LSB), 240 Hz */
  ok = ImuWrite(IMU_ADDR_EXT, IMU_CTRL6, 0x04u) && ImuWrite(IMU_ADDR_EXT, IMU_CTRL2, 0x07u);
  HAL_Delay(100);
  ok = ok && ImuAverage(IMU_ADDR_EXT, 0x02u, IMU_OUT_G, 5, off);
  ok = ok && ImuWrite(IMU_ADDR_EXT, IMU_CTRL10, 0x04u);
  HAL_Delay(100);
  ok = ok && ImuAverage(IMU_ADDR_EXT, 0x02u, IMU_OUT_G, 5, on);
  ok = ImuWrite(IMU_ADDR_EXT, IMU_CTRL10, 0x00u) && ok;
  ok = ImuWrite(IMU_ADDR_EXT, IMU_CTRL2, 0x00u) && ok;
  if (!ok) { return false; }
  g_imu.selftest_g_ok = 1;
  for (int i = 0; i < 3; i++)
  {
    int32_t d = labs(on[i] - off[i]) * 70;
    g_imu.selftest_g_dps[i] = d / 1000;
    if ((d < IMU_ST_G_MIN_MDPS) || (d > IMU_ST_G_MAX_MDPS)) { g_imu.selftest_g_ok = 0; }
  }
  return true;
}

/* Mesures : +/-4 g et +/-2000 dps */
static bool ImuStartExt(void)
{
  return ImuWrite(IMU_ADDR_EXT, IMU_CTRL8, 0x01u) && ImuWrite(IMU_ADDR_EXT, IMU_CTRL6, 0x04u) &&
         ImuWrite(IMU_ADDR_EXT, IMU_CTRL1, 0x06u) && ImuWrite(IMU_ADDR_EXT, IMU_CTRL2, 0x06u); /* 120 Hz */
}

static bool ImuReadSample(uint8_t addr, volatile ImuSample *s)
{
  uint8_t b[14];
  if (!ImuRead(addr, IMU_OUT_TEMP, b, sizeof b)) { return false; }
  s->temp_cdeg = 2500 + ImuLe16(&b[0]) * 100 / 256;
  for (int i = 0; i < 3; i++)
  {
    s->g_mdps[i] = ImuLe16(&b[2 + 2 * i]) * 70;
    s->a_mg[i]   = ImuLe16(&b[8 + 2 * i]) * 122 / 1000;
  }
  return true;
}

static bool ImuRestCheck(void)
{
  int32_t a[3], g[3];
  HAL_Delay(200);
  if (!ImuAverage(IMU_ADDR_EXT, 0x01u, IMU_OUT_A, 100, a)) { return false; }
  if (!ImuAverage(IMU_ADDR_EXT, 0x02u, IMU_OUT_G, 100, g)) { return false; }
  float n = 0.0f;
  for (int i = 0; i < 3; i++)
  {
    n += (float)a[i] * (float)a[i];
    g_imu.rest_gyro_mdps[i] = g[i] * 70;
  }
  g_imu.rest_norm_mg = (int32_t)(sqrtf(n) * 0.122f + 0.5f);
  return true;
}

/* Retourne true si l'IMU externe est prete pour les mesures */
bool Imu_Verifier(I2C_HandleTypeDef *bus)
{
  s_bus = bus;
  memset((void *)&g_imu, 0, sizeof g_imu);
  g_imu.selftest_a_ok = -1;
  g_imu.selftest_g_ok = -1;

  Journal("\r\n--- IMU STEVAL-MKI227KA (LSM6DSV16X) ---\r\n");

  g_imu.whoami_ref = ImuWhoAmI(IMU_ADDR_REF);
  g_imu.whoami_ext = ImuWhoAmI(IMU_ADDR_EXT);
  Journal("\r\n[IMU 1] Identifiants (WHO_AM_I)\r\n");
  Journal("    Temoin  0x6A : 0x%02X (attendu 0x6A) %s\r\n", g_imu.whoami_ref,
           g_imu.whoami_ref == IMU_ID_REF ? "OK" : "INATTENDU");
  Journal("    Externe 0x6B : 0x%02X (attendu 0x70) %s\r\n", g_imu.whoami_ext,
           g_imu.whoami_ext == IMU_ID_EXT ? "OK" : "ABSENTE");
  if (g_imu.whoami_ext != IMU_ID_EXT)
  {
    if ((g_imu.whoami_ref != IMU_ID_REF) && (g_imu.whoami_ref != 0u))
    {
      Journal("    Deux IMU semblent repondre a 0x6A : relier SDO/SA0 (broche 22) a 3,3 V.\r\n");
    }
    return false;
  }

  Journal("\r\n[IMU 2] Autotest, ne pas toucher la carte\r\n");
  HAL_Delay(1000);
  if (!ImuResetExt())
  {
    Journal("    ECHEC : ecriture des registres impossible\r\n");
    return false;
  }
  if (!ImuSelfTest())
  {
    Journal("    ECHEC : pas de donnee ou erreur I2C pendant l'autotest\r\n");
  }
  else
  {
    Journal("    Accelerometre X Y Z : %ld %ld %ld mg (50 a 1700) %s\r\n", (long)g_imu.selftest_a_mg[0],
             (long)g_imu.selftest_a_mg[1], (long)g_imu.selftest_a_mg[2], g_imu.selftest_a_ok == 1 ? "REUSSI" : "ECHEC");
    Journal("    Gyroscope     X Y Z : %ld %ld %ld dps (150 a 700) %s\r\n", (long)g_imu.selftest_g_dps[0],
             (long)g_imu.selftest_g_dps[1], (long)g_imu.selftest_g_dps[2], g_imu.selftest_g_ok == 1 ? "REUSSI" : "ECHEC");
  }

  if (!ImuStartExt()) { return false; }
  Journal("\r\n[IMU 3] Mesure au repos, ne pas toucher la carte\r\n");
  if (ImuRestCheck())
  {
    Journal("    Acceleration totale : %ld mg (proche de 1000)\r\n", (long)g_imu.rest_norm_mg);
    Journal("    Rotation X Y Z      : %ld %ld %ld mdps (proche de 0)\r\n", (long)g_imu.rest_gyro_mdps[0],
             (long)g_imu.rest_gyro_mdps[1], (long)g_imu.rest_gyro_mdps[2]);
  }
  else
  {
    Journal("    ECHEC : aucune donnee\r\n");
  }
  return true;
}

bool Imu_Ligne(I2C_HandleTypeDef *bus)
{
  s_bus = bus;
  if (!ImuReadSample(IMU_ADDR_EXT, &g_imu.ext)) { g_imu.errors++; return false; }
  g_imu.samples++;
  Journal("I;%lu;%ld;%ld;%ld;%ld;%ld;%ld\r\n", (unsigned long)HAL_GetTick(),
          (long)g_imu.ext.a_mg[0], (long)g_imu.ext.a_mg[1], (long)g_imu.ext.a_mg[2],
          (long)g_imu.ext.g_mdps[0], (long)g_imu.ext.g_mdps[1], (long)g_imu.ext.g_mdps[2]);
  return true;
}

/* ---- FIFO et orientation : registres du pilote ST lsm6dsv16x_reg.h ---- */
#define IMU_FUNC_CFG      0x01u   /* bit 7 : acces aux fonctions embarquees */
#define IMU_FIFO_CTRL3    0x09u
#define IMU_FIFO_CTRL4    0x0Au
#define IMU_FIFO_STATUS1  0x1Bu
#define IMU_TIMESTAMP0    0x40u
#define IMU_FUNCTIONS_EN  0x50u
#define IMU_FIFO_TAG      0x78u
#define IMU_EMB_EN_A      0x04u   /* page des fonctions embarquees */
#define IMU_EMB_FIFO_EN_A 0x44u
#define IMU_EMB_SFLP_ODR  0x5Eu
#define IMU_EMB_INIT_A    0x66u
#define IMU_MOTS_LOT      28u     /* 196 octets, environ 5 ms a 400 kHz */

bool Imu_FifoDemarrer(I2C_HandleTypeDef *bus)
{
  const uint8_t a = IMU_ADDR_EXT;
  uint8_t odr = 0, v = 0;
  s_bus = bus;
  bool ok = ImuWrite(a, IMU_FIFO_CTRL4, 0x00u) && ImuStartExt();      /* FIFO vide, 4 g, 2000 dps, 120 Hz */
  ok = ok && ImuWrite(a, IMU_FUNCTIONS_EN, 0x40u);                    /* horodatage */
  ok = ok && ImuWrite(a, IMU_FUNC_CFG, 0x80u);
  ok = ok && ImuRead(a, IMU_EMB_SFLP_ODR, &odr, 1);
  ok = ok && ImuWrite(a, IMU_EMB_SFLP_ODR, (uint8_t)((odr & 0xC7u) | (3u << 3)));  /* 120 Hz */
  ok = ok && ImuWrite(a, IMU_EMB_FIFO_EN_A, 0x02u);                   /* orientation dans la FIFO */
  ok = ok && ImuWrite(a, IMU_EMB_EN_A, 0x02u);                        /* SFLP en marche */
  ok = ok && ImuWrite(a, IMU_EMB_INIT_A, 0x02u);                      /* orientation remise a zero */
  ok = ok && ImuRead(a, IMU_EMB_EN_A, &v, 1) && (v == 0x02u);
  ok = ImuWrite(a, IMU_FUNC_CFG, 0x00u) && ok;                        /* toujours revenir a la page normale */
  ok = ok && ImuWrite(a, IMU_FIFO_CTRL3, 0x66u);                      /* rotation et acceleration a 120 Hz */
  return ok && ImuWrite(a, IMU_FIFO_CTRL4, 0x86u);                    /* une date sur 8, mode continu */
}

bool Imu_FifoVider(void)
{
  static uint8_t lot[IMU_MOTS_LOT * 7u];
  static char hexa[IMU_MOTS_LOT * 14u + 1u];
  static const char H[] = "0123456789ABCDEF";
  uint8_t st[2], ts[4];
  if (!ImuRead(IMU_ADDR_EXT, IMU_FIFO_STATUS1, st, 2) || !ImuRead(IMU_ADDR_EXT, IMU_TIMESTAMP0, ts, 4))
  {
    g_imu.errors++;
    return false;
  }
  uint32_t t = HAL_GetTick();
  uint32_t n = (uint32_t)st[0] | ((uint32_t)(st[1] & 0x01u) << 8);
  uint32_t date = (uint32_t)ts[0] | ((uint32_t)ts[1] << 8) | ((uint32_t)ts[2] << 16) | ((uint32_t)ts[3] << 24);
  Journal("F;%lu;%lu;%lu;%u;", (unsigned long)t, (unsigned long)date, (unsigned long)n, (st[1] & 0x48u) ? 1u : 0u);
  while (n > 0u)
  {
    uint32_t k = (n > IMU_MOTS_LOT) ? IMU_MOTS_LOT : n;
    if (!ImuRead(IMU_ADDR_EXT, IMU_FIFO_TAG, lot, (uint16_t)(k * 7u)))
    {
      g_imu.errors++;
      Journal("X\r\n");                                              /* ligne rejetee par le PC */
      return false;
    }
    for (uint32_t i = 0; i < k * 7u; i++) { hexa[2u * i] = H[lot[i] >> 4]; hexa[2u * i + 1u] = H[lot[i] & 15u]; }
    hexa[k * 14u] = 0;
    Journal("%s", hexa);
    n -= k;
  }
  Journal("\r\n");
  return true;
}
