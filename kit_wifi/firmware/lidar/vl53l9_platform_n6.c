/*
 * vl53l9_platform_n6.c
 * Couche plateforme du driver VL53L9CX (X-CUBE-53L9A1) pour le STM32N6570-DK,
 * le lidar étant relié par I2C sur D14/D15 (I2C1) en fils.
 *
 * Remplace, dans le paquet ST écrit pour la NUCLEO-H563ZI et l'I3C :
 *   Utilities/vl53l9-common/vl53l9/vl53l9_platform.c   (accès registres)
 *   Utilities/vl53l9-common/platform/platform_utils.c  (alimentation, événements)
 * Les signatures sont celles de vl53l9_platform.h et vl53l9_interface.h, inchangées.
 *
 * Différences avec la version ST :
 *   - accès en I2C (HAL_I2C_Mem_Read/Write, adresse de registre sur 16 bits)
 *     au lieu de l'I3C : plus lent, mais même driver et même firmware capteur ;
 *   - vl53l9_read_async() est bloquante et lève tout de suite l'événement
 *     PLATFORM_I3C_DMA_RX_EVT, pour que le code ST qui l'attend marche tel quel ;
 *   - PLATFORM_GPIO_IT_EVT (trame prête) est obtenu en lisant la broche INTR
 *     (active à 0), sans interruption : pas de conflit avec les EXTI du projet Wi-Fi.
 *
 * Passage en I3C plus tard : seul ce fichier change (voir le guide).
 */
#include "main.h"
#include "vl53l9.h"
#include "vl53l9_platform.h"
#include "vl53l9_interface.h"
#include "vl53l9_device.h"
#include <string.h>
#include "logging.h"
#include "bus_i3c1.h"
#include "FreeRTOS.h"
#include "task.h"

/* Attente qui laisse tourner les autres tâches (caméra, écran) une fois FreeRTOS lancé :
 * HAL_Delay boucle sur TIM6 et, à 30 trames/s, la tâche lidar (priorité 18) affamait
 * la caméra (14) et l'écran (12). */
static void attente_ms(uint32_t ms)
{
  if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
  {
    /* +1 tick : vTaskDelay(n) peut durer à peine n-1 ticks ; le driver ST compte ses
     * délais d'attente en nombre d'appels, une attente trop courte le fait échouer (-5). */
    vTaskDelay(pdMS_TO_TICKS(ms) + 1U);
  }
  else
  {
    HAL_Delay(ms);
  }
}

/* Le capteur peut refuser (NACK) un accès pendant qu'il démarre : on réessaie
 * jusqu'à NB_ESSAIS fois, 1 ms d'écart, et on journalise ce qui échoue. */
#define NB_ESSAIS  (20U)
static uint32_t s_nb_nack = 0U;

static HAL_StatusTypeDef i2c_xfer(void *const p_dev, int lecture, uint16_t reg, uint8_t *d, uint16_t n)
{
  HAL_StatusTypeDef st = HAL_ERROR;
#ifdef HAL_I3C_MODULE_ENABLED
  if ((((vl53l9_device_t *)p_dev)->bus_type & PLATFORM_BUS_I3C) != 0U)
  {
    /* I3C : adresse dynamique 7 bits dans .address (voir Lidar_Test) */
    uint8_t a7 = ((vl53l9_device_t *)p_dev)->address;
    /* Comme en I2C, le capteur peut refuser (NACK) un accès pendant qu'il traite
     * une commande (démarrage des mesures...) : on réessaie, 1 ms d'écart. */
    int r = 0;
    for (uint32_t i = 0U; i < NB_ESSAIS; i++)
    {
      r = lecture ? BusI3C1_Lire(a7, reg, d, n) : BusI3C1_Ecrire(a7, reg, d, n);
      if (r == 0) { return HAL_OK; }
      if (s_nb_nack++ == 0U)
      {
        LogInfo("Lidar: premier echec I3C (%s reg 0x%04X, %u octets, code %d, erreur 0x%08lX), on reessaie\n",
                lecture ? "lecture" : "ecriture", reg, n, r, (unsigned long)BusI3C1_Erreur());
      }
      attente_ms(1U);
    }
    LogInfo("Lidar: ECHEC I3C %s reg 0x%04X, %u octets, code %d, erreur 0x%08lX\n",
            lecture ? "lecture" : "ecriture", reg, n, r, (unsigned long)BusI3C1_Erreur());
    return HAL_ERROR;
  }
#endif
  I2C_HandleTypeDef *h = (I2C_HandleTypeDef *)((vl53l9_device_t *)p_dev)->bus;
  uint16_t a = (uint16_t)((vl53l9_device_t *)p_dev)->address;   /* adresse 8 bits (0x52) */
  uint32_t t = 20U + (n / 10U);   /* ~25 µs/octet à 400 kHz, x4, minimum 20 ms */
  for (uint32_t i = 0U; i < NB_ESSAIS; i++)
  {
    st = lecture ? HAL_I2C_Mem_Read(h, a, reg, I2C_MEMADD_SIZE_16BIT, d, n, t)
                 : HAL_I2C_Mem_Write(h, a, reg, I2C_MEMADD_SIZE_16BIT, d, n, t);
    if (st == HAL_OK) { return HAL_OK; }
    if ((HAL_I2C_GetError(h) & (HAL_I2C_ERROR_AF | HAL_I2C_ERROR_BERR | HAL_I2C_ERROR_ARLO)) == 0U) { break; }   /* NACK ou parasite : on réessaie */
    if (s_nb_nack++ == 0U)
    {
      LogInfo("Lidar: premier echec I2C (%s reg 0x%04X, %u octets, erreur HAL 0x%08lX), on reessaie\n", lecture ? "lecture" : "ecriture", reg, n, (unsigned long)HAL_I2C_GetError(h));
    }
    attente_ms(1U);
  }
  LogInfo("Lidar: ECHEC I2C %s reg 0x%04X, %u octets, erreur HAL 0x%08lX, etat %d\n",
          lecture ? "lecture" : "ecriture", reg, n, (unsigned long)HAL_I2C_GetError(h), (int)st);
  return st;
}

#define I2C_CHUNK_ECRITURE  (256U)   /* octets de données par transaction d'écriture */

platform_gpio_t g_debug_gpio_1 = { 0U, NULL };
platform_gpio_t g_debug_gpio_2 = { 0U, NULL };

static volatile platform_event_t s_evt = PLATFORM_NONE_EVT;

/* ---------------- accès registres (vl53l9_platform.h) ---------------- */

int vl53l9_read(void *const p_dev, uint16_t address, uint8_t *p_values, uint32_t size)
{
  if ((p_dev == NULL) || (p_values == NULL) || (size == 0U) || (size > 0xFFFFU)) { return VL53L9_ERROR_PLATFORM; }
  if (i2c_xfer(p_dev, 1, address, p_values, (uint16_t)size) != HAL_OK)
  {
    return VL53L9_ERROR_PLATFORM;
  }
  return VL53L9_ERROR_NONE;
}

int vl53l9_read_async(void *const p_dev, uint16_t address, volatile uint8_t *p_values, uint32_t size)
{
  int ret = vl53l9_read(p_dev, address, (uint8_t *)p_values, size);
  if (ret == VL53L9_ERROR_NONE)
  {
    s_evt |= PLATFORM_I3C_DMA_RX_EVT;
  }
  return ret;
}

int vl53l9_read8(void *const p_dev, uint16_t address, uint8_t *p_value)
{
  return vl53l9_read(p_dev, address, p_value, 1U);
}

int vl53l9_read16(void *const p_dev, uint16_t address, uint16_t *p_value)
{
  uint8_t d[2];
  int ret = vl53l9_read(p_dev, address, d, 2U);
  *p_value = (uint16_t)(d[0] | (d[1] << 8));
  return ret;
}

int vl53l9_read32(void *const p_dev, uint16_t address, uint32_t *p_value)
{
  uint8_t d[4];
  int ret = vl53l9_read(p_dev, address, d, 4U);
  *p_value = (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)d[2] << 16) | ((uint32_t)d[3] << 24);
  return ret;
}

int vl53l9_write(void *const p_dev, uint16_t address, uint8_t *p_values, uint32_t size)
{
  uint32_t offset = 0U;
  if ((p_dev == NULL) || (p_values == NULL) || (size == 0U)) { return VL53L9_ERROR_PLATFORM; }
  while (offset < size)
  {
    uint32_t n = size - offset;
    if (n > I2C_CHUNK_ECRITURE) { n = I2C_CHUNK_ECRITURE; }
    if (((uint32_t)address + offset) > 0xFFFFU) { return VL53L9_ERROR_PLATFORM; }
    if (i2c_xfer(p_dev, 0, (uint16_t)(address + offset), &p_values[offset], (uint16_t)n) != HAL_OK)
    {
      return VL53L9_ERROR_PLATFORM;
    }
    offset += n;
  }
  return VL53L9_ERROR_NONE;
}

int vl53l9_write8(void *const p_dev, uint16_t address, uint8_t value)
{
  return vl53l9_write(p_dev, address, &value, 1U);
}

int vl53l9_write16(void *const p_dev, uint16_t address, uint16_t value)
{
  uint8_t d[2] = { (uint8_t)value, (uint8_t)(value >> 8) };
  return vl53l9_write(p_dev, address, d, 2U);
}

int vl53l9_write32(void *const p_dev, uint16_t address, uint32_t value)
{
  uint8_t d[4] = { (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24) };
  return vl53l9_write(p_dev, address, d, 4U);
}

int vl53l9_wait_ms(void *const p_dev, uint32_t delay_ms)
{
  (void)p_dev;
  attente_ms(delay_ms);
  return VL53L9_ERROR_NONE;
}

int vl53l9_get_config_vddio(void *const p_dev, vl53l9_vddio_t *voltage)
{
  *voltage = ((vl53l9_device_t *)p_dev)->vddio;
  return VL53L9_ERROR_NONE;
}

int vl53l9_get_config_vdda(void *const p_dev, vl53l9_vdda_t *voltage)
{
  *voltage = ((vl53l9_device_t *)p_dev)->vdda;
  return VL53L9_ERROR_NONE;
}

int vl53l9_get_config_ext_clock(void *const p_dev, uint32_t *ext_clock)
{
  *ext_clock = ((vl53l9_device_t *)p_dev)->ext_clock;
  return VL53L9_ERROR_NONE;
}

/* ---------------- plateforme (vl53l9_interface.h) ---------------- */

int platform_get_version(platform_version_t *version)
{
  version->interface = (_version_t){ INTERFACE_MAJOR, INTERFACE_MINOR, INTERFACE_PATCH };
  version->firmware = (_version_t){ 1U, 0U, 0U };
  version->driver = (_version_t){ VL53L9_CORE_MAJOR, VL53L9_CORE_MINOR, VL53L9_CORE_PATCH };
  strncpy(version->board_name, "stm32n6570-dk", BOARD_NAME_STR_SIZE);
  return 0;
}

int platform_power_reset(uint8_t id)
{
  HAL_GPIO_WritePin((GPIO_TypeDef *)device[id].xshut.port, device[id].xshut.pin, GPIO_PIN_RESET);
  attente_ms(50);
  HAL_GPIO_WritePin((GPIO_TypeDef *)device[id].xshut.port, device[id].xshut.pin, GPIO_PIN_SET);
  attente_ms(50);
  return 0;
}

int platform_power_enable(uint8_t id)
{
  HAL_GPIO_WritePin((GPIO_TypeDef *)device[id].xshut.port, device[id].xshut.pin, GPIO_PIN_SET);
  attente_ms(50);
  return 0;
}

int platform_power_disable(uint8_t id)
{
  HAL_GPIO_WritePin((GPIO_TypeDef *)device[id].xshut.port, device[id].xshut.pin, GPIO_PIN_RESET);
  attente_ms(50);
  return 0;
}

int platform_set_device_address(uint8_t id, uint8_t address)
{
  device[id].address = address;
  return 0;
}

int platform_assign_dynamic_address(void)            { return -1; }  /* I3C seulement */
int platform_assign_dynamic_address_multisensor(void) { return -1; }  /* I3C seulement */

int platform_profiler_enable(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  return 0;
}

int platform_profiler_disable(void) { return 0; }

uint32_t platform_profiler_get_timestamp(void) { return DWT->CYCCNT; }

uint32_t platform_profiler_convert_to_us(uint32_t timestamp)
{
  return timestamp / (SystemCoreClock / 1000000U);
}

int platform_start_csi_pipe(uint8_t *buff_csi) { (void)buff_csi; return -1; }
int platform_stop_csi_pipe(void)               { return -1; }

static int intr_actif(void)
{
  /* INTR du VL53L9CX : sortie active à 0 quand une trame est prête */
  for (uint8_t i = 0U; i < NB_DEVICES; i++)
  {
    if ((device[i].intr.port != NULL) &&
        (HAL_GPIO_ReadPin((GPIO_TypeDef *)device[i].intr.port, device[i].intr.pin) == GPIO_PIN_RESET))
    {
      return 1;
    }
  }
  return 0;
}

int platform_enable_event(platform_event_t event)
{
  if (event == PLATFORM_GPIO_IT_EVT) { s_evt &= ~PLATFORM_GPIO_IT_EVT; return 0; }
  return -1;
}

int platform_disable_event(platform_event_t event)
{
  s_evt &= ~event;
  return (event == PLATFORM_GPIO_IT_EVT) ? 0 : -1;
}

int platform_wait_for_event(platform_event_t event, uint32_t timeout_ms)
{
  uint32_t t0 = HAL_GetTick();
  for (;;)
  {
    if (((event & PLATFORM_GPIO_IT_EVT) != 0) && intr_actif()) { s_evt |= PLATFORM_GPIO_IT_EVT; }
    if ((s_evt & event) != 0) { return 0; }
    if ((HAL_GetTick() - t0) >= timeout_ms) { return -1; }
    attente_ms(1);
  }
}

int platform_acknowledge_event(platform_event_t event)
{
  s_evt &= ~event;
  return 0;
}

int platform_get_event_status(platform_event_t event, bool *active)
{
  if (((event & PLATFORM_GPIO_IT_EVT) != 0) && intr_actif()) { s_evt |= PLATFORM_GPIO_IT_EVT; }
  *active = ((s_evt & event) != 0);
  return 0;
}

int platform_ctrl_gpio(platform_gpio_t gpio, platform_gpio_state_t state)
{
  if (gpio.port == NULL) { return -1; }
  switch (state)
  {
    case PLATFORM_GPIO_STATE_RESET:  HAL_GPIO_WritePin((GPIO_TypeDef *)gpio.port, gpio.pin, GPIO_PIN_RESET); break;
    case PLATFORM_GPIO_STATE_SET:    HAL_GPIO_WritePin((GPIO_TypeDef *)gpio.port, gpio.pin, GPIO_PIN_SET); break;
    case PLATFORM_GPIO_STATE_TOGGLE: HAL_GPIO_TogglePin((GPIO_TypeDef *)gpio.port, gpio.pin); break;
    default: return -1;
  }
  return 0;
}
