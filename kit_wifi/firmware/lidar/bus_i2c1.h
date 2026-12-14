/*
 * bus_i2c1.h
 * Bus I2C1 du STM32N6570-DK (PH9 = SCL = D15, PC1 = SDA = D14), partagé par
 * l'IMU, le lidar (en I2C) et, sur le kit, le capteur de la caméra IMX335.
 */
#ifndef BUS_I2C1_H
#define BUS_I2C1_H

#include "main.h"

/* Initialise l'I2C1 à la fréquence demandée (100000 ou 400000), ou le
 * réinitialise si la fréquence change. Retourne NULL en cas d'échec. */
I2C_HandleTypeDef *BusI2C1_Ouvrir(uint32_t frequence_hz);

/* Libère l'I2C1 (pour laisser le BSP de la caméra le reprendre). */
void BusI2C1_Fermer(void);

/* Met TOF_LPn (PQ5 du connecteur caméra) à 0 pour retirer du bus le ToF
 * VL53L5CX du module caméra B-CAMS-IMX, qui répond lui aussi à 0x29. */
void BusI2C1_CouperTofCamera(void);

/* Horloge AP_CLK du lidar : TIM1_CH4 sur PE14 (D9 Arduino), 12,5 MHz exacts
 * à partir de TIMG = 200 MHz. Retourne la fréquence en Hz (0 si échec).
 * Peut être appelée plusieurs fois (ne démarre qu'une fois). */
uint32_t HorlogeLidar_Demarrer(void);

#endif
