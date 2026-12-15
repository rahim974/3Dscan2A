/*
 * lidar_test.c  (voir lidar_test.h)
 * Inspiré de Projects/NUCLEO-H563ZI/Applications/53L9A1/53L9A1_PostprocessSingle/Src/vl53l9_app.c
 * (X-CUBE-53L9A1), en lecture synchrone et sans post-traitement.
 */
#include "lidar_test.h"
#include <string.h>
#include <math.h>
#include "stm32n6570_discovery_conf.h"   /* LCD_LAYER_1_ADDRESS */
#include "bus_i2c1.h"
#include "bus_i3c1.h"
#include "logging.h"
#include "vl53l9.h"
#include "vl53l9_reg.h"
#include "vl53l9_platform.h"
#include "vl53l9_interface.h"
#include "vl53l9_device.h"
#include "vl53l9_utils.h"
#include "vl53l9_transform.h"

#define LIDAR_PROFIL     VL53L9_USECASE_AR_PRECISION   /* 54 x 42 zones, contexte court */
#if LIDAR_BUS_I3C
#define VITESSE_BUS()  BusI3C1_VitesseActuelle()
#else
#define VITESSE_BUS()  LIDAR_I2C_HZ
#endif
#define TAILLE_BRUT_MAX  (15000U)                      /* trame brute binning 2 : 14 842 octets */

static uint8_t s_brut[TAILLE_BRUT_MAX] __attribute__((aligned(4)));
static uint16_t s_taille;       /* taille de la trame brute du profil */
static int s_pret;              /* 1 : Lidar_Test a initialisé le capteur */
static int s_flux;              /* 1 : mesures en cours (flux) */
static uint8_t s_calib[VL53L9_CALIB_DATA_SIZE] __attribute__((aligned(4)));

/* ------------------------------ Étalonnage ST ------------------------------ */
/* Repris de firmware/lidar_imu_test/Src/lidar.c (branche Note-de-Seb). */
#define ZONES_ST  (54U * 42U)
static float s_mm[ZONES_ST];
static transform_t *s_tr;
static int s_tr_pret;
static memory_t   s_mem_in   = { .data = s_brut, .size = 0 };
static memory_t   s_mem_out  = { .data = (void *)s_mm, .size = sizeof s_mm };
static memories_t s_mems_in  = { .items = &s_mem_in,  .size = 1, .capacity = 1, .item_size = sizeof(memory_t) };
static memories_t s_mems_out = { .items = &s_mem_out, .size = 1, .capacity = 1, .item_size = sizeof(memory_t) };

static int flux_st(const char *nom, const char *format, uint32_t w, uint32_t h)
{
  property_t f  = { "format", { .val.v_string = (char *)format, .tid = VTID_STRING } };
  property_t pw = { "width",  { .val.v_uint32 = w, .tid = VTID_UINT32 } };
  property_t ph = { "height", { .val.v_uint32 = h, .tid = VTID_UINT32 } };
  properties_t *p = properties_new(3);
  if (p == NULL) { return -1; }
  properties_add(p, &f);
  properties_add(p, &pw);
  properties_add(p, &ph);
  capabilities_t *c = capabilities_new_simple(&p);
  int ret = transform_set_stream_capabilities(s_tr, nom, c);
  properties_free(p, NULL);
  capabilities_free(c, NULL);
  return ret;
}

/* Prépare l'étalonnage une seule fois, dans la tâche capteur (grande pile). */
static int etalonnage_st(void)
{
  if (s_tr_pret != 0) { return 0; }
  if (s_tr == NULL) { s_tr = vl53l9_transform_create(); }
  if (s_tr == NULL) { return -20; }
  s_mem_in.size = s_taille;
  if (transform_initialize(s_tr) != 0) { return -21; }
  if ((flux_st("raw", "3DMD", s_taille, 1U) != 0) || (flux_st("depth", "ZF32", 54U, 42U) != 0)) { return -22; }
  if (transform_set_control(s_tr, "calib-buffer", (value_t){ .val.v_ptr = s_calib, .tid = VTID_POINTER }) != 0) { return -23; }
  if (transform_prepare(s_tr) != 0) { return -24; }
  s_tr_pret = 1;
  LogInfo("Lidar: etalonnage ST pret\n");
  return 0;
}

/* Redémarrage du capteur par XSHUT. En I3C, le capteur perd son adresse
 * dynamique : on refait l'adressage (RSTDAA + ENTDAA). */
static int reveil(vl53l9_device_t *p_dev)
{
  platform_power_reset(0U);
#if LIDAR_BUS_I3C
  uint64_t pid = 0U;
  if (BusI3C1_AdresseDynamique(LIDAR_I3C_ADRESSE, BusI3C1_VitesseActuelle(), &pid) <= 0) { return -1; }
  p_dev->address = LIDAR_I3C_ADRESSE;
#else
  (void)p_dev;
#endif
  return 0;
}

static int echec(int etape, int ret, const char *quoi)
{
  vl53l9_status_t st = {0};
  LogInfo("Lidar: ECHEC etape %d (%s), code %d\n", etape, quoi, ret);
  if (vl53l9_get_status(&device[0], &st) == VL53L9_ERROR_NONE)
  {
    uint8_t e = 0U;
    (void)memcpy(&e, &st.error, 1U);
    uint8_t cmd = 0xFFU;
    (void)vl53l9_read8(&device[0], VL53L9_REGADDR_COMMAND, &cmd);
    LogInfo("Lidar: registre COMMAND = 0x%02X (0 = commande terminee, 1 = BOOT pas traite)\n", cmd);
    LogInfo("Lidar: statut fsm %u (1 pret a demarrer, 2 veille, 3 mesure) | erreur commande 0x%02X | code firmware 0x%04X | erreurs 0x%02X%s%s\n",
            st.fsm, st.command, st.firmware, e,
            st.error.pll_lock ? " [PLL non verrouillee : horloge AP_CLK ?]" : "",
            st.error.internal_fw ? " [erreur firmware interne]" : "");
  }
  return (ret != 0) ? ret : (-100 - etape);
}

static void gpio_init(void)
{
  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();

  HAL_GPIO_WritePin(LIDAR_XSHUT_PORT, LIDAR_XSHUT_PIN, GPIO_PIN_RESET);
  g.Pin = LIDAR_XSHUT_PIN;
  g.Mode = GPIO_MODE_OUTPUT_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LIDAR_XSHUT_PORT, &g);

  g.Pin = LIDAR_INTR_PIN;
  g.Mode = GPIO_MODE_INPUT;
  g.Pull = GPIO_PULLUP;                 /* INTR active à 0 */
  HAL_GPIO_Init(LIDAR_INTR_PORT, &g);
}

/* Attend une trame : broche INTR, puis à défaut le registre FRAME_READY */
static int attendre_trame(vl53l9_device_t *p_dev, uint32_t timeout_ms)
{
  if (platform_wait_for_event(PLATFORM_GPIO_IT_EVT, timeout_ms) == 0)
  {
    platform_acknowledge_event(PLATFORM_GPIO_IT_EVT);
    return 0;
  }
  uint8_t pret = 0U;
  if ((vl53l9_poll_frame(p_dev, &pret) == VL53L9_ERROR_NONE) && (pret != 0U))
  {
    LogInfo("Lidar: trame prete mais INTR (D4) n'est pas passee a 0 : fil INTR ?\n");
    return 0;
  }
  return -1;
}

extern const uint8_t g_vl53l9_fw_patch[];
#define TAILLE_PATCH_DIAG  (9865U)   /* taille de g_vl53l9_fw_patch dans X-CUBE-53L9A1 v1.1.0 */

/* Diagnostic : après un reset XSHUT, on écrit les réglages de démarrage et tout
 * le patch firmware, puis on les relit bloc par bloc pour détecter toute erreur I2C. */
static void relecture(vl53l9_device_t *p_dev)
{
  uint32_t clk = 0U;
  uint8_t b[256], vdda = 0xFFU, vddio = 0xFFU, fsm = 0xFFU;
  uint32_t erreurs = 0U, premier_off = 0U;
  uint8_t premier_ecrit = 0U, premier_relu = 0U;
  int r_wr, r_rd = 0;

  (void)reveil(p_dev);
  HAL_Delay(20U);
  (void)vl53l9_read8(p_dev, VL53L9_REGADDR_SYSTEM_FSM, &fsm);
  (void)vl53l9_write32(p_dev, VL53L9_REGADDR_EXT_CLOCK, p_dev->ext_clock);
  (void)vl53l9_read32(p_dev, VL53L9_REGADDR_EXT_CLOCK, &clk);
  (void)vl53l9_write8(p_dev, VL53L9_REGADDR_VDDA_CFG, (uint8_t)p_dev->vdda);
  (void)vl53l9_write8(p_dev, VL53L9_REGADDR_VDDIO_CFG, (uint8_t)p_dev->vddio);
  (void)vl53l9_read8(p_dev, VL53L9_REGADDR_VDDA_CFG, &vdda);
  (void)vl53l9_read8(p_dev, VL53L9_REGADDR_VDDIO_CFG, &vddio);
  LogInfo("Lidar: relecture apres reset : fsm %u | EXT_CLOCK ecrit %lu relu %lu | VDDA ecrit %u relu %u | VDDIO ecrit %u relu %u\n",
          fsm, (unsigned long)p_dev->ext_clock, (unsigned long)clk, (unsigned)p_dev->vdda, vdda, (unsigned)p_dev->vddio, vddio);

  r_wr = vl53l9_write(p_dev, VL53L9_REGADDR_FWPATCH, (uint8_t *)&g_vl53l9_fw_patch[0], TAILLE_PATCH_DIAG);
  for (uint32_t off = 0U; off < TAILLE_PATCH_DIAG; off += sizeof(b))
  {
    uint32_t n = TAILLE_PATCH_DIAG - off;
    if (n > sizeof(b)) { n = sizeof(b); }
    memset(b, 0, n);
    r_rd = vl53l9_read(p_dev, (uint16_t)(VL53L9_REGADDR_FWPATCH + off), b, n);
    if (r_rd != 0) { erreurs = TAILLE_PATCH_DIAG; premier_off = off; break; }
    for (uint32_t i = 0U; i < n; i++)
    {
      if (b[i] != g_vl53l9_fw_patch[off + i])
      {
        if (erreurs == 0U)
        {
          premier_off = off + i;
          premier_ecrit = g_vl53l9_fw_patch[off + i];
          premier_relu = b[i];
        }
        erreurs++;
      }
    }
  }
  LogInfo("Lidar: relecture complete du firmware (%u octets, wr %d, rd %d) : %lu difference(s)",
          (unsigned)TAILLE_PATCH_DIAG, r_wr, r_rd, (unsigned long)erreurs);
  if (erreurs > 0U)
  {
    LogInfo(" (1ere a +%lu : ecrit 0x%02X, relu 0x%02X)\n",
            (unsigned long)premier_off, (unsigned)premier_ecrit, (unsigned)premier_relu);
  }
  else
  {
    LogInfo(" -> 100%% identique\n");
  }
}

#if LIDAR_BUS_I3C
/* Une trame en mesure manuelle ; vérifie la cohérence (taille, compteur qui avance). */
static int trame_controle(vl53l9_device_t *p_dev, uint16_t taille, uint32_t *p_cpt, uint32_t *p_ms)
{
  if (vl53l9_trigger_frame(p_dev) != 0) { return -1; }
  if (attendre_trame(p_dev, 1000U) != 0) { return -2; }
  uint32_t t = HAL_GetTick();
  if (vl53l9_get_frame(p_dev, s_brut, taille) != 0) { return -3; }
  *p_ms = HAL_GetTick() - t;
  vl53l9_frame_t f = {0};
  if ((vl53l9_utils_parse_frame(s_brut, taille, &f) != 0) || (f.p_metadata == NULL)) { return -4; }
  if ((f.p_metadata->frame_width != 54U) || (f.p_metadata->frame_height != 42U)) { return -5; }
  if ((*p_cpt != 0U) && (f.p_metadata->frame_counter != (*p_cpt + 1U))) { return -6; }
  *p_cpt = f.p_metadata->frame_counter;
  return 0;
}

/* Monte la vitesse I3C par paliers tant que 8 trames passent sans aucune erreur
 * ni reprise ; garde le dernier palier propre. */
static void monter_vitesse(vl53l9_device_t *p_dev, uint16_t taille, uint32_t cpt)
{
  static const uint32_t paliers[] = { 2500000U, 5000000U, 6250000U, 8333333U, 10000000U, 12500000U };
  uint32_t bonne = BusI3C1_VitesseActuelle();
  for (uint32_t i = 0U; i < (sizeof(paliers) / sizeof(paliers[0])); i++)
  {
    if (paliers[i] <= bonne) { continue; }
    if (BusI3C1_Vitesse(paliers[i]) != 0) { break; }
    uint32_t rep0 = BusI3C1_NbReprises(), ms = 0U, ms_tot = 0U;
    int r = 0;
    uint32_t n;
    for (n = 0U; (n < 8U) && (r == 0); n++) { r = trame_controle(p_dev, taille, &cpt, &ms); ms_tot += ms; }
    uint32_t rep = BusI3C1_NbReprises() - rep0;
    if ((r != 0) || (rep != 0U))
    {
      LogInfo("Lidar: I3C %lu Hz : ECHEC (trame %lu, code %d, %lu reprise(s)) -> on reste a %lu Hz\n",
              (unsigned long)paliers[i], (unsigned long)n, r, (unsigned long)rep, (unsigned long)bonne);
      (void)BusI3C1_Vitesse(bonne);
      cpt = 0U;   /* une trame a pu se perdre */
      break;
    }
    LogInfo("Lidar: I3C %lu Hz : 8 trames OK, lecture %lu ms/trame\n",
            (unsigned long)paliers[i], (unsigned long)(ms_tot / 8U));
    bonne = paliers[i];
  }
  LogInfo("Lidar: vitesse I3C retenue %lu Hz\n", (unsigned long)BusI3C1_VitesseActuelle());
}
#endif

int Lidar_Test(uint32_t nb_trames)
{
  int ret;
  vl53l9_device_t *p_dev = &device[0];
  vl53l9_profile_t *p_prof = &g_ranging_profiles[LIDAR_PROFIL];
  uint16_t taille = 0U;
  uint8_t larg = 0U, haut = 0U;

  LogInfo("\nLidar: === essai VL53L9CX en %s (%s, XSHUT D7, INTR D4) ===\n", LIDAR_BUS_I3C ? "I3C" : "I2C",
          (LIDAR_BUS_I3C && BUS_I3C_SEPARE) ? "I3C2 sur STMod+ : SCL PH7 broche 8, SDA PC11 broche 11" : "D14/D15");

#if LIDAR_BUS_I3C
  (void)BusI2C1_Ouvrir(LIDAR_I2C_HZ);   /* broches en I2C le temps de couper le ToF de la caméra */
#else
  p_dev->bus = BusI2C1_Ouvrir(LIDAR_I2C_HZ);
  if (p_dev->bus == NULL) { return echec(1, 0, "ouverture I2C1"); }
#endif
  gpio_init();
  BusI2C1_CouperTofCamera();   /* ToF VL53L5CX de la caméra, aussi à 0x29 */

  /* 0. horloge AP_CLK sur D9 avant le reset XSHUT ; le driver reçoit la fréquence exacte */
  uint32_t f_clk = HorlogeLidar_Demarrer();
  if (f_clk != 0U) { p_dev->ext_clock = f_clk; }
  LogInfo("Lidar: horloge annoncee au capteur %lu Hz\n", (unsigned long)p_dev->ext_clock);

  /* 1. redémarrage par XSHUT puis lecture de l'identifiant */
#if LIDAR_BUS_I3C
  LogInfo("Lidar: bus I3C (push-pull %lu Hz), adresse dynamique 0x%02X\n", (unsigned long)LIDAR_I3C_HZ, (unsigned)LIDAR_I3C_ADRESSE);
  p_dev->bus = BusI3C1_Ouvrir(LIDAR_I3C_HZ);
  if (p_dev->bus == NULL) { return echec(1, 0, "ouverture I3C1"); }
  p_dev->bus_type = PLATFORM_BUS_I3C;
  if (reveil(p_dev) != 0) { return echec(2, -1, "adressage I3C : aucun capteur (ENTDAA)"); }
  {
    uint32_t v = 0U;
    int r = vl53l9_get_device_id(p_dev, &v);
    LogInfo("Lidar: I3C adresse 0x%02X : %s, identifiant 0x%08lX\n", (unsigned)p_dev->address,
            (r == 0) ? "repond" : "pas de reponse", (unsigned long)v);
    if (r != 0) { return echec(2, r, "lecture identifiant en I3C"); }
  }
#else
  platform_power_reset(0U);
  /* Essai : la STEVAL-VL53L9 répond à 0x55 et 0x5D mais pas à 0x29 ;
   * on cherche le VL53L9CX à ces adresses (7 bits). */
  static const uint8_t candidats[] = { 0x29U, 0x55U, 0x5DU };
  uint32_t id = 0U;
  int trouve = -1;
  for (uint32_t i = 0U; i < sizeof(candidats); i++)
  {
    uint32_t v = 0U;
    p_dev->address = (uint8_t)(candidats[i] << 1);
    int r = vl53l9_get_device_id(p_dev, &v);
    LogInfo("Lidar: adresse 0x%02X : %s, identifiant 0x%08lX\n", candidats[i],
            (r == 0) ? "repond" : "pas de reponse", (unsigned long)v);
    if ((r == 0) && (trouve < 0)) { trouve = (int)i; id = v; }
  }
  if (trouve < 0)
  {
    p_dev->address = VL53L9_DEFAULT_ADDRESS;
    return echec(2, -1, "lecture identifiant : aucune reponse a 0x29, 0x55, 0x5D");
  }
  p_dev->address = (uint8_t)(candidats[trouve] << 1);
  LogInfo("Lidar: essai a l'adresse 0x%02X, identifiant 0x%08lX\n", candidats[trouve], (unsigned long)id);
#endif

  /* 2. chargement du firmware et démarrage */
  uint32_t t0 = HAL_GetTick();
  ret = vl53l9_init(p_dev);
  if ((ret != 0) && (p_dev->ext_clock != LIDAR_HORLOGE_HZ))
  {
    /* Si c'est l'oscillateur de la carte qui cadence le capteur, il faut lui annoncer 12 MHz */
    (void)echec(3, ret, "vl53l9_init (firmware) avec l'horloge de D9");
    p_dev->ext_clock = LIDAR_HORLOGE_HZ;
    LogInfo("Lidar: nouvel essai en annoncant %lu Hz (oscillateur de la carte)\n", (unsigned long)p_dev->ext_clock);
    (void)reveil(p_dev);
    t0 = HAL_GetTick();
    ret = vl53l9_init(p_dev);
  }
  if ((ret != 0) && (p_dev->vdda == VDDA_2V8))
  {
    /* Si la STEVAL alimente AVDD en 3,3 V, le capteur doit le savoir */
    LogInfo("Lidar: echec avec VDDA 2,8 V apres %lu ms (fsm bloque ?), nouvel essai avec VDDA 3,3 V\n",
            (unsigned long)(HAL_GetTick() - t0));
    p_dev->vdda = VDDA_3V3;
    (void)reveil(p_dev);
    t0 = HAL_GetTick();
    ret = vl53l9_init(p_dev);
    LogInfo("Lidar: essai VDDA 3,3 V : %s (code %d)\n", (ret == 0) ? "OK" : "echec", ret);
  }
  if (ret != 0)
  {
    LogInfo("Lidar: echec apres %lu ms\n", (unsigned long)(HAL_GetTick() - t0));
    (void)echec(3, ret, "vl53l9_init (firmware)");
    relecture(p_dev);
    return ret;
  }
  LogInfo("Lidar: firmware charge et demarre en %lu ms\n", (unsigned long)(HAL_GetTick() - t0));

  /* 3. données d'étalonnage (servent au post-traitement, lues ici pour vérifier) */
  ret = vl53l9_get_calib_data(p_dev, s_calib);
  if (ret != 0) { return echec(4, ret, "lecture etalonnage"); }

  /* 4. profil de mesure */
  ret = vl53l9_utils_set_profile(p_dev, p_prof);
  if (ret != 0) { return echec(5, ret, "profil"); }
  (void)vl53l9_get_raw_buffer_size(p_prof->binning, &taille);
  (void)vl53l9_utils_get_resolution(p_prof->binning, &larg, &haut);
  if ((taille == 0U) || (taille > sizeof(s_brut))) { return echec(5, 0, "taille de trame"); }
  LogInfo("Lidar: profil %u, %u x %u zones, trame brute %u octets, %s %lu Hz\n",
          (unsigned)p_prof->id, larg, haut, taille, LIDAR_BUS_I3C ? "I3C" : "I2C",
          (unsigned long)VITESSE_BUS());

  /* 5. mesures, une trame à la demande */
  ret = vl53l9_set_sync_mode(p_dev, VL53L9_SYNC_MANUAL);
  if (ret != 0) { return echec(6, ret, "mode manuel"); }
  ret = vl53l9_start(p_dev);
  if (ret != 0) { return echec(6, ret, "demarrage mesure"); }

  uint32_t debut = HAL_GetTick();
  uint32_t ok = 0U;
  for (uint32_t n = 0U; n < nb_trames; n++)
  {
    ret = vl53l9_trigger_frame(p_dev);
    if (ret != 0) { (void)vl53l9_stop(p_dev); return echec(7, ret, "declenchement"); }
    if (attendre_trame(p_dev, 1000U) != 0) { (void)vl53l9_stop(p_dev); return echec(7, 0, "pas de trame en 1 s"); }

    uint32_t tl = HAL_GetTick();
    ret = vl53l9_get_frame(p_dev, s_brut, taille);
    if (ret != 0) { (void)vl53l9_stop(p_dev); return echec(8, ret, "lecture trame"); }
    tl = HAL_GetTick() - tl;

    vl53l9_frame_t f = {0};
    ret = vl53l9_utils_parse_frame(s_brut, taille, &f);
    if ((ret != 0) || (f.p_distance == NULL) || (f.p_metadata == NULL)) { (void)vl53l9_stop(p_dev); return echec(9, ret, "decodage trame"); }

    /* distance brute : centre, et min/max des zones marquées valides */
    uint32_t w = f.p_metadata->frame_width, h = f.p_metadata->frame_height;
    if ((w == 0U) || (h == 0U) || ((w * h) > ((uint32_t)larg * haut))) { w = larg; h = haut; }
    vl53l9_distance_t c = f.p_distance[(h / 2U) * w + (w / 2U)];
    uint32_t dmin = 0xFFFFU, dmax = 0U, nval = 0U;
    for (uint32_t i = 0U; i < (w * h); i++)
    {
      if (f.p_distance[i].flag != 0U) { continue; }
      uint32_t d = f.p_distance[i].value;
      if (d < dmin) { dmin = d; }
      if (d > dmax) { dmax = d; }
      nval++;
    }
    if (nval == 0U) { dmin = 0U; }
    LogInfo("Lidar: trame %lu  %lux%lu  temp %u  statut %u  erreur 0x%04X | centre %u%s | min %lu max %lu (%lu zones sans drapeau) | lecture %lu ms\n",
            (unsigned long)f.p_metadata->frame_counter, (unsigned long)w, (unsigned long)h,
            (unsigned)f.p_metadata->temperature, (unsigned)f.p_metadata->error_status,
            (unsigned)f.p_metadata->error_code, (unsigned)c.value, (c.flag != 0U) ? " (drapeau)" : "",
            (unsigned long)dmin, (unsigned long)dmax, (unsigned long)nval, (unsigned long)tl);
    ok++;
  }
  uint32_t duree = HAL_GetTick() - debut;
#if LIDAR_BUS_I3C
  monter_vitesse(p_dev, taille, 0U);
#endif
  (void)vl53l9_stop(p_dev);
  s_pret = 1;
  s_taille = taille;

  LogInfo("Lidar: %lu trames en %lu ms, soit %lu.%lu trames/s. Essai OK.\n",
          (unsigned long)ok, (unsigned long)duree,
          (unsigned long)((ok * 1000U) / (duree ? duree : 1U)),
          (unsigned long)(((ok * 10000U) / (duree ? duree : 1U)) % 10U));
  LogInfo("Lidar: distances brutes (avant etalonnage ST) : elles doivent suivre la main quand on l'approche.\n");
  return 0;
}

/* ------------------------------ Flux continu ------------------------------- */
int Lidar_Flux_Demarrer(void)
{
  vl53l9_device_t *p_dev = &device[0];
  if (s_pret == 0) { return -1; }
  if (s_flux != 0) { return 0; }
#if !LIDAR_BUS_I3C
  if (BusI2C1_Ouvrir(LIDAR_I2C_HZ) == NULL) { return -2; }
#endif
  int ret = vl53l9_set_sync_mode(p_dev, VL53L9_SYNC_MANUAL);
  if (ret == 0) { ret = vl53l9_start(p_dev); }
  if (ret != 0) { return echec(10, ret, "redemarrage des mesures (flux)"); }
  s_flux = 1;
  LogInfo("Lidar: flux continu demarre (trame brute %u octets, %s %lu Hz)\n",
          (unsigned)s_taille, LIDAR_BUS_I3C ? "I3C" : "I2C", (unsigned long)VITESSE_BUS());
  return 0;
}

int Lidar_Flux_Lire(uint8_t *zones, uint32_t largeur, uint32_t hauteur, uint32_t *compteur)
{
  vl53l9_device_t *p_dev = &device[0];
  if ((s_flux == 0) || (zones == NULL)) { return -1; }

  /* la mesure suivante est lancée avant le calcul : le capteur expose pendant que l'étalonnage tourne */
  static int declenche;
  int ret = 0;
  if (declenche == 0) { ret = vl53l9_trigger_frame(p_dev); }
  declenche = 0;
  if (ret != 0) { return ret; }
  if (attendre_trame(p_dev, 2000U) != 0) { return -5; }
  ret = vl53l9_get_frame(p_dev, s_brut, s_taille);
  if (ret != 0) { return ret; }
  declenche = (vl53l9_trigger_frame(p_dev) == 0);

  vl53l9_frame_t f = {0};
  ret = vl53l9_utils_parse_frame(s_brut, s_taille, &f);
  if ((ret != 0) || (f.p_distance == NULL) || (f.p_metadata == NULL)) { return (ret != 0) ? ret : -9; }

  ret = etalonnage_st();
  if (ret != 0) { return ret; }
  stream_buffer_t sb[2] = {
    { .name = "raw",   .buffer = { .memories = &s_mems_in,  .nb = 1 } },
    { .name = "depth", .buffer = { .memories = &s_mems_out, .nb = 1 } } };
  stream_buffers_t sbs = { .items = sb, .size = 2, .capacity = 2, .item_size = sizeof(stream_buffer_t) };
  int rt = transform_process_stream(s_tr, &sbs);
  if (rt != 0) { LogInfo("Lidar: calcul ST en echec (%d)\n", rt); return -25; }

  uint32_t w = f.p_metadata->frame_width, h = f.p_metadata->frame_height;
  if ((w == 0U) || (h == 0U) || ((w * h) > ((uint32_t)TAILLE_BRUT_MAX / 2U))) { w = largeur; h = hauteur; }
  memset(zones, 0, largeur * hauteur * 4U);
  for (uint32_t y = 0U; (y < h) && (y < hauteur); y++)
  {
    for (uint32_t x = 0U; (x < w) && (x < largeur); x++)
    {
      uint32_t i = y * w + x;
      uint8_t *z = &zones[(y * largeur + x) * 4U];
      float mm = (i < ZONES_ST) ? s_mm[i] : 0.0f;
      int valide = (mm > 0.0f) && (mm < 12000.0f);     /* 12000 = zone invalide pour la bibliothèque ST */
      uint16_t d = valide ? (uint16_t)(mm + 0.5f) : 0U;
      uint32_t conf = 200U;
      if (f.p_amplitude != NULL)
      {
        conf = (uint32_t)f.p_amplitude[i] / 4U;   /* amplitude du signal -> 0..255 */
        if (conf > 255U) { conf = 255U; }
      }
      z[0] = (uint8_t)d;
      z[1] = (uint8_t)(d >> 8);
      z[2] = (uint8_t)conf;
      z[3] = valide ? 5U : 0U;
    }
  }
  if (compteur != NULL) { *compteur = f.p_metadata->frame_counter; }
  return 0;
}

/* ----------------------- Nuage de points sur l'écran du DK ----------------------- */
/* Fond RGB565 800x480 (couche 0 du LTDC) : nuage de points qui tourne lentement,
 * couleurs selon la distance (échelle auto 5-95 %, lissée), plus une petite carte
 * de profondeur en bas à droite. On efface seulement les points de l'image précédente
 * (pas de clignotement). Zones de 4 octets : distance LE, confiance, statut (5 = valide). */
#define ECR_W      800
#define ECR_H      480
#define ECR_ZONES  (54U * 42U)
#define ECR_PT     3            /* côté d'un point, en pixels */
#define ECR_CARTE  3            /* agrandissement de la carte en bas à droite */
static uint32_t s_ecr_prec[ECR_ZONES];   /* position (y*W+x) + 1 du point précédent, 0 = aucun */
static float s_ecr_lo, s_ecr_hi;
static uint32_t s_ecr_t0;

static uint16_t couleur_profondeur(float u)   /* u 0 (près) .. 1 (loin) : rouge -> jaune -> vert -> bleu */
{
  if (u < 0.0f) { u = 0.0f; }
  if (u > 1.0f) { u = 1.0f; }
  float r, g, b;
  if (u < 0.33f)      { float k = u / 0.33f;           r = 1.0f;     g = k;    b = 0.0f; }
  else if (u < 0.66f) { float k = (u - 0.33f) / 0.33f; r = 1.0f - k; g = 1.0f; b = k * 0.3f; }
  else                { float k = (u - 0.66f) / 0.34f; r = 0.0f;     g = 1.0f - k; b = 0.3f + 0.7f * k; }
  return (uint16_t)((((uint32_t)(r * 31.0f)) << 11) | (((uint32_t)(g * 63.0f)) << 5) | (uint32_t)(b * 31.0f));
}

static void carre(uint16_t *fond, int x, int y, int c, uint16_t col)
{
  for (int j = 0; j < c; j++)
  {
    if (((y + j) < 0) || ((y + j) >= ECR_H)) { continue; }
    for (int i = 0; i < c; i++)
    {
      if (((x + i) < 0) || ((x + i) >= ECR_W)) { continue; }
      fond[(y + j) * ECR_W + (x + i)] = col;
    }
  }
}

void Lidar_Ecran_Dessiner(uint16_t *fond, const uint8_t *zones, uint32_t largeur, uint32_t hauteur, uint32_t pas)
{
  if ((fond == NULL) || (zones == NULL) || ((largeur * hauteur) > ECR_ZONES)) { return; }
  static uint16_t hist[256];
  uint32_t n = largeur * hauteur, nv = 0U;

  /* échelle : percentiles 5 et 95 des zones valides (histogramme, pas de 4) */
  memset(hist, 0, sizeof(hist));
  for (uint32_t i = 0U; i < n; i++)
  {
    const uint8_t *z = &zones[i * pas];
    if (z[3] != 5U) { continue; }
    uint32_t d = (uint32_t)(z[0] | (z[1] << 8)) / 4U;
    hist[(d > 255U) ? 255U : d]++;
    nv++;
  }
  if (nv < 20U) { return; }
  uint32_t cumul = 0U, b_lo = 0U, b_hi = 255U;
  int lo_ok = 0;
  for (uint32_t b = 0U; b < 256U; b++)
  {
    cumul += hist[b];
    if ((lo_ok == 0) && (cumul * 20U >= nv)) { b_lo = b; lo_ok = 1; }
    if (cumul * 20U >= nv * 19U) { b_hi = b; break; }
  }
  float lo = (float)(b_lo * 4U), hi = (float)(b_hi * 4U + 4U);
  if (hi < lo + 20.0f) { hi = lo + 20.0f; }
  if (s_ecr_hi <= 0.0f) { s_ecr_lo = lo; s_ecr_hi = hi; }
  s_ecr_lo += 0.2f * (lo - s_ecr_lo);
  s_ecr_hi += 0.2f * (hi - s_ecr_hi);
  float zc = 0.5f * (s_ecr_lo + s_ecr_hi);

  /* rotation lente autour de l'axe vertical : +-35 degrés en 10 s */
  if (s_ecr_t0 == 0U) { s_ecr_t0 = HAL_GetTick(); }
  float t = (float)(HAL_GetTick() - s_ecr_t0) / 1000.0f;
  float ph = 6.2831853f * t / 10.0f;
  float a = 0.61f * sinf(ph);
  float ca = cosf(a), sa = sinf(a);
  const float k = 0.01745f;               /* ~1 degré par zone */
  float echelle = 330.0f / (0.47f * zc + 1.0f);

  /* effacer les points précédents */
  for (uint32_t i = 0U; i < ECR_ZONES; i++)
  {
    if (s_ecr_prec[i] != 0U)
    {
      uint32_t p = s_ecr_prec[i] - 1U;
      carre(fond, (int)(p % ECR_W), (int)(p / ECR_W), ECR_PT, 0x0000U);
      s_ecr_prec[i] = 0U;
    }
  }
  /* dessiner le nuage */
  for (uint32_t zy = 0U; zy < hauteur; zy++)
  {
    for (uint32_t zx = 0U; zx < largeur; zx++)
    {
      uint32_t i = zy * largeur + zx;
      const uint8_t *z = &zones[i * pas];
      if (z[3] != 5U) { continue; }
      float d = (float)(z[0] | (z[1] << 8));
      float X = d * ((float)zx - 0.5f * (float)(largeur - 1U)) * k;
      float Y = d * ((float)zy - 0.5f * (float)(hauteur - 1U)) * k;
      float Z = d - zc;
      float xr = X * ca + Z * sa;
      float zr = -X * sa + Z * ca;
      float persp = 1.0f / (1.0f + zr / (3.0f * zc + 1.0f));
      int sx = (int)(400.0f + xr * echelle * persp);
      int sy = (int)(240.0f + Y * echelle * persp);
      if ((sx < 0) || (sx >= (ECR_W - ECR_PT)) || (sy < 0) || (sy >= (ECR_H - ECR_PT))) { continue; }
      carre(fond, sx, sy, ECR_PT, couleur_profondeur((d - s_ecr_lo) / (s_ecr_hi - s_ecr_lo)));
      s_ecr_prec[i] = (uint32_t)(sy * ECR_W + sx) + 1U;
    }
  }
  /* petite carte de profondeur en bas à droite */
  int x0 = ECR_W - (int)largeur * ECR_CARTE - 8, y0 = ECR_H - (int)hauteur * ECR_CARTE - 8;
  for (uint32_t zy = 0U; zy < hauteur; zy++)
  {
    for (uint32_t zx = 0U; zx < largeur; zx++)
    {
      const uint8_t *z = &zones[(zy * largeur + zx) * pas];
      uint16_t col = 0x4208U;   /* gris : zone invalide */
      if (z[3] == 5U) { col = couleur_profondeur(((float)(z[0] | (z[1] << 8)) - s_ecr_lo) / (s_ecr_hi - s_ecr_lo)); }
      carre(fond, x0 + (int)zx * ECR_CARTE, y0 + (int)zy * ECR_CARTE, ECR_CARTE, col);
    }
  }
  SCB_CleanDCache_by_Addr((void *)fond, (int32_t)(ECR_W * ECR_H * 2));
}

/* Échelle auto (percentiles 5-95 des zones valides, lissée) ; 0 si trop peu de zones. */
static int echelle_auto(const uint8_t *zones, uint32_t n, uint32_t pas)
{
  static uint16_t h[256];
  uint32_t nv = 0U;
  memset(h, 0, sizeof(h));
  for (uint32_t i = 0U; i < n; i++)
  {
    const uint8_t *z = &zones[i * pas];
    if (z[3] != 5U) { continue; }
    uint32_t d = (uint32_t)(z[0] | (z[1] << 8)) / 4U;
    h[(d > 255U) ? 255U : d]++;
    nv++;
  }
  if (nv < 20U) { return 0; }
  uint32_t cumul = 0U, b_lo = 0U, b_hi = 255U;
  int lo_ok = 0;
  for (uint32_t b = 0U; b < 256U; b++)
  {
    cumul += h[b];
    if ((lo_ok == 0) && (cumul * 20U >= nv)) { b_lo = b; lo_ok = 1; }
    if (cumul * 20U >= nv * 19U) { b_hi = b; break; }
  }
  float lo = (float)(b_lo * 4U), hi = (float)(b_hi * 4U + 4U);
  if (hi < lo + 20.0f) { hi = lo + 20.0f; }
  if (s_ecr_hi <= 0.0f) { s_ecr_lo = lo; s_ecr_hi = hi; }
  s_ecr_lo += 0.2f * (lo - s_ecr_lo);
  s_ecr_hi += 0.2f * (hi - s_ecr_hi);
  return 1;
}

/* Incrustation 2D (carte de profondeur) dans la couche de statut ARGB4444, en haut à gauche,
 * par-dessus l'image de la caméra. */
#define INC_X     8
#define INC_Y     8
#define INC_ZOOM  4
void Lidar_Ecran_Incrustation(uint16_t *statut, const uint8_t *zones, uint32_t largeur, uint32_t hauteur, uint32_t pas)
{
  if (statut == NULL) { statut = (uint16_t *)LCD_LAYER_1_ADDRESS; }   /* couche 1 du LTDC (statut) */
  if ((zones == NULL) || ((largeur * hauteur) > ECR_ZONES)) { return; }
  (void)echelle_auto(zones, largeur * hauteur, pas);
  float plage = (s_ecr_hi > s_ecr_lo) ? (s_ecr_hi - s_ecr_lo) : 1.0f;
  /* cadre noir 2 px */
  for (int y = INC_Y - 2; y < INC_Y + (int)hauteur * INC_ZOOM + 2; y++)
  {
    for (int x = INC_X - 2; x < INC_X + (int)largeur * INC_ZOOM + 2; x++)
    {
      if ((x >= 0) && (y >= 0)) { statut[y * ECR_W + x] = 0xF000U; }
    }
  }
  for (uint32_t zy = 0U; zy < hauteur; zy++)
  {
    for (uint32_t zx = 0U; zx < largeur; zx++)
    {
      const uint8_t *z = &zones[(zy * largeur + zx) * pas];
      uint16_t c = 0xF444U;   /* gris : zone invalide */
      if (z[3] == 5U)
      {
        uint16_t rgb = couleur_profondeur(((float)(z[0] | (z[1] << 8)) - s_ecr_lo) / plage);
        c = (uint16_t)(0xF000U | (((rgb >> 12) & 0xFU) << 8) | (((rgb >> 7) & 0xFU) << 4) | ((rgb >> 1) & 0xFU));
      }
      for (int j = 0; j < INC_ZOOM; j++)
      {
        uint16_t *ligne = &statut[(INC_Y + (int)zy * INC_ZOOM + j) * ECR_W + INC_X + (int)zx * INC_ZOOM];
        for (int i = 0; i < INC_ZOOM; i++) { ligne[i] = c; }
      }
    }
  }
  SCB_CleanDCache_by_Addr((void *)statut, (int32_t)(ECR_W * (INC_Y + (int)hauteur * INC_ZOOM + 2) * 2));
}
