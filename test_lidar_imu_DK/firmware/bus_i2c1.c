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

/* Horloge AP_CLK du lidar : TIM1_CH4 en PWM sur PE14 = D9 de l'Arduino.
 * Les timers du N6 sont cadencés à 200 MHz (HSI 64 MHz x 25 / 4 / 2) :
 * 200 MHz / 16 = 12,5 MHz exacts (rapport cyclique 50 %), identique à l'exemple ST. */
#define HORLOGE_CIBLE_HZ  12500000U
uint32_t HorlogeLidar_Demarrer(void)
{
  static TIM_HandleTypeDef s_tim;
  static uint32_t s_f = 0U;
  if (s_f != 0U) { return s_f; }

  uint32_t timg = HAL_RCCEx_GetTIMGFreq();
  uint32_t n = (timg + (HORLOGE_CIBLE_HZ / 2U)) / HORLOGE_CIBLE_HZ;
  if (n < 2U) { n = 2U; }

  GPIO_InitTypeDef g = {0};
  __HAL_RCC_GPIOE_CLK_ENABLE();
  g.Pin = GPIO_PIN_14;
  g.Mode = GPIO_MODE_AF_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  g.Alternate = GPIO_AF1_TIM1;
  HAL_GPIO_Init(GPIOE, &g);

  __HAL_RCC_TIM1_CLK_ENABLE();
  s_tim.Instance = TIM1;
  s_tim.Init.Prescaler = 0U;
  s_tim.Init.CounterMode = TIM_COUNTERMODE_UP;
  s_tim.Init.Period = n - 1U;
  s_tim.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  s_tim.Init.RepetitionCounter = 0U;
  s_tim.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_PWM_Init(&s_tim) != HAL_OK) { LogInfo("Horloge: echec init TIM1\n"); return 0U; }

  TIM_OC_InitTypeDef oc = {0};
  oc.OCMode = TIM_OCMODE_PWM1;
  oc.Pulse = n / 2U;
  oc.OCPolarity = TIM_OCPOLARITY_HIGH;
  oc.OCNPolarity = TIM_OCNPOLARITY_HIGH;
  oc.OCFastMode = TIM_OCFAST_DISABLE;
  oc.OCIdleState = TIM_OCIDLESTATE_RESET;
  oc.OCNIdleState = TIM_OCNIDLESTATE_RESET;
  if ((HAL_TIM_PWM_ConfigChannel(&s_tim, &oc, TIM_CHANNEL_4) != HAL_OK) ||
      (HAL_TIM_PWM_Start(&s_tim, TIM_CHANNEL_4) != HAL_OK))
  {
    LogInfo("Horloge: echec demarrage TIM1_CH4\n");
    return 0U;
  }
  s_f = timg / n;

  /* Contrôle : la broche doit basculer (état d'entrée lisible en mode AF) */
  uint32_t hauts = 0U, bas = 0U;
  for (uint32_t i = 0U; i < 2000U; i++)
  {
    if ((GPIOE->IDR & GPIO_PIN_14) != 0U) { hauts++; } else { bas++; }
  }
  LogInfo("Horloge: AP_CLK sur D9 (PE14, TIM1_CH4) : timg %lu Hz / %lu = %lu Hz | broche haute %lu, basse %lu -> %s\n",
          (unsigned long)timg, (unsigned long)n, (unsigned long)s_f, (unsigned long)hauts, (unsigned long)bas,
          ((hauts > 0U) && (bas > 0U)) ? "bascule OK" : "NE BASCULE PAS");
  if ((s_f < 6000000U) || (s_f > 27000000U))
  {
    LogInfo("Horloge: ATTENTION %lu Hz hors plage 6-27 MHz du VL53L9CX\n", (unsigned long)s_f);
  }
  return s_f;
}
