/* Boîte noire : garde la cause d'un arrêt dans les registres de sauvegarde (TAMP), qui
 * survivent au reset, et l'écrit sur la console au démarrage suivant. */
#ifndef S3D_BOITE_NOIRE_H
#define S3D_BOITE_NOIRE_H
#include <stdint.h>

enum { S3D_HARDFAULT = 1, S3D_MEMMANAGE, S3D_BUSFAULT, S3D_USAGEFAULT, S3D_SECUREFAULT, S3D_ASSERT, S3D_ERROR_HANDLER };

/* Note la cause puis redémarre la carte (module Wi-Fi coupé). Ne revient pas. */
void s3d_faute(uint32_t code, uint32_t valeur, uint32_t adresse);
/* Au démarrage : écrit la cause précédente, puis l'efface. */
void s3d_boite_noire_lire(void);
/* Erreurs SPI matérielles vues (au lieu de figer la carte, voir spi_port.c). */
extern volatile uint32_t s3d_spi_erreurs, s3d_spi_dernier_code;
#endif
