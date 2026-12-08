/*
 * lidar_test.c  (voir lidar_test.h)
 * Inspiré de Projects/NUCLEO-H563ZI/Applications/53L9A1/53L9A1_PostprocessSingle/Src/vl53l9_app.c
 * (X-CUBE-53L9A1), en lecture synchrone et sans post-traitement.
 */
#include "lidar_test.h"
#include <string.h>
#include "bus_i2c1.h"
#include "logging.h"
#include "vl53l9.h"
#include "vl53l9_reg.h"
#include "vl53l9_platform.h"
#include "vl53l9_interface.h"
#include "vl53l9_device.h"
#include "vl53l9_utils.h"

#define LIDAR_PROFIL     VL53L9_USECASE_AR_PRECISION   /* 54 x 42 zones, contexte court */
#define TAILLE_BRUT_MAX  (15000U)                      /* trame brute binning 2 : 14 842 octets */

static uint8_t s_brut[TAILLE_BRUT_MAX];
static uint8_t s_calib[VL53L9_CALIB_DATA_SIZE];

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

  platform_power_reset(0U);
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

int Lidar_Test(uint32_t nb_trames)
{
  int ret;
  vl53l9_device_t *p_dev = &device[0];
  vl53l9_profile_t *p_prof = &g_ranging_profiles[LIDAR_PROFIL];
  uint16_t taille = 0U;
  uint8_t larg = 0U, haut = 0U;

  LogInfo("\nLidar: === essai VL53L9CX en I2C (D14/D15, XSHUT D7, INTR D4) ===\n");

  p_dev->bus = BusI2C1_Ouvrir(LIDAR_I2C_HZ);
  if (p_dev->bus == NULL) { return echec(1, 0, "ouverture I2C1"); }
  gpio_init();
  BusI2C1_CouperTofCamera();   /* ToF VL53L5CX de la caméra, aussi à 0x29 */

  /* 0. horloge AP_CLK sur D9 avant le reset XSHUT ; le driver reçoit la fréquence exacte */
  uint32_t f_clk = HorlogeLidar_Demarrer();
  if (f_clk != 0U) { p_dev->ext_clock = f_clk; }
  LogInfo("Lidar: horloge annoncee au capteur %lu Hz\n", (unsigned long)p_dev->ext_clock);

  /* 1. redémarrage par XSHUT puis lecture de l'identifiant */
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

  /* 2. chargement du firmware et démarrage */
  uint32_t t0 = HAL_GetTick();
  ret = vl53l9_init(p_dev);
  if ((ret != 0) && (p_dev->ext_clock != LIDAR_HORLOGE_HZ))
  {
    /* Si c'est l'oscillateur de la carte qui cadence le capteur, il faut lui annoncer 12 MHz */
    (void)echec(3, ret, "vl53l9_init (firmware) avec l'horloge de D9");
    p_dev->ext_clock = LIDAR_HORLOGE_HZ;
    LogInfo("Lidar: nouvel essai en annoncant %lu Hz (oscillateur de la carte)\n", (unsigned long)p_dev->ext_clock);
    platform_power_reset(0U);
    t0 = HAL_GetTick();
    ret = vl53l9_init(p_dev);
  }
  if ((ret != 0) && (p_dev->vdda == VDDA_2V8))
  {
    /* Si la STEVAL alimente AVDD en 3,3 V, le capteur doit le savoir */
    LogInfo("Lidar: echec avec VDDA 2,8 V apres %lu ms (fsm bloque ?), nouvel essai avec VDDA 3,3 V\n",
            (unsigned long)(HAL_GetTick() - t0));
    p_dev->vdda = VDDA_3V3;
    platform_power_reset(0U);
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
  LogInfo("Lidar: profil %u, %u x %u zones, trame brute %u octets, I2C %lu Hz\n",
          (unsigned)p_prof->id, larg, haut, taille, (unsigned long)LIDAR_I2C_HZ);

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
  (void)vl53l9_stop(p_dev);

  LogInfo("Lidar: %lu trames en %lu ms, soit %lu.%lu trames/s. Essai OK.\n",
          (unsigned long)ok, (unsigned long)duree,
          (unsigned long)((ok * 1000U) / (duree ? duree : 1U)),
          (unsigned long)(((ok * 10000U) / (duree ? duree : 1U)) % 10U));
  LogInfo("Lidar: distances brutes (avant etalonnage ST) : elles doivent suivre la main quand on l'approche.\n");
  return 0;
}
