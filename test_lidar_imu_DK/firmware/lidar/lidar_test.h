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
/* Bus du lidar : 0 = I2C (D14/D15, lent mais sûr), 1 = I3C sur les mêmes fils.
 * En I3C, débrancher le module caméra (IMX335 + IMU en I2C classique sur le bus). */
#ifndef LIDAR_BUS_I3C
#define LIDAR_BUS_I3C      0
#endif
#ifndef LIDAR_I3C_HZ
#define LIDAR_I3C_HZ       1000000U       /* départ push-pull (SCL haut 40 ns, bus mixte) ; Lidar_Test monte ensuite par paliers jusqu à 12,5 MHz */
#endif
#define LIDAR_I3C_ADRESSE  0x52U          /* adresse dynamique 7 bits, comme le projet ST */
#ifndef LIDAR_I2C_HZ
#define LIDAR_I2C_HZ       100000U        /* 100 kHz : erreurs de bus (BERR) à 400 kHz en fils, à côté de l'horloge AP_CLK */
#endif

/* Lance l'essai : nb_trames trames, puis arrête le capteur.
 * Retourne 0 si tout s'est bien passé, sinon le code d'erreur du driver (négatif)
 * ou -100 - étape (voir la console). Durée : quelques secondes. */
int Lidar_Test(uint32_t nb_trames);

/* ---- Flux continu (démo Wi-Fi) ----
 * Après un Lidar_Test() réussi (capteur initialisé puis arrêté), relance les mesures.
 * Retourne 0 si le flux est démarré, sinon négatif (lidar absent ou en panne). */
int Lidar_Flux_Demarrer(void);

/* Déclenche et lit une trame, puis remplit zones[] au format des trames Scan3D :
 * largeur*hauteur zones de 4 octets { uint16 distance, uint8 confiance, uint8 statut }
 * (statut 5 = valide, 0 = zone marquée invalide par le capteur ; distance brute,
 * avant l'étalonnage ST). Si la résolution du capteur diffère, les zones en trop
 * restent à 0. *compteur reçoit le numéro de trame du capteur.
 * Retourne 0 si OK, sinon négatif. Bloquant (~1,5 s par trame en I2C 100 kHz). */
int Lidar_Flux_Lire(uint8_t *zones, uint32_t largeur, uint32_t hauteur, uint32_t *compteur);

/* Nuage de points + petite carte de profondeur sur le fond RGB565 800x480 de l'écran.
 * zones : largeur x hauteur zones de pas octets (distance LE, confiance, statut 5 = valide). */
void Lidar_Ecran_Dessiner(uint16_t *fond, const uint8_t *zones, uint32_t largeur, uint32_t hauteur, uint32_t pas);

/* Petite carte de profondeur 2D en haut à gauche de la couche de statut (ARGB4444),
 * par-dessus l'image de la caméra. */
void Lidar_Ecran_Incrustation(uint16_t *statut, const uint8_t *zones, uint32_t largeur, uint32_t hauteur, uint32_t pas);

#endif
