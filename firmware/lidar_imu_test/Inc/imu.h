#ifndef IMU_H
#define IMU_H
#include "main.h"
#include <stdbool.h>

typedef struct
{
  int32_t a_mg[3];
  int32_t g_mdps[3];
  int32_t temp_cdeg;
} ImuSample;

typedef struct
{
  uint8_t  whoami_ref;        /* 0x6A attendu */
  uint8_t  whoami_ext;        /* 0x70 attendu */
  int32_t  selftest_a_mg[3];  /* 50 a 1700 attendu */
  int32_t  selftest_g_dps[3]; /* 150 a 700 attendu */
  int32_t  selftest_a_ok;     /* 1 = reussi, 0 = echec, -1 = pas fait */
  int32_t  selftest_g_ok;
  int32_t  rest_norm_mg;      /* proche de 1000 au repos */
  int32_t  rest_gyro_mdps[3]; /* proche de 0 au repos */
  ImuSample ext;
  uint32_t samples;
  uint32_t errors;
} ImuTestResult;

extern volatile ImuTestResult g_imu;

/* Identifiant, autotest et mesure au repos. Vrai si l'IMU est prete a mesurer. */
bool Imu_Verifier(I2C_HandleTypeDef *bus);

/* Lit une mesure et envoie une ligne I;t_ms;ax;ay;az;gx;gy;gz (mg, mdps). */
bool Imu_Ligne(I2C_HandleTypeDef *bus);

#endif
