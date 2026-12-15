/**
  * Démo Scanner 3D sur STM32N6570-DK + X-NUCLEO-67W61M1 (sans console, sur batterie).
  * Version « caméra » : découverte du PC avec code secret, image plein écran (caméra
  * quand elle est branchée, voir scan3d_camera.h), bandeau discret et deux menus
  * (Connexion, Camera) au bouton USER1.
  *
  * Trois tâches indépendantes, comme dans le futur scanner :
  *  - « capteur » (simulé) : produit 30 trames/s de 54x42 zones (4 octets/zone, ~9 Ko),
  *    quoi qu'il arrive au réseau ;
  *  - « reseau » : Wi-Fi, découverte du PC (UDP 5003, voir s3d_decouverte.h), puis TCP
  *    vers le PC : envoie la dernière trame disponible.
  *    Si l'envoi est plus lent que le capteur, des trames sont sautées (comptées) ;
  *    en cas d'erreur : fermeture du socket, nouvelle connexion ;
  *  - « ecran » : rafraîchit l'écran 4 fois par seconde (fond + bandeau + menu),
  *    sans jamais attendre le réseau. Il sert aussi de chien de garde : si la tâche
  *    réseau est bloquée plus de 20 s dans un appel du pilote Wi-Fi, il redémarre la carte.
  * Les messages sont aussi écrits sur la console ST-LINK (921600 bauds).
  *
  * Format d'une trame (petit-boutiste) :
  *   en-tête 20 octets : "S3DF" | uint32 numéro | uint32 temps_ms | uint16 largeur |
  *                       uint16 hauteur | uint32 taille_données
  *   données : largeur*hauteur zones de { uint16 distance_mm, uint8 confiance, uint8 statut }
  */
#include <string.h>
#include <stdio.h>
#include <inttypes.h>

#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "w6x_api.h"
#include "logging.h"
#include "shell.h"
#include <stdlib.h>

#include "scan3d_demo.h"
#include "scan3d_camera.h"
#include "s3d_decouverte.h"
#include "s3d_boite_noire.h"
#include "lcd_status.h"
#include "lidar_test.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#else
#error "Copier wifi_secrets_template.h en wifi_secrets.h et le remplir (fichier ignoré par git)."
#endif
/* Deux façons de trouver le PC :
 *  - par défaut, découverte avec le code secret SCAN3D_SECRET (le PC lance
 *    recepteur_scan3d.py --secret <code>) ;
 *  - si SCAN3D_PC_IP est défini : IP fixe, comme la v7 (pas de découverte). */
#if !defined(SCAN3D_PC_IP) && !defined(SCAN3D_SECRET)
#error "wifi_secrets.h : définir SCAN3D_SECRET (découverte du PC) ou SCAN3D_PC_IP (IP fixe)."
#endif
#ifndef SCAN3D_PC_PORT
#define SCAN3D_PC_PORT 5002
#endif
#if defined(SCAN3D_SECRET)
_Static_assert(sizeof(SCAN3D_SECRET) > 8U, "SCAN3D_SECRET : au moins 8 caractères");
#endif

#define S3D_STR_(x)         #x
#define S3D_STR(x)          S3D_STR_(x)

#define SCAN_W              54U
#define SCAN_H              42U
#define ZONE_BYTES          4U
#define PAYLOAD_SIZE        (SCAN_W * SCAN_H * ZONE_BYTES)
#define HEADER_SIZE         20U
#define FRAME_SIZE          (HEADER_SIZE + PAYLOAD_SIZE)
#define FRAME_PERIOD_MS     33U          /* ~30 trames/s, cadence visée du lidar */
#define LCD_PERIOD_MS       100U   /* 10 images/s : nuage du lidar */
#define ECRAN_PERIOD_MS     50U
#define BOUTON_PERIOD_MS    20U          /* lecture du bouton, tâche à part */
#define BOUTON_LONG         40U          /* 40 x 20 ms = 0,8 s : photo */
#define BOUTON_STABLE       2U           /* anti-rebond : 2 lectures identiques */
#define MENU_FERMETURE_MS   10000U       /* un menu se referme seul après 10 s */
#define DECOUVERTE_ESSAI_MS 1000U        /* une question toutes les secondes */
#define DECOUVERTE_MAX_MS   10000U       /* puis message d'erreur et nouvel essai */
/* Bouton USER1 du STM32N6570-DK (B2) : PC13, actif à l'état haut (BSP du DK).
 * Lu par scrutation : aucune interruption de plus (USER_BUTTON du projet CLI est PE7,
 * broche Arduino D8, sans bouton sur le DK). */
#define BOUTON_PORT         GPIOC
#define BOUTON_PIN          GPIO_PIN_13
#define SEND_TIMEOUT_MS     3000
#define WATCHDOG_MS         20000U
#define ECHECS_NCP_MAX      3U           /* échecs AT consécutifs avant redémarrage */
/* Les requêtes AT (ex. RSSI) pendant le flux TCP ont coïncidé avec des trames nulles puis
 * le blocage du module (firmware NCP 2.0.89) : désactivées pendant l'envoi par défaut. */
/* SCAN3D_ECRAN=0 : LTDC jamais initialisé (diagnostic : flux Wi-Fi sans écran) */
#ifndef SCAN3D_ECRAN
#define SCAN3D_ECRAN 1
#endif
/* Réseau : la carte crée son propre Wi-Fi (point d'accès SCAN3D_AP_SSID) et le PC s'y
 * connecte, sans box ni partage de connexion. Essai du 02/12 : environ 88 trames/s
 * régulières, contre environ 31 trames/s en rafales via le partage d'un iPhone. */
#ifndef SCAN3D_AP_SSID
#define SCAN3D_AP_SSID "Scan3D-DK"
#endif
#if !defined(SCAN3D_AP_PASSWORD) && defined(SCAN3D_WIFI_PASSWORD)
#define SCAN3D_AP_PASSWORD SCAN3D_WIFI_PASSWORD   /* anciens fichiers secrets */
#endif
#ifndef SCAN3D_AP_PASSWORD
#error "wifi_secrets.h : définir SCAN3D_AP_PASSWORD (mot de passe du réseau Scan3D-DK)."
#endif
#ifndef SCAN3D_AP_CANAL
#define SCAN3D_AP_CANAL 6U
#endif
_Static_assert(sizeof(SCAN3D_AP_PASSWORD) > 8U, "SCAN3D_AP_PASSWORD : au moins 8 caractères (WPA2)");

/* Priorités : la tâche réseau tourne à la même priorité que la tâche iperf de ST (40,
 * au-dessus des tâches du pilote W6X à 24) : iperf tient 60 s sans décrochage alors
 * qu'à 16 la démo décrochait en quelques secondes. Capteur et écran restent en dessous. */
#define PRIO_CAPTEUR        18U
#define PRIO_RESEAU         40U
#define PRIO_BOUTON         30U          /* au-dessus du capteur, sous le réseau */
#define PRIO_ECRAN          12U

static uint8_t trame_capteur[FRAME_SIZE];   /* écrite par le capteur (sous mutex) */
static uint8_t trame_envoi[FRAME_SIZE];     /* copie envoyée par la tâche réseau */
static uint8_t trame_ecran[FRAME_SIZE];     /* copie affichée par la tâche écran */
static SemaphoreHandle_t mtx;
static TaskHandle_t h_reseau, h_capteur, h_ecran;
static volatile uint32_t ecran_actif = SCAN3D_ECRAN;          /* commande console : s3d_ecran 0|1 */
/* Envois par blocs de 1520 octets (= W61_MAX_SPI_XFER, comme iperf) : avec des appels de 9 Ko,
 * des trames entières arrivaient à zéro ; avec 1520, plus aucune (essai du 24/11/2026). */
static volatile uint32_t taille_envoi = 1520U;     /* commande console : s3d_bloc <octets> */
/* Envoi continu : le capteur simulé produit en permanence et la tâche réseau envoie la
 * dernière trame dès que l'envoi précédent est fini (~30 trames/s, ~2,2 Mbit/s).
 * Avec des pauses de 33 ms entre trames, le module (firmware 2.0.89) décroche en 3 à 25 s ;
 * en continu (comme iperf), 333 s sans aucun décrochage (essai du 24/11/2026). */
static volatile uint32_t periode_ms = FRAME_PERIOD_MS;             /* commande console : s3d_cadence <ms> */
#ifndef SCAN3D_MOTIF_DEFAUT
#define SCAN3D_MOTIF_DEFAUT 0
#endif
/* Diagnostic : contenu des données de la trame (l'en-tête reste "S3DF"...).
 * 0 = carte simulée (binaire quelconque), 1 = zéros (comme iperf), 2 = texte ASCII. */
static volatile uint32_t motif = SCAN3D_MOTIF_DEFAUT;  /* commande console : s3d_motif 0|1|2 */
static volatile uint32_t trames_produites;
static volatile uint32_t trames_sautees;
static volatile uint32_t t_appel_reseau;    /* début de l'appel pilote en cours, 0 = aucun */

static volatile uint32_t battement_reseau;  /* dernière activité de la tâche réseau */
static volatile uint32_t appuis_bouton;     /* appuis comptés par la tâche bouton */

static LcdStatus_t st;
static uint32_t echecs_ncp;
static uint8_t ip_dk[4];                    /* rempli par wifi_connect() */
static uint8_t pc_ip[4];                    /* PC trouvé (ou IP fixe) */
static uint16_t pc_port;                    /* 0 = PC inconnu */
S3dCamera_t s3d_camera;                     /* prise caméra, voir scan3d_camera.h */

/* Le module ne répond plus aux commandes AT : redémarrer la carte (le pilote
 * réinitialise le module via CHIP_EN au démarrage). */
/* Remise à zéro matérielle du module (CHIP_EN bas) puis redémarrage de la carte :
 * un simple NVIC_SystemReset() laisse le module dans son état bloqué. */
static void redemarrer_tout(void)
{
  HAL_GPIO_WritePin(CHIP_EN_GPIO_Port, CHIP_EN_Pin, GPIO_PIN_RESET);
  HAL_Delay(200);
  NVIC_SystemReset();
}

static void ncp_echec(const char *quoi)
{
  echecs_ncp++;
  LogWarn("Scan3D: échec module (%s), %lu/%lu\n", quoi, (unsigned long)echecs_ncp, (unsigned long)ECHECS_NCP_MAX);
  if (echecs_ncp >= ECHECS_NCP_MAX)
  {
    LogError("Scan3D: module Wi-Fi muet, redémarrage de la carte\n");
    vTaskDelay(pdMS_TO_TICKS(300));
    redemarrer_tout();
  }
}
static char ligne_pc[32];

/* ------------------------------ Capteur simulé ------------------------------- */
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static uint32_t rng = 0x12345678U;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

/* Mur à ~1,6 m + sphère qui rebondit à ~0,7 m + bruit */
static void build_frame(uint8_t *f, uint32_t idx)
{
  memcpy(f, "S3DF", 4);
  put32(&f[4], idx);
  put32(&f[8], HAL_GetTick());
  put16(&f[12], SCAN_W);
  put16(&f[14], SCAN_H);
  put32(&f[16], PAYLOAD_SIZE);

  int32_t px = (int32_t)(idx % 88U);
  int32_t cx = (px < 44) ? (5 + px) : (5 + 88 - px);
  int32_t py = (int32_t)((idx / 2U) % 52U);
  int32_t cy = (py < 26) ? (8 + py) : (8 + 52 - py);
  const int32_t r2 = 9 * 9;

  uint8_t *z = &f[HEADER_SIZE];
  for (int32_t y = 0; y < (int32_t)SCAN_H; y++)
  {
    for (int32_t x = 0; x < (int32_t)SCAN_W; x++)
    {
      int32_t dx = x - cx, dy = y - cy, d2 = dx * dx + dy * dy;
      int32_t mm = 1600 + (y * 4);
      if (d2 < r2) { mm = 700 + d2 * 4; }
      mm += (int32_t)(rnd() % 21U) - 10;
      put16(z, (uint16_t)mm);
      z[2] = (d2 < r2) ? 230U : 180U;   /* confiance */
      z[3] = 5U;                        /* statut "valide" */
      z += ZONE_BYTES;
    }
  }
}

static volatile int lidar_reel;            /* 1 : trames du vrai lidar (Lidar_Flux_*) */
static uint8_t trame_lidar[FRAME_SIZE];    /* lue hors mutex (lecture I2C lente) */
static uint32_t lidar_erreurs;

static void tache_capteur_lidar(void)
{
  uint32_t echecs_suite = 0U;
  /* attente de la camera : son initialisation (IMX335_Init, ~200 écritures I2C) échouait
   * quand le lidar lisait déjà ses trames à 30/s ; 4 s au plus (caméra absente) */
  for (uint32_t i = 0U; (i < 40U) && (s3d_camera.branchee == 0U); i++) { vTaskDelay(pdMS_TO_TICKS(100)); }
  LogInfo("Scan3D: lidar en continu, camera %s\n", (s3d_camera.branchee != 0U) ? "prete" : "absente");
  for (;;)
  {
    uint32_t cpt = 0U;
    int r = Lidar_Flux_Lire(&trame_lidar[HEADER_SIZE], SCAN_W, SCAN_H, &cpt);
    if (r != 0)
    {
      lidar_erreurs++;
      echecs_suite++;
      LogInfo("Scan3D: lecture lidar en echec (code %d, %lu echec(s) de suite)\n", r, (unsigned long)echecs_suite);
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (echecs_suite != 0U) { LogInfo("Scan3D: lidar de nouveau OK\n"); }
    echecs_suite = 0U;
    memcpy(trame_lidar, "S3DF", 4);
    xSemaphoreTake(mtx, portMAX_DELAY);
    put32(&trame_lidar[4], trames_produites);
    put32(&trame_lidar[8], HAL_GetTick());
    put16(&trame_lidar[12], SCAN_W);
    put16(&trame_lidar[14], SCAN_H);
    put32(&trame_lidar[16], PAYLOAD_SIZE);
    memcpy(trame_capteur, trame_lidar, FRAME_SIZE);
    trames_produites++;
    xSemaphoreGive(mtx);
    xTaskNotifyGive(h_reseau);            /* nouvelle trame disponible */
    if ((trames_produites % 100U) == 1U)
    {
      LogInfo("Scan3D: trame lidar %lu (compteur capteur %lu), centre %u\n", (unsigned long)trames_produites,
              (unsigned long)cpt, (unsigned)(trame_lidar[HEADER_SIZE + ((SCAN_H / 2U) * SCAN_W + SCAN_W / 2U) * 4U] |
              (trame_lidar[HEADER_SIZE + ((SCAN_H / 2U) * SCAN_W + SCAN_W / 2U) * 4U + 1U] << 8)));
    }
    taskYIELD();
  }
}

static void tache_capteur(void *arg)
{
  (void)arg;
  if (lidar_reel != 0) { tache_capteur_lidar(); }
  TickType_t wake = xTaskGetTickCount();
  for (;;)
  {
    xSemaphoreTake(mtx, portMAX_DELAY);
    build_frame(trame_capteur, trames_produites);
    if (motif == 1U)
    {
      memset(&trame_capteur[HEADER_SIZE], 0, PAYLOAD_SIZE);
    }
    else if (motif == 2U)
    {
      for (uint32_t i = 0; i < PAYLOAD_SIZE; i++) trame_capteur[HEADER_SIZE + i] = (uint8_t)('A' + (i % 26U));
    }
    trames_produites++;
    xSemaphoreGive(mtx);
    xTaskNotifyGive(h_reseau);            /* nouvelle trame disponible */
    vTaskDelayUntil(&wake, pdMS_TO_TICKS((periode_ms != 0U) ? periode_ms : 1U));
  }
}

/* ------------------------------- Réseau -------------------------------------- */
static void message(const char *msg, LcdNiveau_t niv)
{
  st.message = msg;
  st.message_niv = niv;
}

/* Encadre chaque appel bloquant du pilote pour le chien de garde */
#define APPEL(x)  (battement_reseau = HAL_GetTick(), t_appel_reseau = HAL_GetTick() | 1U, (x)); t_appel_reseau = 0U

static int wifi_connect(void)
{
  /* Démarré une seule fois ; ensuite on relit seulement l'IP de la carte. */
  static uint8_t ap_demarre = 0U;
  uint8_t ip[4] = {0}, mask[4] = {0};
  W6X_Status_t r;

  st.wifi = "demarrage..."; st.wifi_niv = LCD_ATTENTION; strcpy(st.ip, "-"); st.rssi_dbm = 0;
  message("Demarrage du point d'acces Wi-Fi...", LCD_ATTENTION);

  if (ap_demarre == 0U)
  {
    W6X_WiFi_ApConfig_t ap = {0};
    strncpy((char *)ap.SSID, SCAN3D_AP_SSID, W6X_WIFI_MAX_SSID_SIZE);
    strncpy((char *)ap.Password, SCAN3D_AP_PASSWORD, W6X_WIFI_MAX_PASSWORD_SIZE);
    ap.Security = W6X_WIFI_AP_SECURITY_WPA2_PSK;
    ap.Channel = SCAN3D_AP_CANAL;
    ap.MaxConnections = 2U;
    ap.Protocol = W6X_WIFI_PROTOCOL_11AX;
    r = APPEL(W6X_WiFi_AP_Start(&ap));
    if (r != W6X_STATUS_OK)
    {
      LogWarn("Scan3D: W6X_WiFi_AP_Start = %d\n", (int)r);
      st.wifi = "echec AP"; st.wifi_niv = LCD_ERREUR;
      return -1;
    }
    ap_demarre = 1U;
  }
  r = APPEL(W6X_Net_AP_GetIPAddress(ip, mask));
  if (r != W6X_STATUS_OK)
  {
    ncp_echec("AP_GetIPAddress");
    st.wifi = "module muet"; st.wifi_niv = LCD_ERREUR;
    return -1;
  }
  snprintf(st.ip, sizeof(st.ip), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
  memcpy(ip_dk, ip, 4U);
  st.wifi = "point d'acces"; st.wifi_niv = LCD_OK;
  LogInfo("Scan3D: point d'acces %s actif, IP %s\n", SCAN3D_AP_SSID, st.ip);
  return 0;
}

#if defined(SCAN3D_PC_IP)
/* IP fixe compilée (comme la v7) */
static int decouvrir_pc(void)
{
  unsigned b0, b1, b2, b3;
  if (sscanf(SCAN3D_PC_IP, "%u.%u.%u.%u", &b0, &b1, &b2, &b3) != 4) return -1;
  pc_ip[0] = (uint8_t)b0; pc_ip[1] = (uint8_t)b1; pc_ip[2] = (uint8_t)b2; pc_ip[3] = (uint8_t)b3;
  pc_port = SCAN3D_PC_PORT;
  return 0;
}
#else
/* Découverte du PC (voir s3d_decouverte.h) : question en direct à tout PC qui envoie sa
 * balise, et on ne garde que la réponse qui prouve la connaissance du code secret.
 * Le DK ne diffuse pas la question lui-même : avec ce pilote (W6X 1.3.0), une socket UDP
 * liée n'émet que vers un pair qui lui a déjà écrit (W6X_Net_Sendto). C'est donc le PC
 * qui balaie le sous-réseau (recepteur_scan3d.py).
 * Le pilote peut coller plusieurs datagrammes en une lecture : on les redécoupe. */
#define DECOUVERTE_TOURS_MAX 3U         /* tours de 10 s sans PC avant de relancer la carte */
static int decouvrir_pc(void)
{
  static int32_t s = -1;                 /* gardée d'un tour à l'autre tant que le PC n'est pas trouvé */
  static uint32_t tours;
  uint8_t nonce[S3D_NONCE_TAILLE], q[S3D_QUESTION_TAILLE], r[128];
  struct sockaddr_in moi = {0}, src = {0};
  socklen_t lg;
  int32_t timeout = 300, n;
  uint32_t t0 = HAL_GetTick(), t_question = 0U, refus = 0U;
  int ok = -1;

  S3d_NouveauNonce(nonce, HAL_GetTick(), SysTick->VAL ^ (uint32_t)xTaskGetTickCount() ^ ATON(ip_dk));
  (void)S3d_Question(q, nonce);

  if (s < 0)
  {
    s = APPEL(W6X_Net_Socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
    if (s < 0)
    {
      ncp_echec("socket UDP");
      return -1;
    }
    (void)APPEL(W6X_Net_Setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)));
    moi.sin_family = AF_INET;
    moi.sin_port = PP_HTONS(S3D_DECOUVERTE_PORT);
    moi.sin_addr.s_addr = 0U;                                 /* INADDR_ANY */
    int32_t rb = APPEL(W6X_Net_Bind(s, (struct sockaddr *)&moi, sizeof(moi)));
    if (rb != 0)
    {
      LogWarn("Scan3D: bind UDP %u échoué\n", (unsigned)S3D_DECOUVERTE_PORT);
    }
  }

  while ((ok != 0) && ((HAL_GetTick() - t0) < DECOUVERTE_MAX_MS))
  {
    lg = sizeof(src);
    n = (int32_t)APPEL(W6X_Net_Recvfrom(s, r, sizeof(r), 0, (struct sockaddr *)&src, &lg));
    if (n <= 0)                                               /* rien en 300 ms, ou erreur */
    {
      vTaskDelay(pdMS_TO_TICKS(20));                          /* ne pas monopoliser le CPU (priorité 40) */
      continue;
    }

    int balise = 0;
    for (int32_t i = 0; (i + (int32_t)S3D_BALISE_TAILLE) <= n; )
    {
      uint32_t t_msg = (memcmp(&r[i], "S3DB", 4U) == 0) ? S3D_BALISE_TAILLE :
                       (memcmp(&r[i], "S3DA", 4U) == 0) ? S3D_REPONSE_TAILLE : 0U;
      if ((t_msg == 0U) || ((i + (int32_t)t_msg) > n))
      {
        i++;
        continue;
      }
      uint16_t port = 0U;
      S3dMessage_t m = S3d_Analyser(&r[i], t_msg, SCAN3D_SECRET, nonce, &port);
      i += (int32_t)t_msg;
      if (m == S3D_MSG_BALISE)
      {
        balise = 1;
      }
      else if (m == S3D_MSG_REPONSE_OK)
      {
        uint32_t a = src.sin_addr.s_addr;                     /* même ordre d'octets que ATON() */
        pc_ip[0] = (uint8_t)a; pc_ip[1] = (uint8_t)(a >> 8); pc_ip[2] = (uint8_t)(a >> 16); pc_ip[3] = (uint8_t)(a >> 24);
        pc_port = port;
        ok = 0;
        break;
      }
      else if (m == S3D_MSG_REPONSE_REFUSEE)
      {
        if (refus++ == 0U)
        {
          LogWarn("Scan3D: réponse refusée (mauvais code secret ?)\n");
        }
        message("Un PC repond avec un mauvais code secret", LCD_ERREUR);
      }
    }
    if ((ok != 0) && (balise != 0) && ((t_question == 0U) || ((HAL_GetTick() - t_question) >= DECOUVERTE_ESSAI_MS)))
    {
      int32_t e = (int32_t)APPEL(W6X_Net_Sendto(s, q, sizeof(q), 0, (struct sockaddr *)&src, sizeof(src)));
      LogInfo("Scan3D: balise reçue, question au PC : %" PRIi32 "\n", e);
      t_question = HAL_GetTick() | 1U;
    }
  }

  if (ok != 0)
  {
    /* PC pas encore trouvé : on garde la socket en écoute (arrêter et relancer le serveur UDP
     * à chaque tour finissait en « Failed to stop the server » et en socket perdue). Après
     * 30 s environ, on relance tout : c'est ce qui a débloqué la liaison à l'essai. */
    /* Point d'accès : tant qu'aucun appareil n'est connecté au réseau Scan3D-DK, attendre
     * sans relancer (relancer recrée le réseau et chasse le Mac qui essaie de s'y joindre). */
    W6X_WiFi_Connected_Sta_t stations = {0};
    W6X_Status_t rs = APPEL(W6X_WiFi_AP_ListConnectedStations(&stations));
    if ((rs == W6X_STATUS_OK) && (stations.Count == 0U))
    {
      tours = 0U;
      st.lien = "attente du PC"; st.lien_niv = LCD_ATTENTION;
      message("Connecter le PC au Wi-Fi " SCAN3D_AP_SSID, LCD_ATTENTION);
    }
    /* après une liaison perdue, relancer au bout d'un tour (10 s) au lieu de 30 s */
    else if (++tours >= ((st.reconnexions != 0U) ? 1U : DECOUVERTE_TOURS_MAX))
    {
      LogWarn("Scan3D: PC introuvable depuis %lu tours, relance\n", (unsigned long)tours);
      vTaskDelay(pdMS_TO_TICKS(300));
      redemarrer_tout();
    }
    return ok;
  }
  tours = 0U;

  /* Vider puis arrêter le serveur UDP : W6X_Net_Close ne fait rien sur une socket en écoute
   * (socket perdue, plus de socket libre au bout de 6 essais), il faut W6X_Net_Shutdown. */
  for (uint32_t i = 0; i < 4U; i++)
  {
    lg = sizeof(src);
    n = (int32_t)APPEL(W6X_Net_Recvfrom(s, r, sizeof(r), 0, (struct sockaddr *)&src, &lg));
    if (n <= 0) break;
  }
  int32_t fin = APPEL(W6X_Net_Shutdown(s, 1));
  if (fin != 0)
  {
    LogWarn("Scan3D: arrêt UDP = %" PRIi32 "\n", fin);
  }
  s = -1;
  return ok;
}
#endif

static int32_t pc_connect(void)
{
  struct sockaddr_in a = {0};
  int32_t timeout = SEND_TIMEOUT_MS, r;

  int32_t s = APPEL(W6X_Net_Socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
  if (s < 0)
  {
    ncp_echec("plus de socket libre");
    return -1;
  }
  (void)APPEL(W6X_Net_Setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)));
  a.sin_family = AF_INET;
  a.sin_port = PP_HTONS(pc_port);
  a.sin_addr.s_addr = ATON(pc_ip);
  r = APPEL(W6X_Net_Connect(s, (struct sockaddr *)&a, sizeof(a)));
  if (r != 0)
  {
    LogWarn("Scan3D: W6X_Net_Connect = %" PRIi32 "\n", r);
    (void)APPEL(W6X_Net_Close(s));
    return -1;
  }
  return s;
}

static int send_all(int32_t s, const uint8_t *p, uint32_t len)
{
  uint32_t done = 0;
  while (done < len)
  {
    uint32_t bloc = len - done;
    if (bloc > taille_envoi) bloc = taille_envoi;
    int32_t n = (int32_t)APPEL(W6X_Net_Send(s, &p[done], bloc, 0));
    if ((n <= 0) || ((uint32_t)n > bloc))
    {
      LogWarn("Scan3D: W6X_Net_Send = %" PRIi32 " (octets %" PRIu32 "/%" PRIu32 ")\n", n, done, len);
      return -1;
    }
    done += (uint32_t)n;
  }
  return 0;
}

/* CRC-32 (zlib) : une photo peut être abîmée en route, le PC doit le savoir */
static uint32_t crc32_zlib(const uint8_t *p, uint32_t n)
{
  static uint32_t table[256];
  uint32_t c = 0xFFFFFFFFU;
  if (table[1] == 0U)
  {
    for (uint32_t i = 0; i < 256U; i++)
    {
      uint32_t v = i;
      for (uint32_t k = 0; k < 8U; k++) v = ((v & 1U) != 0U) ? (0xEDB88320U ^ (v >> 1)) : (v >> 1);
      table[i] = v;
    }
  }
  for (uint32_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFFU] ^ (c >> 8);
  return c ^ 0xFFFFFFFFU;
}

/* Photo : même en-tête que les trames, magic "S3DP", puis RGB565 et CRC-32 (4 octets) */
static int envoyer_photo(int32_t s, const uint8_t *ph)
{
  static uint32_t numero;
  uint8_t h[HEADER_SIZE], fin[4];
  memcpy(h, "S3DP", 4U);
  put32(&h[4], ++numero);
  put32(&h[8], HAL_GetTick());
  put16(&h[12], (uint16_t)S3D_PHOTO_W);
  put16(&h[14], (uint16_t)S3D_PHOTO_H);
  put32(&h[16], S3D_PHOTO_OCTETS + 4U);
  put32(fin, crc32_zlib(ph, S3D_PHOTO_OCTETS));
  uint32_t t0 = HAL_GetTick();
  message("Envoi de la photo au PC...", LCD_ATTENTION);
  if ((send_all(s, h, HEADER_SIZE) != 0) || (send_all(s, ph, S3D_PHOTO_OCTETS) != 0) || (send_all(s, fin, 4U) != 0)) return -1;
  LogInfo("Scan3D: photo %lu envoyée en %lu ms\n", (unsigned long)numero, (unsigned long)(HAL_GetTick() - t0));
  return 0;
}

/* Images JPEG envoyées par morceaux intercalés entre les trames lidar, pour que le flux lidar
 * ne s'arrête jamais. Un morceau = un seul W6X_Net_Send de taille_envoi octets au plus :
 * en-tête 20 o (magic, numéro, temps, largeur, hauteur, taille du corps), puis
 * position (4), taille totale (4), CRC-32 du JPEG entier (4), données.
 *  - "S3DJ" : photo 800x600 (bouton, site) ; temps = début de l'envoi ;
 *  - "S3DC" : flux couleur 160x120 ; temps = instant de l'image (HAL_GetTick, même horloge que
 *    les trames lidar) pour l'associer à la trame la plus proche. */
static volatile uint32_t reseau_pause;              /* commande console : s3d_pause 1 (laisse le Wi-Fi à iperf) */
static volatile uint32_t photo_blocs = 2U;          /* commande console : s3d_photo_blocs <n> */
static volatile uint32_t flux_blocs = 1U;           /* commande console : s3d_flux_blocs <n> */
typedef struct
{
  const char *magic;
  const uint8_t *p;                    /* NULL : aucune image en cours */
  uint32_t taille, pos, numero, crc, t0, t_img, trames;
  uint16_t l, h;
} EnvoiJpeg_t;
static EnvoiJpeg_t pj = { .magic = "S3DJ" }, pf = { .magic = "S3DC" };
static uint32_t flux_envoyees, flux_trames_ref, flux_t_ref;
static uint8_t bloc_photo[1520U];                  /* = taille_envoi par défaut, un seul W6X_Net_Send */

/* ------------------------------ Envoi UDP ---------------------------------- */
/* Trames lidar et flux couleur en UDP (iperf UDP : 7,6 Mbit/s contre ~2,3 Mbit/s pour notre TCP).
 * Datagrammes de 1470 o au plus (taille d'iperf), envoyés sans attente vers le port 5004 du PC :
 * en-tête 24 o "S3DU", type ('F' trame lidar entière avec son en-tête S3DF, 'C' JPEG couleur),
 * numéro du morceau, nombre de morceaux, réservé, numéro, temps (ms), largeur, hauteur,
 * taille totale ; puis les données. Le PC réassemble et jette les messages incomplets.
 * La photo 800x600 reste en TCP ; une courte trame "S3DK" toutes les secondes garde le TCP vivant.
 * Socket UDP non liée, comme iperf (une socket liée n'émet que vers un pair qui lui a écrit). */
#define UDP_PORT_PC   5004U
#define UDP_DGRAM     1470U
#define UDP_ENTETE    24U
static volatile uint32_t udp_actif = 1U;            /* commande console : s3d_udp 0|1 */
static uint8_t bloc_udp[UDP_DGRAM];
static uint32_t udp_erreurs, udp_erreurs_suite, udp_datagrammes;

static int32_t udp_ouvrir(void)
{
  int32_t su = APPEL(W6X_Net_Socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
  if (su < 0) LogWarn("Scan3D: socket UDP refusée (%" PRIi32 "), repli en TCP\n", su);
  return su;
}

/* Envoie un message découpé en datagrammes ; -1 seulement si le module refuse 20 fois de suite */
static int udp_message(int32_t su, char type, uint32_t numero, uint32_t t_ms, uint16_t l, uint16_t h,
                       const uint8_t *d, uint32_t n)
{
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_port = PP_HTONS(UDP_PORT_PC);
  a.sin_addr.s_addr = ATON(pc_ip);
  const uint32_t utile = UDP_DGRAM - UDP_ENTETE;
  uint32_t nb = (n + utile - 1U) / utile;
  if ((nb == 0U) || (nb > 255U)) return 0;
  for (uint32_t k = 0; k < nb; k++)
  {
    uint32_t pos = k * utile, m = ((n - pos) < utile) ? (n - pos) : utile;
    memcpy(bloc_udp, "S3DU", 4U);
    bloc_udp[4] = (uint8_t)type; bloc_udp[5] = (uint8_t)k; bloc_udp[6] = (uint8_t)nb; bloc_udp[7] = 0U;
    put32(&bloc_udp[8], numero);
    put32(&bloc_udp[12], t_ms);
    put16(&bloc_udp[16], l);
    put16(&bloc_udp[18], h);
    put32(&bloc_udp[20], n);
    memcpy(&bloc_udp[UDP_ENTETE], &d[pos], m);
    int32_t e = (int32_t)APPEL(W6X_Net_Sendto(su, bloc_udp, UDP_ENTETE + m, 0, (struct sockaddr *)&a, sizeof(a)));
    if (e <= 0)
    {
      udp_erreurs++;
      if (++udp_erreurs_suite >= 20U) { LogWarn("Scan3D: UDP refusé 20 fois de suite\n"); udp_erreurs_suite = 0U; return -1; }
    }
    else { udp_erreurs_suite = 0U; udp_datagrammes++; }
  }
  return 0;
}

/* Flux couleur en UDP : l'image entière d'un coup, dès qu'elle est prête */
static int flux_udp(int32_t su)
{
  uint32_t taille = 0U, t = 0U, num = 0U;
  uint16_t l = 0U, h = 0U;
  const uint8_t *im = Scan3D_FluxPret(&taille, &t, &num, &l, &h);
  if (im == NULL) return 0;
  int r = udp_message(su, 'C', num, t, l, h, im, taille);
  Scan3D_FluxLiberer();
  flux_envoyees++;
  uint32_t now = HAL_GetTick();
  if ((now - flux_t_ref) >= 10000U)
  {
    uint32_t dt = now - flux_t_ref;
    LogInfo("Scan3D: UDP flux couleur %lu images/s (%ux%u, %lu o), lidar %lu trames/s, %lu datagrammes, %lu refus\n",
            (unsigned long)((flux_envoyees * 1000U) / dt), (unsigned)l, (unsigned)h, (unsigned long)taille,
            (unsigned long)(((st.trames - flux_trames_ref) * 1000U) / dt), (unsigned long)udp_datagrammes,
            (unsigned long)udp_erreurs);
    flux_envoyees = 0U; flux_trames_ref = st.trames; flux_t_ref = now;
  }
  return r;
}

static void photo_jpeg_abandon(void)
{
  if (pj.p != NULL) { pj.p = NULL; Scan3D_PhotoLiberer(); }
  if (pf.p != NULL) { pf.p = NULL; Scan3D_FluxLiberer(); }
}

/* Envoie jusqu'à nb morceaux de l'image e ; 1 si elle est finie, 0 sinon, -1 si l'envoi TCP échoue */
static int jpeg_morceaux(int32_t s, EnvoiJpeg_t *e, uint32_t nb)
{
  uint32_t max = ((taille_envoi < sizeof(bloc_photo)) ? taille_envoi : (uint32_t)sizeof(bloc_photo)) - (HEADER_SIZE + 12U);
  for (uint32_t k = 0; (k < nb) && (e->pos < e->taille); k++)
  {
    uint32_t n = e->taille - e->pos;
    if (n > max) n = max;
    memcpy(bloc_photo, e->magic, 4U);
    put32(&bloc_photo[4], e->numero);
    put32(&bloc_photo[8], e->t_img);
    put16(&bloc_photo[12], e->l);
    put16(&bloc_photo[14], e->h);
    put32(&bloc_photo[16], 12U + n);
    put32(&bloc_photo[20], e->pos);
    put32(&bloc_photo[24], e->taille);
    put32(&bloc_photo[28], e->crc);
    memcpy(&bloc_photo[32], &e->p[e->pos], n);
    if (send_all(s, bloc_photo, HEADER_SIZE + 12U + n) != 0) return -1;
    e->pos += n;
  }
  return (e->pos >= e->taille) ? 1 : 0;
}

static int photo_tcp_suite(int32_t s);
/* Après chaque trame lidar : d'abord le flux couleur, puis la photo ; -1 si l'envoi TCP échoue */
static int photo_jpeg_suite(int32_t s)
{
  if (pf.p == NULL)
  {
    uint32_t taille = 0U, t = 0U, num = 0U;
    uint16_t l = 0U, h = 0U;
    const uint8_t *im = Scan3D_FluxPret(&taille, &t, &num, &l, &h);
    if (im != NULL)
    {
      pf.p = im; pf.taille = taille; pf.pos = 0U; pf.numero = num; pf.t_img = t;
      pf.l = l; pf.h = h; pf.crc = crc32_zlib(im, taille);
    }
  }
  if (pf.p != NULL)
  {
    int r = jpeg_morceaux(s, &pf, flux_blocs);
    if (r < 0) return -1;
    if (r > 0)
    {
      pf.p = NULL; Scan3D_FluxLiberer(); flux_envoyees++;
      uint32_t now = HAL_GetTick();
      if ((now - flux_t_ref) >= 10000U)
      {
        uint32_t dt = now - flux_t_ref;
        LogInfo("Scan3D: flux couleur %lu images/s, dernière %lu octets, lidar %lu trames/s\n",
                (unsigned long)((flux_envoyees * 1000U) / dt), (unsigned long)pf.taille,
                (unsigned long)(((st.trames - flux_trames_ref) * 1000U) / dt));
        flux_envoyees = 0U; flux_trames_ref = st.trames; flux_t_ref = now;
      }
    }
  }
  return photo_tcp_suite(s);
}

/* Photo 800x600 : toujours en TCP (elle doit arriver entière) */
static int photo_tcp_suite(int32_t s)
{
  if (pj.p != NULL)
  {
    pj.trames++;
    int r = jpeg_morceaux(s, &pj, photo_blocs);
    if (r < 0) return -1;
    if (r > 0)
    {
      uint32_t dt = HAL_GetTick() - pj.t0;
      LogInfo("Scan3D: photo %lu JPEG %lu octets envoyée en %lu ms, %lu trames lidar pendant l'envoi (%lu.%lu trames/s)\n",
              (unsigned long)pj.numero, (unsigned long)pj.taille, (unsigned long)dt, (unsigned long)pj.trames,
              (unsigned long)((pj.trames * 1000U) / ((dt != 0U) ? dt : 1U)),
              (unsigned long)(((pj.trames * 10000U) / ((dt != 0U) ? dt : 1U)) % 10U));
      message("Photo envoyée au PC", LCD_OK);
      pj.p = NULL; Scan3D_PhotoLiberer();
    }
  }
  return 0;
}

/* Photo prête : JPEG -> commence l'envoi par morceaux ; brute (JPEG en échec) -> ancien envoi d'un bloc */
static int photo_verifier(int32_t s)
{
  static uint32_t numero_jpeg;
  if (pj.p != NULL) return 0;
  uint32_t taille = 0U, jpeg = 0U;
  const uint8_t *ph = Scan3D_PhotoPrete(&taille, &jpeg);
  if (ph == NULL) return 0;
  if (jpeg == 0U)
  {
    int e = envoyer_photo(s, ph);
    Scan3D_PhotoLiberer();
    return e;
  }
  pj.p = ph; pj.taille = taille; pj.pos = 0U; pj.numero = ++numero_jpeg; pj.l = S3D_PHOTO_W; pj.h = S3D_PHOTO_H;
  pj.crc = crc32_zlib(ph, taille); pj.t0 = HAL_GetTick(); pj.t_img = pj.t0; pj.trames = 0U;
  message("Envoi de la photo JPEG au PC...", LCD_ATTENTION);
  return 0;
}

static void tache_reseau(void *arg)
{
  (void)arg;
  uint32_t dernier_envoye = 0xFFFFFFFFU;
  uint32_t t_dernier_echec = 0U;

  /* Économie d'énergie coupée : module en veille, les balises et les requêtes ARP du PC
   * n'arrivaient pas (« PC introuvable »), elles arrivent dès powersave 0 (essai du 01/12). */
  W6X_Status_t ps = APPEL(W6X_SetPowerMode(0U));
  LogInfo("Scan3D: economie d'energie Wi-Fi coupee (%d)\n", (int)ps);

  for (;;)
  {
    while (reseau_pause != 0U) { battement_reseau = HAL_GetTick(); vTaskDelay(pdMS_TO_TICKS(200)); }
    while (wifi_connect() != 0)
    {
      message("Wi-Fi indisponible, nouvel essai dans 3 s", LCD_ERREUR);
      vTaskDelay(pdMS_TO_TICKS(3000));
    }

    if (pc_port == 0U)
    {
      st.lien = "recherche PC"; st.lien_niv = LCD_ATTENTION;
      message("Recherche du PC (recepteur_scan3d.py --secret)", LCD_ATTENTION);
      if (decouvrir_pc() != 0)
      {
        st.lien = "PC introuvable"; st.lien_niv = LCD_ERREUR;
        message("PC introuvable : recepteur lance ? bon code ?", LCD_ERREUR);
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }
      snprintf(ligne_pc, sizeof(ligne_pc), "%u.%u.%u.%u:%u", pc_ip[0], pc_ip[1], pc_ip[2], pc_ip[3],
               (unsigned)pc_port);
      LogInfo("Scan3D: PC trouvé, %s\n", ligne_pc);
    }

    st.lien = "connexion..."; st.lien_niv = LCD_ATTENTION;
    message("Connexion TCP au PC...", LCD_ATTENTION);
    int32_t s = pc_connect();
    if (s < 0)
    {
      st.lien = "PC injoignable"; st.lien_niv = LCD_ERREUR;
      message("PC injoignable : nouvelle recherche", LCD_ERREUR);
#if !defined(SCAN3D_PC_IP)
      pc_port = 0U;                    /* l'IP du PC a peut-être changé : redécouvrir */
#endif
      vTaskDelay(pdMS_TO_TICKS(2000));
      continue;
    }
    int32_t su = (udp_actif != 0U) ? udp_ouvrir() : -1;
    uint32_t t_vivant = HAL_GetTick(), vie_ratees = 0U;
    st.lien = (su >= 0) ? "UDP, envoi" : "TCP, envoi"; st.lien_niv = LCD_OK;
    message("Envoi des trames 54x42 au PC", LCD_OK);
    LogInfo("Scan3D: connecté au PC %s\n", ligne_pc);

    uint32_t t_ref = HAL_GetTick(), f_ref = st.trames;
    uint64_t octets = 0, o_ref = 0;

    for (;;)
    {
      (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));   /* attend une nouvelle trame */
      if (reseau_pause != 0U)
      {
        photo_jpeg_abandon();
        st.lien = "pause (iperf)"; st.lien_niv = LCD_ATTENTION;
        LogInfo("Scan3D: envoi en pause, Wi-Fi libre pour iperf\n");
        break;
      }
      if (trames_produites == 0U) continue;                  /* rien de produit : ne pas envoyer un tampon vide */
      xSemaphoreTake(mtx, portMAX_DELAY);
      memcpy(trame_envoi, trame_capteur, FRAME_SIZE);
      xSemaphoreGive(mtx);

      uint32_t idx = (uint32_t)trame_envoi[4] | ((uint32_t)trame_envoi[5] << 8) |
                     ((uint32_t)trame_envoi[6] << 16) | ((uint32_t)trame_envoi[7] << 24);
      if (idx == dernier_envoye) continue;
      if ((dernier_envoye != 0xFFFFFFFFU) && (idx > dernier_envoye + 1U))
      {
        trames_sautees += idx - dernier_envoye - 1U;
      }

      int echec = photo_verifier(s);
      if ((su >= 0) && (udp_actif == 0U)) { (void)APPEL(W6X_Net_Close(su)); su = -1; }   /* s3d_udp 0 */
      if (su >= 0)
      {
        uint32_t t_trame = (uint32_t)trame_envoi[8] | ((uint32_t)trame_envoi[9] << 8) |
                           ((uint32_t)trame_envoi[10] << 16) | ((uint32_t)trame_envoi[11] << 24);
        if (echec == 0) echec = udp_message(su, 'F', idx, t_trame, SCAN_W, SCAN_H, trame_envoi, FRAME_SIZE);
        if (echec == 0) echec = flux_udp(su);
        if (echec == 0)
        {
          uint32_t pos = pj.pos;
          echec = photo_tcp_suite(s);
          if ((echec == 0) && (pj.pos == pos) && ((HAL_GetTick() - t_vivant) >= 1000U))
          {
            uint8_t k[HEADER_SIZE] = {'S', '3', 'D', 'K'};        /* le PC sait que le TCP vit */
            put32(&k[8], HAL_GetTick());
            /* un signe de vie raté ne coupe pas la session tant que l'UDP passe : 3 de suite */
            if (send_all(s, k, HEADER_SIZE) == 0) vie_ratees = 0U;
            else if (++vie_ratees >= 3U) echec = -1;
          }
          if (pj.pos != pos) t_vivant = HAL_GetTick();
          if ((echec == 0) && ((HAL_GetTick() - t_vivant) >= 1000U)) t_vivant = HAL_GetTick();
        }
      }
      else
      {
        if ((echec == 0) && (send_all(s, trame_envoi, FRAME_SIZE) != 0)) echec = -1;
        if (echec == 0) echec = photo_jpeg_suite(s);
      }
      if (echec != 0)
      {
        photo_jpeg_abandon();          /* photo perdue : le PC jette le JPEG incomplet */
        st.erreurs++;
        st.reconnexions++;
        /* Après « Failed to send command » le module ne répond plus jamais :
         * inutile d'attendre 3 échecs, on le relance tout de suite. */
        /* Souvent un seul message SPI abîmé (en-tête faux) : on essaie d'abord une simple
         * reconnexion TCP, sans redémarrer la carte. Deuxième échec en 30 s, ou appel long
         * (module muet) : relance complète. */
        uint32_t t_echec = HAL_GetTick();
        if ((t_dernier_echec == 0U) || ((t_echec - t_dernier_echec) > 30000U))
        {
          t_dernier_echec = t_echec | 1U;
          LogWarn("Scan3D: envoi TCP échoué, reconnexion sans redémarrage\n");
          st.lien = "perdu"; st.lien_niv = LCD_ERREUR;
          message("Liaison perdue, reconnexion...", LCD_ERREUR);
          break;
        }
        LogError("Scan3D: envoi TCP échoué, relance immédiate du module\n");
        message("Module Wi-Fi bloque : relance...", LCD_ERREUR);
        vTaskDelay(pdMS_TO_TICKS(300));
        redemarrer_tout();
        st.lien = "perdu"; st.lien_niv = LCD_ERREUR;
        message("Liaison perdue, reconnexion...", LCD_ERREUR);
        break;
      }
      dernier_envoye = idx;
      echecs_ncp = 0U;                 /* le module répond : on remet le compteur à zéro */
      st.trames++;
      octets += FRAME_SIZE;

      uint32_t now = HAL_GetTick();
      if (now - t_ref >= 1000U)
      {
        uint32_t dt = now - t_ref;
        st.debit_kbps = (uint32_t)(((octets - o_ref) * 8U) / dt);   /* bits/ms = kbit/s */
        st.trames_par_s_x10 = ((st.trames - f_ref) * 10000U) / dt;
        t_ref = now; f_ref = st.trames; o_ref = octets;
      }
    }
    if (su >= 0) { (void)APPEL(W6X_Net_Close(su)); }
    (void)APPEL(W6X_Net_Close(s));
    st.debit_kbps = 0; st.trames_par_s_x10 = 0;
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}

/* ------------------------------- Caméra ------------------------------------- */
uint16_t *Scan3D_CameraFond(void)
{
  return LcdStatus_Fond();
}

void Scan3D_CameraBranchee(uint32_t largeur, uint32_t hauteur)
{
  s3d_camera.largeur = largeur;
  s3d_camera.hauteur = hauteur;
  LcdStatus_FondExterne();             /* la démo ne dessine plus le fond */
  s3d_camera.branchee = 1U;
  LogInfo("Scan3D: caméra branchée (%lux%lu)\n", (unsigned long)largeur, (unsigned long)hauteur);
}

/* ------------------------------- Écran --------------------------------------- */
static void bouton_init(void)
{
  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOC_CLK_ENABLE();
  g.Pin = BOUTON_PIN;
  g.Mode = GPIO_MODE_INPUT;
  g.Pull = GPIO_PULLDOWN;              /* comme BSP_PB_Init : sans lui la broche restait lue à 1 */
  g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(BOUTON_PORT, &g);
}

/* Lit le bouton toutes les 20 ms et compte les appuis. Tâche à part : un appui court n'est
 * pas perdu, même quand la tâche écran (la moins prioritaire) redessine. */
static void tache_bouton(void *arg)
{
  (void)arg;
  uint32_t etat = 1U, n = 0U, tenu = BOUTON_LONG;   /* 1 : la broche doit d'abord repasser à 0 (pas d'appui fantôme) */
  for (;;)
  {
    uint32_t lu = (HAL_GPIO_ReadPin(BOUTON_PORT, BOUTON_PIN) == GPIO_PIN_SET) ? 1U : 0U;
    n = (lu != etat) ? (n + 1U) : 0U;
    if (n >= BOUTON_STABLE)
    {
      etat = lu;
      n = 0U;
      if (etat != 0U) tenu = 0U;                            /* appui : attendre de savoir s'il est long */
      else if (tenu < BOUTON_LONG) appuis_bouton++;         /* relâché tôt : menu suivant */
    }
    if ((etat != 0U) && (tenu < BOUTON_LONG) && (++tenu == BOUTON_LONG)) Scan3D_PhotoDemander();
    vTaskDelay(pdMS_TO_TICKS(BOUTON_PERIOD_MS));
  }
}

/* Chien de garde matériel : si plus rien ne tourne (exception, configASSERT, tâche qui
 * boucle), la carte redémarre. LSI 32 kHz / 64, 8 s. */
static void iwdg_demarrer(void)
{
  IWDG->KR = 0xCCCCU;
  IWDG->KR = 0x5555U;
  IWDG->PR = 4U;                       /* /64 */
  IWDG->RLR = 4000U;                   /* 4000 x 2 ms = 8 s */
  for (uint32_t i = 0; (IWDG->SR != 0U) && (i < 1000000U); i++) {}
  IWDG->KR = 0xAAAAU;
}

static void tache_ecran(void *arg)
{
  (void)arg;
  char msg[64];
  LcdVue_t vue = LCD_VUE_BANDEAU;
  uint32_t t_vue = 0U, t_dessin = 0U, t_stats = 0U, t_cam = HAL_GetTick(), images_ref = 0U;
  uint32_t appuis_vus = 0U, t_boucle = HAL_GetTick(), boucle_max = 0U;

  battement_reseau = HAL_GetTick();
  iwdg_demarrer();

  for (;;)
  {
    uint32_t maintenant = HAL_GetTick();
    uint32_t redessiner = 0U;

    if ((maintenant - t_boucle) > boucle_max) boucle_max = maintenant - t_boucle;
    t_boucle = maintenant;
    /* Rafraîchi seulement si la tâche réseau a avancé : elle fait un appel au pilote au
     * moins toutes les 3 s, sauf blocage (traité à 20 s par le chien de garde logiciel). */
    if ((int32_t)(maintenant - battement_reseau) < 30000) IWDG->KR = 0xAAAAU;

    /* Bouton : bandeau -> Connexion -> Camera -> bandeau ; fermeture seule après 10 s */
    uint32_t appuis = appuis_bouton;
    if (appuis != appuis_vus)
    {
      vue = (LcdVue_t)(((uint32_t)vue + (appuis - appuis_vus)) % (uint32_t)LCD_VUE_NB);
      appuis_vus = appuis;
      t_vue = maintenant;
      redessiner = 1U;
    }
    if ((vue != LCD_VUE_BANDEAU) && ((maintenant - t_vue) >= MENU_FERMETURE_MS))
    {
      vue = LCD_VUE_BANDEAU;
      redessiner = 1U;
    }

    if ((redessiner != 0U) || ((maintenant - t_dessin) >= LCD_PERIOD_MS))
    {
      t_dessin = maintenant;

      if ((ecran_actif != 0U) && (s3d_camera.branchee == 0U))
      {
        xSemaphoreTake(mtx, portMAX_DELAY);
        memcpy(trame_ecran, trame_capteur, FRAME_SIZE);
        xSemaphoreGive(mtx);
        if (lidar_reel != 0)
        {
          static int efface;
          if (efface == 0) { memset(Scan3D_CameraFond(), 0, 800U * 480U * 2U); efface = 1; }
          Lidar_Ecran_Dessiner(Scan3D_CameraFond(), &trame_ecran[HEADER_SIZE], SCAN_W, SCAN_H, ZONE_BYTES);
        }
        else
        {
          LcdStatus_FondProfondeur(&trame_ecran[HEADER_SIZE], SCAN_W, SCAN_H, ZONE_BYTES);
        }
      }

      /* Caméra : images/s calculées ici, le module caméra n'a qu'à compter */
      if ((maintenant - t_cam) >= 1000U)
      {
        uint32_t images = s3d_camera.images;
        st.cam_ips_x10 = ((images - images_ref) * 10000U) / (maintenant - t_cam);
        images_ref = images;
        t_cam = maintenant;
      }
      st.cam_branchee = s3d_camera.branchee;
      st.cam_largeur = s3d_camera.largeur;
      st.cam_hauteur = s3d_camera.hauteur;
      st.cam_perdues = s3d_camera.perdues;
      st.cam_erreurs = s3d_camera.erreurs;
      st.cam_lumiere = s3d_camera.lumiere;

      if (maintenant - t_stats >= 5000U)
      {
        t_stats = maintenant;
        LogInfo("Scan3D: envoyees %lu sautees %lu err %lu | boucle max %lu ms | spi %lu (0x%lx) | appuis %lu PC13=%lu | cam %lu.%lu i/s | tas libre %u (min %u) | pile libre net %lu capt %lu lcd %lu\n",
                (unsigned long)st.trames, (unsigned long)trames_sautees, (unsigned long)st.erreurs,
                (unsigned long)boucle_max, (unsigned long)s3d_spi_erreurs, (unsigned long)s3d_spi_dernier_code,
                (unsigned long)appuis_vus,
                (unsigned long)((HAL_GPIO_ReadPin(BOUTON_PORT, BOUTON_PIN) == GPIO_PIN_SET) ? 1U : 0U),
                (unsigned long)(st.cam_ips_x10 / 10U), (unsigned long)(st.cam_ips_x10 % 10U),
                (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize(),
                (unsigned long)uxTaskGetStackHighWaterMark(h_reseau) * 4UL,
                (unsigned long)uxTaskGetStackHighWaterMark(h_capteur) * 4UL,
                (unsigned long)uxTaskGetStackHighWaterMark(h_ecran) * 4UL);
        boucle_max = 0U;
      }

      /* Chien de garde de la tâche réseau */
      uint32_t t0 = t_appel_reseau;
      /* t0 peut valoir maintenant+1 (bit 0 forcé à 1) : éviter le dépassement négatif */
      uint32_t bloque = ((t0 != 0U) && (maintenant > t0)) ? (maintenant - t0) : 0U;
      if (bloque > 5000U)
      {
        snprintf(msg, sizeof(msg), "Pilote Wi-Fi bloque depuis %lu s", (unsigned long)(bloque / 1000U));
        st.message = msg; st.message_niv = LCD_ERREUR;
        st.lien = "bloque"; st.lien_niv = LCD_ERREUR;
      }
      st.sautees = trames_sautees;
      if (ecran_actif != 0U)
      {
        uint32_t reste = (vue != LCD_VUE_BANDEAU) ? ((MENU_FERMETURE_MS - (maintenant - t_vue) + 999U) / 1000U) : 0U;
        LcdStatus_Draw(&st, vue, reste);
        if ((lidar_reel != 0) && (s3d_camera.branchee != 0U))
        {
          xSemaphoreTake(mtx, portMAX_DELAY);
          memcpy(trame_ecran, trame_capteur, FRAME_SIZE);
          xSemaphoreGive(mtx);
          Lidar_Ecran_Incrustation(NULL, &trame_ecran[HEADER_SIZE], SCAN_W, SCAN_H, ZONE_BYTES);
        }
      }
      if (bloque > WATCHDOG_MS)
      {
        LogError("Scan3D: tâche réseau bloquée %lu ms, redémarrage\n", (unsigned long)bloque);
        vTaskDelay(pdMS_TO_TICKS(200));
        redemarrer_tout();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(ECRAN_PERIOD_MS));
  }
}

void Scan3D_Start(void)
{
#if defined(SCAN3D_PC_IP)
  snprintf(ligne_pc, sizeof(ligne_pc), "%s:%u", SCAN3D_PC_IP, (unsigned)SCAN3D_PC_PORT);
#else
  snprintf(ligne_pc, sizeof(ligne_pc), "recherche...");
#endif
  st.ssid = "AP " SCAN3D_AP_SSID;
  st.pc = ligne_pc;
  st.lien = "-"; st.lien_niv = LCD_DISCRET;
  st.wifi = "-"; st.wifi_niv = LCD_DISCRET;
  strcpy(st.ip, "-");

#if SCAN3D_ECRAN
  LogInfo("Scan3D: démarrage, reset IWDG %s\n", (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) != 0U) ? "OUI (carte figée avant)" : "non");
  __HAL_RCC_CLEAR_RESET_FLAGS();
  s3d_boite_noire_lire();
  bouton_init();
  if (LcdStatus_Init() != 0)
  {
    LogError("Scan3D: initialisation de l'écran échouée\n");
  }
#else
  LogInfo("Scan3D: version SANS ECRAN (LTDC non initialisé)\n");
#endif
  lidar_reel = (Lidar_Flux_Demarrer() == 0) ? 1 : 0;
  LogInfo("Scan3D: trames %s\n", (lidar_reel != 0) ? (LIDAR_BUS_I3C != 0) ? "du VRAI lidar (I3C, camera sur le meme bus)" : "du VRAI lidar (camera desactivee : I2C1 partage)" : "SIMULEES (lidar absent ou en panne)");
  mtx = xSemaphoreCreateMutex();
  if ((mtx == NULL) ||
      (xTaskCreate(tache_reseau, "s3d_net", 8192U / 4U, NULL, PRIO_RESEAU, &h_reseau) != pdPASS) ||
      (xTaskCreate(tache_capteur, "s3d_capt", 98304U / 4U,  /* étalonnage ST : ~65 Ko de pile */ NULL, PRIO_CAPTEUR, &h_capteur) != pdPASS) ||
      (xTaskCreate(tache_bouton, "s3d_btn", 1024U / 4U, NULL, PRIO_BOUTON, NULL) != pdPASS) ||
      (xTaskCreate(tache_ecran, "s3d_lcd", 6144U / 4U, NULL, PRIO_ECRAN, &h_ecran) != pdPASS))
  {
    LogError("Scan3D: création des tâches impossible (tas FreeRTOS ?)\n");
  }
#if SCAN3D_ECRAN
  if ((lidar_reel == 0) || (LIDAR_BUS_I3C != 0)) { Scan3D_CameraStart(); }   /* en I3C, bus partagé avec la caméra */
#endif
}

/* ----------------------- Commandes console (diagnostic) ---------------------- */
static int32_t s3d_ecran(int32_t argc, char **argv)
{
  if ((argc > 1) && SCAN3D_ECRAN) ecran_actif = (uint32_t)atoi(argv[1]);
  LogInfo("Scan3D: rafraichissement ecran %s\n", (ecran_actif != 0U) ? "actif" : "arrete");
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_ecran, s3d_ecran, s3d_ecran [ 0:arret ; 1:actif ]. Rafraichissement de l ecran);

static int32_t s3d_photo_blocs(int32_t argc, char **argv)
{
  if (argc > 1) { int v = atoi(argv[1]); if ((v >= 1) && (v <= 50)) photo_blocs = (uint32_t)v; }
  LogInfo("Scan3D: %lu morceaux de photo après chaque trame lidar\n", (unsigned long)photo_blocs);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_photo_blocs, s3d_photo_blocs, s3d_photo_blocs <n>. Morceaux de photo JPEG par trame lidar);

static int32_t s3d_udp(int32_t argc, char **argv)
{
  if (argc > 1) udp_actif = (atoi(argv[1]) != 0) ? 1U : 0U;
  LogInfo("Scan3D: trames et flux couleur en %s (prise en compte à la prochaine connexion pour l'UDP), %lu datagrammes, %lu refus\n",
          (udp_actif != 0U) ? "UDP" : "TCP", (unsigned long)udp_datagrammes, (unsigned long)udp_erreurs);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_udp, s3d_udp, s3d_udp 0|1. Trames lidar et flux couleur en UDP (1) ou TCP (0));

static int32_t s3d_pause(int32_t argc, char **argv)
{
  if (argc > 1) reseau_pause = (atoi(argv[1]) != 0) ? 1U : 0U;
  LogInfo("Scan3D: envoi des trames %s\n", (reseau_pause != 0U) ? "en pause (iperf possible)" : "actif");
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_pause, s3d_pause, s3d_pause 0|1. Met en pause l envoi des trames pour mesurer avec iperf);

/* Horloge SPI vers le module : noyau SPI5 = IC14 = 1600/20 = 80 MHz, divisé par le prescaler.
 * 2 -> 40 MHz (actuel), 4 -> 20 MHz, 8 -> 10 MHz. À changer seulement en pause (s3d_pause 1). */
extern SPI_HandleTypeDef hspi5;
static int32_t s3d_spi(int32_t argc, char **argv)
{
  static const uint32_t presc[] = { SPI_BAUDRATEPRESCALER_2, SPI_BAUDRATEPRESCALER_4, SPI_BAUDRATEPRESCALER_8 };
  if (argc > 1)
  {
    int v = atoi(argv[1]);
    int i = (v == 2) ? 0 : ((v == 4) ? 1 : ((v == 8) ? 2 : -1));
    if (i < 0) { LogInfo("Scan3D: s3d_spi 2|4|8 (40, 20, 10 MHz)\n"); return 0; }
    if (reseau_pause == 0U) { LogInfo("Scan3D: faire d'abord s3d_pause 1\n"); return 0; }
    taskENTER_CRITICAL();
    if ((hspi5.Instance->CR1 & SPI_CR1_SPE) == 0U)
    {
      hspi5.Init.BaudRatePrescaler = presc[i];
      MODIFY_REG(hspi5.Instance->CFG1, SPI_CFG1_MBR, presc[i]);
    }
    taskEXIT_CRITICAL();
  }
  uint32_t mbr = READ_BIT(hspi5.Instance->CFG1, SPI_CFG1_MBR);
  uint32_t div = 2U << (mbr >> SPI_CFG1_MBR_Pos);
  LogInfo("Scan3D: SPI module Wi-Fi a %lu MHz (80 MHz / %lu)\n", (unsigned long)(80U / div), (unsigned long)div);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_spi, s3d_spi, s3d_spi [2|4|8]. Horloge SPI du module Wi-Fi (40/20/10 MHz));

static int32_t s3d_flux_blocs(int32_t argc, char **argv)
{
  if (argc > 1) { int v = atoi(argv[1]); if ((v >= 1) && (v <= 20)) flux_blocs = (uint32_t)v; }
  LogInfo("Scan3D: %lu morceaux du flux couleur après chaque trame lidar\n", (unsigned long)flux_blocs);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_flux_blocs, s3d_flux_blocs, s3d_flux_blocs <n>. Morceaux du flux couleur par trame lidar);

static int32_t s3d_bloc(int32_t argc, char **argv)
{
  if (argc > 1)
  {
    int32_t v = atoi(argv[1]);
    if ((v >= 64) && (v <= (int32_t)FRAME_SIZE)) taille_envoi = (uint32_t)v;
  }
  LogInfo("Scan3D: %lu octets max par W6X_Net_Send\n", (unsigned long)taille_envoi);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_bloc, s3d_bloc, s3d_bloc [ octets 64..9092 ]. Taille max par envoi TCP);

static int32_t s3d_motif(int32_t argc, char **argv)
{
  if (argc > 1) motif = (uint32_t)atoi(argv[1]);
  LogInfo("Scan3D: motif %lu (0 carte simulee, 1 zeros, 2 texte)\n", (unsigned long)motif);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_motif, s3d_motif, s3d_motif [ 0:carte ; 1:zeros ; 2:texte ]. Contenu des trames);

static int32_t s3d_cadence(int32_t argc, char **argv)
{
  if (argc > 1) periode_ms = (uint32_t)atoi(argv[1]);
  LogInfo("Scan3D: une trame toutes les %lu ms\n", (unsigned long)periode_ms);
  return 0;
}
SHELL_CMD_EXPORT_ALIAS(s3d_cadence, s3d_cadence, s3d_cadence [ ms ]. Periode du capteur simule);
