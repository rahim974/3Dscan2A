/*
 * bus_i3c1.h
 * I3C1 du STM32N6570-DK sur les mêmes broches que l'I2C1 (PH9 = SCL = D15,
 * PC1 = SDA = D14), pour lire le lidar VL53L9CX bien plus vite qu'en I2C.
 * Reprend la méthode du projet ST vl53l9-stm32n6570-dk : contrôleur I3C,
 * RSTDAA + ENTDAA à ~1 MHz, puis transferts privés en push-pull.
 *
 * Bus mixte : la caméra IMX335 (I2C classique) reste sur le bus. En push-pull,
 * SCL ne reste haut que 40 ns : les circuits I2C (filtre 50 ns) ne voient rien.
 */
#ifndef BUS_I3C1_H
#define BUS_I3C1_H

#include "main.h"

/* 1 : lidar seul sur l'I3C2, broches du connecteur STMod+ (SCL = PH7 = broche 8,
 *     SDA = PC11 = broche 11, GND broche 5 ou 16), et la caméra garde l'I2C1 de ST.
 * 0 : lidar sur D14/D15 avec la caméra (bus mixte I3C1 : ne marche pas avec le
 *     module caméra branché, SDA perturbée en lecture). */
#ifndef BUS_I3C_SEPARE
#define BUS_I3C_SEPARE  1
#endif
/* Bus D14/D15 seulement : 1 si le module caméra reste branché (SCL haut 40 ns pour que
 * ses circuits I2C ignorent l'I3C), 0 sans caméra (réglage symétrique de ST, plus rapide). */
#ifndef I3C1_BUS_MIXTE
#define I3C1_BUS_MIXTE  0
#endif

#ifdef HAL_I3C_MODULE_ENABLED

/* Configure les broches et le contrôleur I3C1 (ferme l'I2C1 avant).
 * f_pp_hz : vitesse des transferts push-pull (ex. 2500000 ou 10000000).
 * Retourne NULL en cas d'échec. */
I3C_HandleTypeDef *BusI3C1_Ouvrir(uint32_t f_pp_hz);

/* RSTDAA puis ENTDAA à ~1 MHz : donne l'adresse dynamique adr7 au premier
 * capteur qui répond, puis repasse à f_pp_hz. Retourne le nombre de
 * capteurs adressés (0 = aucun), ou -1 en cas d'erreur du contrôleur.
 * *pid reçoit l'identifiant (48 bits) du premier capteur. */
int BusI3C1_AdresseDynamique(uint8_t adr7, uint32_t f_pp_hz, uint64_t *pid);

/* Transferts privés : écriture de reg (16 bits, poids fort d'abord) puis lecture
 * ou écriture de n octets. Retourne 0 si OK, sinon négatif. */
int BusI3C1_Lire(uint8_t adr7, uint16_t reg, uint8_t *d, uint32_t n);
int BusI3C1_Ecrire(uint8_t adr7, uint16_t reg, const uint8_t *d, uint32_t n);

/* Dernière erreur du contrôleur (HAL_I3C_GetError), pour le diagnostic. */
uint32_t BusI3C1_Erreur(void);

/* Change la vitesse push-pull (réinitialise le contrôleur, le capteur garde
 * son adresse dynamique). Retourne 0 si OK. */
int BusI3C1_Vitesse(uint32_t f_pp_hz);
uint32_t BusI3C1_VitesseActuelle(void);

/* Nombre de réinitialisations après erreur depuis le démarrage (diagnostic). */
uint32_t BusI3C1_NbReprises(void);

/* Circuits I2C classiques sur le même bus (caméra IMX335), pour IMX335_IO_t :
 * adresse 8 bits, registre 16 bits. Partagent un verrou avec le lidar. */
int32_t BusI3C1_I2C_Init(void);
int32_t BusI3C1_I2C_DeInit(void);
int32_t BusI3C1_I2C_Lire16(uint16_t adr8, uint16_t reg, uint8_t *d, uint16_t n);
int32_t BusI3C1_I2C_Ecrire16(uint16_t adr8, uint16_t reg, uint8_t *d, uint16_t n);

/* Libère l'I3C1 (les broches peuvent ensuite repasser en I2C1). */
void BusI3C1_Fermer(void);

#endif /* HAL_I3C_MODULE_ENABLED */
#endif
