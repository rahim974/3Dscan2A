/**
  * Prise caméra de la démo Scanner 3D : ce que le module caméra (IMX335, code de Seb)
  * doit faire pour s'afficher sur l'écran du DK. Rien d'autre dans la démo ne dépend
  * de la caméra : tant que Scan3D_CameraBranchee() n'est pas appelée, le fond d'écran
  * reste la carte de profondeur simulée et le menu Caméra affiche « non branchee ».
  *
  * Côté caméra, trois choses :
  *  1. écrire chaque image en RGB565, 800x480, pas de ligne 1600 octets, à l'adresse
  *     Scan3D_CameraFond() (= LCD_LAYER_0_ADDRESS, 0x34200000, en AXISRAM3-6 déjà
  *     allumée par l'écran). C'est la sortie du pipe 1 DCMIPP de Seb telle quelle.
  *     Le DCMIPP doit être déclaré maître RIF sécurisé/privilégié (comme le LTDC) ;
  *  2. appeler Scan3D_CameraBranchee(largeur, hauteur) une fois le flux démarré :
  *     la démo arrête alors de dessiner le fond ;
  *  3. tenir à jour s3d_camera (compteurs) : images++ à chaque fin d'image (on peut le
  *     faire dans l'interruption DCMIPP), perdues, erreurs, et lumiere si l'ISP la connaît.
  *     La démo calcule les images/s elle-même.
  *
  * Contraintes du projet Wi-Fi à respecter par le module caméra :
  *  - les tâches Wi-Fi (40 pour la démo, 24 à 55 pour le pilote) restent prioritaires :
  *    tâche caméra / ISP sous 40 (réseau), par exemple 14, entre l'écran (12) et le capteur (18) ;
  *  - interruptions DCMIPP/CSI à une priorité numérique >= 5 (5 = celles du Wi-Fi et
  *    limite FreeRTOS configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY), 8 conseillé ;
  *  - HAL_GetTick() vient de TIM6 (pas du SysTick, pris par FreeRTOS) : HAL_Delay marche ;
  *  - horloges : PLL1 = 1600 MHz dans ce projet (1200 MHz chez Seb) : diviseurs IC17
  *    (DCMIPP) et IC18 (CSI) à recalculer, par exemple IC17 = PLL1/5 = 320 MHz ou /6 = 267 MHz
  *    (Seb : 300 MHz) et IC18 = PLL1/80 = 20 MHz (Seb : 1200/60), à valider ;
  *  - le CPU ne doit plus écrire dans le fond une fois la caméra branchée.
  */
#ifndef SCAN3D_CAMERA_H
#define SCAN3D_CAMERA_H

#include <stdint.h>

typedef enum
{
  S3D_LUMIERE_INCONNUE = 0,
  S3D_LUMIERE_OK,
  S3D_LUMIERE_FAIBLE        /* exposition longue ou gain élevé : flou de bougé, bruit */
} S3dLumiere_t;

typedef struct
{
  volatile uint32_t branchee;   /* mis à 1 par Scan3D_CameraBranchee() */
  volatile uint32_t largeur;
  volatile uint32_t hauteur;
  volatile uint32_t images;     /* +1 à chaque image reçue */
  volatile uint32_t perdues;    /* images perdues (débordement, etc.) */
  volatile uint32_t erreurs;    /* erreurs CSI / DCMIPP */
  volatile uint32_t lumiere;    /* S3dLumiere_t */
} S3dCamera_t;

extern S3dCamera_t s3d_camera;

/* Adresse du fond d'écran (RGB565 800x480) où la caméra écrit ses images. */
uint16_t *Scan3D_CameraFond(void);

/* Démarre la tâche caméra IMX335 (scan3d_camera_imx335.c). Sans caméra, la démo continue. */
void Scan3D_CameraStart(void);

/* Photo figée (pipe 2 du DCMIPP, sans toucher à l'affichage) : 800x600 RGB565, donc au
 * format 4:3 du capteur (l'écran 800x480 étire l'image). */
#define S3D_PHOTO_W   800U
#define S3D_PHOTO_H   600U
#define S3D_PHOTO_OCTETS (S3D_PHOTO_W * S3D_PHOTO_H * 2U)
void Scan3D_PhotoDemander(void);               /* bouton ou console ; ignorée si une photo est en cours */
/* NULL tant qu'aucune photo n'est prête ; sinon *taille octets, *jpeg = 1 si JPEG, 0 si RGB565 brut */
const uint8_t *Scan3D_PhotoPrete(uint32_t *taille, uint32_t *jpeg);
/* Flux couleur JPEG (320x240 par défaut) : NULL si aucune nouvelle image ; sinon à libérer après l'envoi */
const uint8_t *Scan3D_FluxPret(uint32_t *taille, uint32_t *t_ms, uint32_t *numero, uint16_t *l, uint16_t *h);
void Scan3D_FluxLiberer(void);
void Scan3D_PhotoLiberer(void);                /* après l'envoi */

/* À appeler une fois le flux caméra démarré. */
void Scan3D_CameraBranchee(uint32_t largeur, uint32_t hauteur);

#endif /* SCAN3D_CAMERA_H */
