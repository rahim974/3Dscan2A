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

/* Mesures en continu dans la memoire FIFO de l'IMU (120 Hz) : elle les garde pendant
 * que le lidar occupe le bus. Contenu : rotation, acceleration, orientation calculee
 * par l'IMU (SFLP, 6 axes) et date. */
bool Imu_FifoDemarrer(I2C_HandleTypeDef *bus);

/* Vide la FIFO et l'envoie telle quelle :
 *   F;t_ms;date_imu;mots;perte;hexa
 * t_ms et date_imu (pas de 21,75 us) sont lus au meme moment. perte = 1 si la FIFO a deborde.
 * Un mot = 7 octets : etiquette puis 3 valeurs de 16 bits, decodes sur le PC. */
bool Imu_FifoVider(void);

#endif
