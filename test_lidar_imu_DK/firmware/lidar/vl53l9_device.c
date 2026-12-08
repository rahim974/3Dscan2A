/*
 * vl53l9_device.c (version STM32N6570-DK, lidar en I2C sur D14/D15)
 * Remplace Utilities/vl53l9-common/vl53l9/vl53l9_device.c du paquet ST.
 *
 * Montage d'essai : STEVAL-VL53L9 en fils, XSHUT sur D7 (PD6), INTR sur D4 (PH5),
 * oscillateur 12 MHz de la carte d'évaluation.
 * Carte fille A : XSHUT sur D8 (PE7), oscillateur 24 MHz -> changer
 * LIDAR_XSHUT_* et LIDAR_HORLOGE_HZ (voir lidar_test.h).
 * .bus est renseigné par Lidar_Test() (handle de bus_i2c1.c).
 */
#include "vl53l9_device.h"
#include "main.h"
#include "lidar_test.h"

vl53l9_device_t device[NB_DEVICES] = { {
    .bus = NULL,
    .bus_type = PLATFORM_BUS_I2C,
    .bus_property = PLATFORM_BUS_PROPERTY_NONE,
    .address = VL53L9_DEFAULT_ADDRESS,      /* 0x52 en 8 bits = 0x29 en 7 bits */
    .vdda = VDDA_2V8,                       /* LDO 2,8 V de la STEVAL-VL53L9 */
    .vddio = VDDIO_1V8,                     /* IOVDD côté capteur : 1,8 V (J3 ne change que le côté hôte) */
    .ext_clock = LIDAR_HORLOGE_HZ,
    .instance_id = 0U,
    .xshut = { .pin = LIDAR_XSHUT_PIN, .port = LIDAR_XSHUT_PORT },
    .intr = { .pin = LIDAR_INTR_PIN, .port = LIDAR_INTR_PORT },
} };
