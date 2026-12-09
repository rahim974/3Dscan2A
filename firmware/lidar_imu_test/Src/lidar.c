/* Lidar STEVAL-VL53L9 (VL53L9CX) en I2C : detection, demarrage, images 54 x 42.
 * Pilote et etalonnage ST X-CUBE-53L9A1 v1.1.0 (dossier ST), sans dependance a l'IMU. */
#include "lidar.h"
#include "bus_i2c1.h"
#include "logging.h"
#include "vl53l9.h"
#include "vl53l9_device.h"
#include "vl53l9_interface.h"
#include "vl53l9_utils.h"
#include "vl53l9_transform.h"

#define LIDAR_W            54u
#define LIDAR_H            42u
#define LIDAR_ZONES        (LIDAR_W * LIDAR_H)
#define LIDAR_BRUT         14842u

static I2C_HandleTypeDef *s_bus;
static uint8_t  s_brut[LIDAR_BRUT] __attribute__((aligned(4)));
static uint8_t  s_calib[VL53L9_CALIB_DATA_SIZE] __attribute__((aligned(4)));
static float    s_mm[LIDAR_ZONES];
static transform_t *s_tr;

static memory_t        s_mem_in  = { .data = s_brut, .size = LIDAR_BRUT };
static memory_t        s_mem_out = { .data = (void *)s_mm, .size = sizeof s_mm };
static memories_t      s_mems_in  = { .items = &s_mem_in,  .size = 1, .capacity = 1, .item_size = sizeof(memory_t) };
static memories_t      s_mems_out = { .items = &s_mem_out, .size = 1, .capacity = 1, .item_size = sizeof(memory_t) };

bool (*Lidar_ApresLecture)(void) = NULL;

static bool Present(uint8_t a7)
{
  return HAL_I2C_IsDeviceReady(s_bus, (uint16_t)(a7 << 1), 2, 10) == HAL_OK;
}

void Lidar_Bus(I2C_HandleTypeDef *bus)
{
  s_bus = bus;
  device[0].bus = bus;
}

/* A appeler avant d'ouvrir le bus : horloge presente, lidar maintenu eteint */
void Lidar_Preparer(void)
{
  GPIO_InitTypeDef g = {0};
  BusI2C1_CouperTofCamera();              /* capteur de distance du module camera, aussi a 0x29 */
  uint32_t f = HorlogeLidar_Demarrer();   /* avant de liberer XSHUT */
  if (f != 0) { device[0].ext_clock = f; }
  platform_profiler_enable();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  HAL_GPIO_WritePin(LIDAR_XSHUT_PORT, LIDAR_XSHUT_PIN, GPIO_PIN_RESET);
  g.Pin = LIDAR_XSHUT_PIN; g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL; g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LIDAR_XSHUT_PORT, &g);
  g.Pin = LIDAR_INTR_PIN; g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(LIDAR_INTR_PORT, &g);
  HAL_Delay(50);
}

/* Le lidar doit apparaitre a 0x29 quand XSHUT passe a 1, pas avant */
bool Lidar_Detecter(I2C_HandleTypeDef *bus)
{
  Lidar_Bus(bus);
  bool avant = Present(0x29);
  HAL_GPIO_WritePin(LIDAR_XSHUT_PORT, LIDAR_XSHUT_PIN, GPIO_PIN_SET);
  HAL_Delay(50);
  bool ok = Present(0x29) && !avant;
  Journal("    Lidar 0x29 : %s\r\n", ok ? "OK, apparait avec XSHUT" :
          avant ? "repond meme eteint : autre capteur a 0x29, ou fil XSHUT (D7)" :
          Present(0x55) ? "absent, mais la carte lidar repond (0x55) : fils AP CLK (D9) ou XSHUT (D7)" :
                          "carte lidar absente : 3V3, GND, SDA, SCL, cavalier J3");
  return ok;
}

static void LidarStatut(const char *etape, int ret)
{
  vl53l9_status_t st = {0};
  Journal("    ECHEC lidar : %s (code %d)\r\n", etape, ret);
  if (vl53l9_get_status(&device[0], &st) == VL53L9_ERROR_NONE)
  {
    Journal("    etat %u, commande 0x%02X, firmware 0x%04X%s%s\r\n", st.fsm, st.command, st.firmware,
            st.error.pll_lock ? ", horloge non verrouillee (fil AP CLK sur D9 ?)" : "",
            st.error.internal_fw ? ", erreur interne" : "");
  }
}

static bool LidarFlux(const char *nom, const char *format, uint32_t w, uint32_t h)
{
  property_t f  = { "format", { .val.v_string = (char *)format, .tid = VTID_STRING } };
  property_t pw = { "width",  { .val.v_uint32 = w, .tid = VTID_UINT32 } };
  property_t ph = { "height", { .val.v_uint32 = h, .tid = VTID_UINT32 } };
  properties_t *p = properties_new(3);
  if (p == NULL) { return false; }
  properties_add(p, &f);
  properties_add(p, &pw);
  properties_add(p, &ph);
  capabilities_t *c = capabilities_new_simple(&p);
  int ret = transform_set_stream_capabilities(s_tr, nom, c);
  properties_free(p, NULL);
  capabilities_free(c, NULL);
  if (ret != 0) { Journal("    ECHEC etalonnage ST : flux %s (code %d)\r\n", nom, ret); }
  return ret == 0;
}

/* Etalonnage ST, prepare une seule fois */
static bool LidarEtalonnage(void)
{
  if (s_tr != NULL) { return true; }
  s_tr = vl53l9_transform_create();
  if (s_tr == NULL) { Journal("    ECHEC etalonnage ST : memoire\r\n"); return false; }
  int ret = transform_initialize(s_tr);
  if (ret != 0) { Journal("    ECHEC etalonnage ST : initialisation (code %d)\r\n", ret); return false; }
  if (!LidarFlux("raw", "3DMD", LIDAR_BRUT, 1) || !LidarFlux("depth", "ZF32", LIDAR_W, LIDAR_H)) { return false; }
  ret = transform_set_control(s_tr, "calib-buffer", (value_t){ .val.v_ptr = s_calib, .tid = VTID_POINTER });
  if (ret == 0) { ret = transform_prepare(s_tr); }
  if (ret != 0) { Journal("    ECHEC etalonnage ST : preparation (code %d)\r\n", ret); }
  return ret == 0;
}

bool Lidar_Demarrer(I2C_HandleTypeDef *bus)
{
  vl53l9_device_t *d = &device[0];
  vl53l9_profile_t *p = &g_ranging_profiles[VL53L9_USECASE_AR_PRECISION];
  uint32_t id = 0, t0;
  int ret;

  Lidar_Bus(bus);
  platform_power_reset(0);
  ret = vl53l9_get_device_id(d, &id);
  if (ret != 0) { LidarStatut("pas de reponse a 0x29", ret); return false; }
  Journal("    Identifiant : 0x%08lX\r\n", (unsigned long)id);

  t0 = HAL_GetTick();
  ret = vl53l9_init(d);
  if (ret != 0) { LidarStatut("chargement du firmware", ret); return false; }
  Journal("    Firmware charge et demarre en %lu ms\r\n", (unsigned long)(HAL_GetTick() - t0));

  ret = vl53l9_get_calib_data(d, s_calib);
  if (ret != 0) { LidarStatut("donnees d'etalonnage", ret); return false; }
  ret = vl53l9_utils_set_profile(d, p);
  if (ret != 0) { LidarStatut("profil de mesure", ret); return false; }
  if (!LidarEtalonnage()) { return false; }
  ret = vl53l9_set_sync_mode(d, VL53L9_SYNC_MANUAL);
  if (ret == 0) { ret = vl53l9_start(d); }
  if (ret != 0) { LidarStatut("demarrage des mesures", ret); return false; }
  Journal("    Mesures demarrees, %u x %u zones\r\n", LIDAR_W, LIDAR_H);
  return true;
}

/* Une trame complete : declenchement, attente, lecture, etalonnage, envoi */
bool Lidar_Trame(uint32_t *t_prec)
{
  vl53l9_device_t *d = &device[0];
  vl53l9_frame_t f = {0};
  uint32_t nack0 = s_nb_nack;
  uint32_t t_decl = HAL_GetTick();
  int ret = vl53l9_trigger_frame(d);
  if (ret != 0) { LidarStatut("declenchement", ret); return false; }

  if (platform_wait_for_event(PLATFORM_GPIO_IT_EVT, 1000) == 0)
  {
    platform_acknowledge_event(PLATFORM_GPIO_IT_EVT);
  }
  else
  {
    uint8_t pret = 0;
    if ((vl53l9_poll_frame(d, &pret) != 0) || (pret == 0)) { LidarStatut("pas de trame en 1 s", 0); return false; }
    Journal("    Trame prete sans signal INTR : verifier le fil D4\r\n");
  }

  uint32_t t1 = HAL_GetTick();
  ret = vl53l9_get_frame(d, s_brut, LIDAR_BRUT);
  if (ret != 0) { LidarStatut("lecture de la trame", ret); return false; }
  uint32_t t2 = HAL_GetTick();
  if (Lidar_ApresLecture != NULL) { (void)Lidar_ApresLecture(); }
  if ((vl53l9_utils_parse_frame(s_brut, LIDAR_BRUT, &f) != 0) || (f.p_metadata == NULL))
  {
    Journal("    ECHEC lidar : trame illisible\r\n");
    return false;
  }
  uint32_t n = f.p_metadata->frame_counter, temp = f.p_metadata->temperature, err = f.p_metadata->error_code;

  stream_buffer_t sb[2] = {
    { .name = "raw",   .buffer = { .memories = &s_mems_in,  .nb = 1 } },
    { .name = "depth", .buffer = { .memories = &s_mems_out, .nb = 1 } } };
  stream_buffers_t sbs = { .items = sb, .size = 2, .capacity = 2, .item_size = sizeof(stream_buffer_t) };
  uint32_t c0 = platform_profiler_get_timestamp();
  ret = transform_process_stream(s_tr, &sbs);
  uint32_t calcul = platform_profiler_convert_to_us(platform_profiler_get_timestamp() - c0);
  if (ret != 0) { Journal("    ECHEC etalonnage ST : calcul (code %d)\r\n", ret); return false; }

  uint32_t nv = 0, dmin = 0xFFFFFFFFu, dmax = 0;
  for (uint32_t i = 0; i < LIDAR_ZONES; i++)
  {
    if (!(s_mm[i] > 0.0f) || (s_mm[i] >= 12000.0f)) { s_mm[i] = 0.0f; continue; }   /* 12000 = zone invalide pour la bibliotheque ST */
    uint32_t v = (uint32_t)(s_mm[i] + 0.5f);
    if (v < dmin) { dmin = v; }
    if (v > dmax) { dmax = v; }
    nv++;
  }
  if (nv == 0) { dmin = 0; }
  uint32_t centre = (uint32_t)(s_mm[(LIDAR_H / 2) * LIDAR_W + LIDAR_W / 2] + 0.5f);
  uint32_t periode = (*t_prec != 0) ? (t2 - *t_prec) : 0;
  *t_prec = t2;
  if (Lidar_ApresLecture != NULL)
  {
    Journal("E;%lu;%lu;%lu\r\n", (unsigned long)n, (unsigned long)t_decl, (unsigned long)t1);
  }
  Journal("L;%lu;%lu;%lu;%lu;%lu;%lu;%lu;%lu;%lu;%lu;%lu;%lu\r\n", (unsigned long)t2, (unsigned long)n,
          (unsigned long)temp, (unsigned long)err, (unsigned long)centre, (unsigned long)nv, (unsigned long)dmin,
          (unsigned long)dmax, (unsigned long)(t2 - t1), (unsigned long)periode, (unsigned long)calcul,
          (unsigned long)(s_nb_nack - nack0));

  Journal("C;%lu;%u;%u", (unsigned long)n, LIDAR_W, LIDAR_H);
  for (uint32_t i = 0; i < LIDAR_ZONES; i++) { Journal(";%lu", (unsigned long)(s_mm[i] + 0.5f)); }
  Journal("\r\n");
  return true;
}
