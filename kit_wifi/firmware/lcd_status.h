/**
  * lcd_status : affichage du scanner 3D sur le LCD 800x480 du STM32N6570-DK
  * (version « caméra » : image plein écran, informations discrètes).
  *
  * Deux couches LTDC superposées :
  *   - couche 0 « fond »   : RGB565, 800x480, 768 000 octets à LCD_LAYER_0_ADDRESS (0x34200000).
  *                           Image de la caméra quand elle est branchée (voir scan3d_camera.h),
  *                           sinon carte de profondeur simulée agrandie en plein écran ;
  *   - couche 1 « statut » : ARGB4444, 800x480, 768 000 octets à LCD_LAYER_1_ADDRESS (0x342C0000).
  *                           Transparente, sauf :
  *                             . un bandeau d'une ligne en bas (toujours affiché) : état Wi-Fi,
  *                               RSSI, débit, trames/s, images/s de la caméra, ou le message
  *                               d'erreur en cours ;
  *                             . un menu à droite, au choix : « Connexion » ou « Camera ».
  * Le bouton USER1 du DK fait défiler : bandeau seul -> Connexion -> Camera -> bandeau seul
  * (géré par scan3d_demo.c, qui passe la vue voulue à LcdStatus_Draw).
  *
  * Les deux framebuffers sont en RAM interne AXISRAM3-6 (0x34200000-0x343BFFFF, 1,75 Mo),
  * allumées par LcdStatus_Init() ; la RAM du programme (AXISRAM1/2) n'est pas touchée.
  *
  * Ressources occupées (toutes internes au DK, aucune broche Arduino) :
  *   - LTDC (couches 1 et 2) + dalle RK050HR18 (BSP stm32n6570_discovery_lcd.c) ;
  *   - GPIO : PA0 PA1 PA2 PA7 PA8 PA15, PB2 PB4 PB11-PB15, PD8 PD9 PD15, PE1 PE11,
  *            PG0 PG1 PG6 PG8 PG11 PG12 PG13, PH3 PH4 PH6, PQ3 PQ4 PQ6 ;
  *   - horloge : IC16 <- PLL4 / 64 = 25 MHz (MX_LTDC_ClockConfig redéfini ici) ;
  *   - RIF : LTDC1 et LTDC2 (un port maître AXI par couche) sécurisés/privilégiés ;
  *           LTDC, LTDCL1, LTDCL2 esclaves sécurisés ;
  *   - DMA2D : horloge activée par le BSP, non utilisé (dessin au CPU).
  */
#ifndef LCD_STATUS_H
#define LCD_STATUS_H

#include <stdint.h>

#define LCD_STATUS_LARGEUR   800U
#define LCD_STATUS_HAUTEUR   480U

typedef enum
{
  LCD_NEUTRE = 0,   /* blanc */
  LCD_OK,           /* vert */
  LCD_ATTENTION,    /* orange */
  LCD_ERREUR,       /* rouge */
  LCD_DISCRET       /* gris */
} LcdNiveau_t;

typedef struct
{
  const char *wifi;        LcdNiveau_t wifi_niv;    /* "connecte", "connexion..." */
  const char *ssid;
  char ip[20];                                       /* "-" si pas d'adresse */
  int32_t rssi_dbm;                                  /* 0 = inconnu */
  const char *pc;                                    /* "10.62.127.8:5002" */
  const char *lien;        LcdNiveau_t lien_niv;    /* état de la liaison PC */
  uint32_t trames;                                   /* trames envoyées */
  uint32_t sautees;                                  /* trames du capteur non envoyées */
  uint32_t debit_kbps;                               /* débit utile en kbit/s */
  uint32_t trames_par_s_x10;                         /* 300 = 30,0 trames/s */
  uint32_t erreurs;
  uint32_t reconnexions;
  const char *message;     LcdNiveau_t message_niv; /* bandeau du bas, NULL = rien */
  /* Caméra (voir scan3d_camera.h) */
  uint32_t cam_branchee;
  uint32_t cam_largeur, cam_hauteur;
  uint32_t cam_ips_x10;                              /* 300 = 30,0 images/s */
  uint32_t cam_perdues;
  uint32_t cam_erreurs;
  uint32_t cam_lumiere;                              /* 0 inconnue, 1 OK, 2 faible */
} LcdStatus_t;

typedef enum
{
  LCD_VUE_BANDEAU = 0,     /* image + bandeau d'une ligne en bas */
  LCD_VUE_CONNEXION,       /* + menu Connexion à droite */
  LCD_VUE_CAMERA,          /* + menu Camera à droite */
  LCD_VUE_NB
} LcdVue_t;

/* Allume la RAM des framebuffers, l'écran et les deux couches. 0 = OK, <0 = échec. */
int32_t LcdStatus_Init(void);

/* Redessine la couche de statut (2 à 5 fois par seconde, ou dès un appui sur le bouton).
 * ferme_dans_s : secondes avant fermeture automatique du menu (0 = pas de compte à rebours). */
void LcdStatus_Draw(const LcdStatus_t *s, LcdVue_t vue, uint32_t ferme_dans_s);

uint16_t *LcdStatus_Fond(void);

void LcdStatus_FondMire(void);

/* Carte de profondeur simulée, agrandie en plein écran (14x11 pixels par zone pour 54x42). */
void LcdStatus_FondProfondeur(const uint8_t *zones, uint32_t largeur, uint32_t hauteur, uint32_t pas);

/* Le fond est désormais écrit par un autre maître (DCMIPP) : le CPU n'y touche plus,
 * et ses lignes de cache sont nettoyées puis invalidées une dernière fois. */
void LcdStatus_FondExterne(void);

#endif /* LCD_STATUS_H */
