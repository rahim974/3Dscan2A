/*
 * capteurs_test.h
 * Premier test du lidar (STEVAL-VL53L9) et de l'IMU (STEVAL-MKI227KA) câblés
 * en fils sur l'Arduino du STM32N6570-DK, carte Wi-Fi X-NUCLEO-67W61M1 en place.
 *
 * Câblage attendu :
 *   lidar P3V3 / GND -> 3V3 / GND        IMU VDD, VDDIO, CS -> 3V3 ; GND, SDO -> GND
 *   lidar SCL, IMU SCL -> D15 (PH9)      lidar SDA, IMU SDA -> D14 (PC1)   (I2C1)
 *   lidar XSHUT -> D7 (PD6)              lidar INTR -> D4 (PH5)
 *   cavalier J3 du lidar sur 3V3 (HOST_IOVDD = 3,3 V)
 */
#ifndef CAPTEURS_TEST_H
#define CAPTEURS_TEST_H

#include <stdint.h>

/* Résultat du test, un bit par point validé */
#define CAPT_OK_IMU_PRESENT    (1U << 0)  /* l'IMU répond à 0x6A ou 0x6B           */
#define CAPT_OK_IMU_WHOAMI     (1U << 1)  /* WHO_AM_I = 0x70                         */
#define CAPT_OK_IMU_GRAVITE    (1U << 2)  /* norme de l'accélération proche de 1 g   */
#define CAPT_OK_LIDAR_PRESENT  (1U << 3)  /* le lidar répond à 0x29, XSHUT à 1      */
#define CAPT_OK_LIDAR_XSHUT    (1U << 4)  /* le lidar se tait quand XSHUT est à 0    */

/* Lance le test et l'affiche sur la console (USART1, 921600 bauds).
 * Durée : environ 1 s. Laisse XSHUT à 1 (lidar alimenté) et l'I2C1 ouvert.
 * Retourne la combinaison des bits CAPT_OK_xxx. */
uint32_t Capteurs_Test(void);

#endif
