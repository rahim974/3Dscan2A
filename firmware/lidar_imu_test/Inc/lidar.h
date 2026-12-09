#ifndef LIDAR_H_
#define LIDAR_H_
#include "main.h"
#include <stdbool.h>

/* Cablage (SDA = D14, SCL = D15 et AP CLK = D9 : voir bus_i2c1.c) */
#define LIDAR_XSHUT_PORT   GPIOD          /* D7 = PD6 */
#define LIDAR_XSHUT_PIN    GPIO_PIN_6
#define LIDAR_INTR_PORT    GPIOH          /* D4 = PH5 */
#define LIDAR_INTR_PIN     GPIO_PIN_5
#define LIDAR_HORLOGE_HZ   12500000U      /* fournie par la STM32, remplacee par la valeur reelle au demarrage */

extern uint32_t s_nb_nack;                /* acces I2C au lidar a recommencer, vl53l9_platform_n6.c */

void Lidar_Preparer(void);                       /* coupe le ToF de la camera, lance AP CLK, XSHUT a 0 */
bool Lidar_Detecter(I2C_HandleTypeDef *bus);     /* XSHUT a 1 et recherche a 0x29 */
bool Lidar_Demarrer(I2C_HandleTypeDef *bus);     /* firmware, etalonnage, mesures */
void Lidar_Bus(I2C_HandleTypeDef *bus);          /* a rappeler si la vitesse du bus change */

/* Mesure, lit et etalonne une image, puis envoie :
 *   L;t_ms;n;temp;err;centre;valides;min;max;lecture_ms;periode_ms;calcul_us;nack
 *   C;n;54;42;d0;d1;...      distances en mm, 0 = zone invalide
 * t_prec : date de l'image precedente, 0 pour la premiere. */
bool Lidar_Trame(uint32_t *t_prec);

/* Programme scan : fonction appelee juste apres la lecture du lidar (NULL = aucune).
 * Dans ce cas, une ligne E;n;t_declenchement;t_image_prete precede la ligne L. */
extern bool (*Lidar_ApresLecture)(void);

#endif
