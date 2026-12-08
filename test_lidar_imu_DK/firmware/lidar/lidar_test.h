/*
 * lidar_test.h
 * Premier essai du VL53L9CX (STEVAL-VL53L9) sur le STM32N6570-DK, en I2C sur D14/D15,
 * avec le driver ST X-CUBE-53L9A1 et la couche plateforme vl53l9_platform_n6.c.
 *
 * Démarre le capteur (chargement du firmware), lit quelques trames 54 x 42 et affiche,
 * pour chacune, le numéro, la température, le statut et la distance brute du centre.
 * La distance est "brute" : avant l'étalonnage fait par la bibliothèque de
 * post-traitement de ST (vl53l9-transform-c), qui n'est pas encore intégrée.
 */
#ifndef LIDAR_TEST_H
#define LIDAR_TEST_H

#include "main.h"

/* ---- Câblage (montage d'essai) ---- */
#define LIDAR_XSHUT_PORT   GPIOD          /* D7 = PD6 ; carte A : D8 = GPIOE / GPIO_PIN_7 */
#define LIDAR_XSHUT_PIN    GPIO_PIN_6
#define LIDAR_INTR_PORT    GPIOH          /* D4 = PH5 */
#define LIDAR_INTR_PIN     GPIO_PIN_5
#define LIDAR_HORLOGE_HZ   12000000U      /* oscillateur de la STEVAL-VL53L9 ; carte A : 24000000U */

/* ---- Réglages ---- */
#ifndef LIDAR_I2C_HZ
#define LIDAR_I2C_HZ       100000U        /* 100 kHz : erreurs de bus (BERR) à 400 kHz en fils, à côté de l'horloge AP_CLK */
#endif

/* Lance l'essai : nb_trames trames, puis arrête le capteur.
 * Retourne 0 si tout s'est bien passé, sinon le code d'erreur du driver (négatif)
 * ou -100 - étape (voir la console). Durée : quelques secondes. */
int Lidar_Test(uint32_t nb_trames);

#endif
