/*
 * bus_i2c1.c
 * Voir bus_i2c1.h. PH9/PC1 en AF4 (I2C1), drain ouvert, sans pull-up interne :
 * le kit a déjà des pull-ups de 1,5 kΩ sur ce bus.
 */
#include "bus_i2c1.h"
#include "logging.h"

static I2C_HandleTypeDef s_i2c;
static uint32_t s_freq = 0U;

/* TIMINGR pour f_scl à partir de l'horloge noyau f_hz (RM0486, tableau des timings I2C).
 * Mode standard (100 kHz) : tLOW >= 4,7 µs, tHIGH >= 4 µs, tSU;DAT >= 250 ns.
 * Mode rapide (400 kHz)   : tLOW >= 1,3 µs, tHIGH >= 0,6 µs, tSU;DAT >= 100 ns.
 * On vise des valeurs avec marge, qui donnent environ 90 % de la fréquence demandée. */
static uint32_t calcul_timing(uint32_t f_hz, uint32_t f_scl)
{
  uint32_t tlow_ps, thigh_ps, tsu_ps, thd_ps;
  if (f_scl > 100000U) { tlow_ps = 1400000U; thigh_ps = 1000000U; tsu_ps = 250000U;  thd_ps = 0U; }
  else                 { tlow_ps = 5000000U; thigh_ps = 4000000U; tsu_ps = 1250000U; thd_ps = 500000U; }

  for (uint32_t presc = 0U; presc < 16U; presc++)
  {
    uint32_t tick_ps = (uint32_t)(((uint64_t)(presc + 1U) * 1000000000000ULL) / f_hz);
    if (tick_ps == 0U) { continue; }
    uint32_t scll   = (tlow_ps  + tick_ps - 1U) / tick_ps;
    uint32_t sclh   = (thigh_ps + tick_ps - 1U) / tick_ps;
    uint32_t scldel = (tsu_ps   + tick_ps - 1U) / tick_ps;
    uint32_t sdadel = (thd_ps   + tick_ps - 1U) / tick_ps;
    if (scldel > 16U) { scldel = 16U; }
    if (sdadel > 15U) { sdadel = 15U; }
    if (scll == 0U)   { scll = 1U; }
    if (sclh == 0U)   { sclh = 1U; }
    if (scldel == 0U) { scldel = 1U; }
    if ((scll <= 256U) && (sclh <= 256U))
    {
      return (presc << 28) | ((scldel - 1U) << 20) | (sdadel << 16) | ((sclh - 1U) << 8) | (scll - 1U);
    }
  }
  return 0U;
}

I2C_HandleTypeDef *BusI2C1_Ouvrir(uint32_t frequence_hz)
{
  if ((s_freq == frequence_hz) && (s_i2c.State != HAL_I2C_STATE_RESET))
  {
    return &s_i2c;
  }
  if (s_i2c.State != HAL_I2C_STATE_RESET)
  {
    (void)HAL_I2C_DeInit(&s_i2c);
  }

  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_I2C1_CLK_ENABLE();
  __HAL_RCC_I2C1_FORCE_RESET();
  __HAL_RCC_I2C1_RELEASE_RESET();

  g.Mode = GPIO_MODE_AF_OD;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_MEDIUM;
  g.Alternate = GPIO_AF4_I2C1;
  g.Pin = GPIO_PIN_9;
  HAL_GPIO_Init(GPIOH, &g);             /* PH9 = SCL = D15 */
  g.Pin = GPIO_PIN_1;
  HAL_GPIO_Init(GPIOC, &g);             /* PC1 = SDA = D14 */

  uint32_t f = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_I2C1);
  uint32_t t = calcul_timing(f, frequence_hz);
  LogInfo("I2C1: %lu Hz demandes, horloge %lu Hz, TIMINGR 0x%08lX\n",
          (unsigned long)frequence_hz, (unsigned long)f, (unsigned long)t);
  if (t == 0U) { return NULL; }

  s_i2c.Instance = I2C1;
  s_i2c.Init.Timing = t;
  s_i2c.Init.OwnAddress1 = 0U;
  s_i2c.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  s_i2c.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  s_i2c.Init.OwnAddress2 = 0U;
  s_i2c.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  s_i2c.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  s_i2c.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&s_i2c) != HAL_OK) { return NULL; }
  (void)HAL_I2CEx_ConfigAnalogFilter(&s_i2c, I2C_ANALOGFILTER_ENABLE);
  (void)HAL_I2CEx_ConfigDigitalFilter(&s_i2c, 4U);   /* parasites de l'horloge AP_CLK voisine */
  s_freq = frequence_hz;
  return &s_i2c;
}

void BusI2C1_Fermer(void)
{
  if (s_i2c.State != HAL_I2C_STATE_RESET)
  {
    (void)HAL_I2C_DeInit(&s_i2c);
  }
  s_freq = 0U;
}

void BusI2C1_CouperTofCamera(void)
{
  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOQ_CLK_ENABLE();
  HAL_GPIO_WritePin(GPIOQ, GPIO_PIN_5, GPIO_PIN_RESET);
  g.Pin = GPIO_PIN_5;
  g.Mode = GPIO_MODE_OUTPUT_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOQ, &g);
  HAL_Delay(5);
}

/* Horloge AP_CLK du lidar, 12 MHz exacts.
 * Les timers du N6 sont cadencés à 200 MHz (HSI 64 MHz x 25 / 4 / 2) : 200/12 ne tombe
 * pas juste, et les sorties MCO n'existent que sur PA8 (écran) et PC9. On sort donc
 * MCO2 = HSE 48 MHz / 4 = 12 MHz sur PC9 (connecteur STMod+, broche « ADC »).
 * D9 (PE14), utilisé avant, est remis en entrée pour ne rien piloter. */
#define HORLOGE_HSE_HZ  48000000U
uint32_t HorlogeLidar_Demarrer(void)
{
  static uint32_t s_f = 0U;
  if (s_f != 0U) { return s_f; }

  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOE_CLK_ENABLE();
  g.Pin = GPIO_PIN_14;                 /* D9 : plus d'horloge ici */
  g.Mode = GPIO_MODE_INPUT;
  g.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOE, &g);

  /* HSE : quartz, sinon oscillateur externe (bypass) */
  RCC_OscInitTypeDef o = {0};
  o.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  o.PLL1.PLLState = RCC_PLL_NONE;
  o.PLL2.PLLState = RCC_PLL_NONE;
  o.PLL3.PLLState = RCC_PLL_NONE;
  o.PLL4.PLLState = RCC_PLL_NONE;
  const char *mode = "quartz";
  o.HSEState = RCC_HSE_ON;
  if (HAL_RCC_OscConfig(&o) != HAL_OK)
  {
    mode = "bypass";
    o.HSEState = RCC_HSE_OFF;
    (void)HAL_RCC_OscConfig(&o);
    o.HSEState = RCC_HSE_BYPASS;
    if (HAL_RCC_OscConfig(&o) != HAL_OK)
    {
      LogInfo("Horloge: HSE ne demarre pas (ni quartz ni bypass) : pas d'horloge AP_CLK\n");
      return 0U;
    }
  }

  /* PC9 est dans un domaine d'alimentation VDDIO separe : sans le bit
     "supply valid", la broche reste isolee (sortie muette, IDR a 0). */
  HAL_PWREx_EnableVddIO2();
  HAL_PWREx_EnableVddIO3();
  HAL_PWREx_EnableVddIO4();
  HAL_PWREx_EnableVddIO5();

  HAL_RCC_MCOConfig(RCC_MCO2, RCC_MCO2SOURCE_HSE, RCC_MCODIV_4);
  s_f = HORLOGE_HSE_HZ / 4U;

  LogInfo("Horloge: HSE pret %lu | CCIPR5 0x%08lX | MISCENR 0x%08lX | PC MODER9 %lu AFR9 %lu | PWR SVMCR3 0x%08lX\n",
          (unsigned long)((RCC->SR & RCC_SR_HSERDY) != 0U), (unsigned long)RCC->CCIPR5,
          (unsigned long)RCC->MISCENR, (unsigned long)((GPIOC->MODER >> 18) & 3U),
          (unsigned long)((GPIOC->AFR[1] >> 4) & 0xFU), (unsigned long)PWR->SVMCR3);

  /* Contrôle : la broche doit basculer (état d'entrée lisible en mode AF) */
  uint32_t hauts = 0U, bas = 0U;
  for (uint32_t i = 0U; i < 2000U; i++)
  {
    if ((GPIOC->IDR & GPIO_PIN_9) != 0U) { hauts++; } else { bas++; }
  }
  LogInfo("Horloge: AP_CLK = MCO2 sur PC9 (STMod+), HSE %s / 4 = %lu Hz | broche haute %lu, basse %lu -> %s\n",
          mode, (unsigned long)s_f, (unsigned long)hauts, (unsigned long)bas,
          ((hauts > 0U) && (bas > 0U)) ? "bascule OK" : "NE BASCULE PAS");
  return s_f;
}
