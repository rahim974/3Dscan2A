/* ==========================================================================
 * TEST IMU ET LIDAR PAR FILS sur STM32N6570-DK, meme bus I2C1 (D14/D15)
 *
 * Quatre programmes avec le meme code (voir compiler.sh) :
 *   imu        TEST_IMU=1 TEST_LIDAR=0
 *   lidar      TEST_IMU=0 TEST_LIDAR=1
 *   lidar_imu  TEST_IMU=1 TEST_LIDAR=1
 *   scan       TEST_IMU=1 TEST_LIDAR=1 TEST_SCAN=1 : IMU a 120 Hz par sa FIFO, pour un tour de piece
 *
 * Sortie : port serie du ST-LINK, 921600 8N1. USER1 : recommencer.
 * Format des lignes I, L et C : imu.h et lidar.h.
 * ========================================================================== */
#include "main.h"
#include "bus_i2c1.h"
#include "logging.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

#ifndef TEST_IMU
#define TEST_IMU 1
#endif
#ifndef TEST_LIDAR
#define TEST_LIDAR 1
#endif
#ifndef TEST_SCAN
#define TEST_SCAN 0
#endif
#if !TEST_IMU && !TEST_LIDAR
#error "Choisir au moins un capteur"
#endif

#if TEST_IMU
#include "imu.h"
#endif
#if TEST_LIDAR
#include "lidar.h"
#endif

#define BUS_LENT       100000u
#define BUS_RAPIDE     400000u
#define TRAMES_ESSAI   10u      /* images par vitesse de bus */
#define IMU_PERIODE_MS 40u      /* IMU seule : 25 mesures par seconde */

void SystemClock_Config(void);

void Journal(const char *fmt, ...)
{
  static char buf[400];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (n <= 0) { return; }
  if (n > (int)sizeof buf - 1) { n = (int)sizeof buf - 1; }
  (void)HAL_UART_Transmit(&hcom_uart[COM1], (uint8_t *)buf, (uint16_t)n, 200);
}

static bool Bouton(void)
{
  static int32_t avant = 0;
  int32_t etat = BSP_PB_GetState(BUTTON_USER1);
  bool appui = (etat != 0) && (avant == 0);
  avant = etat;
  return appui;
}

static void __attribute__((unused)) Scan(I2C_HandleTypeDef *bus, const char *titre)
{
  Journal("    %s :", titre);
  for (uint8_t a = 0x08; a < 0x78; a++)
  {
    if (HAL_I2C_IsDeviceReady(bus, (uint16_t)(a << 1), 2, 10) == HAL_OK) { Journal(" 0x%02X", a); }
  }
  Journal("\r\n");
}

static void AttendreBouton(void)
{
  Journal("Couper l'alimentation avant de toucher aux fils. USER1 : recommencer.\r\n");
  while (!Bouton()) { BSP_LED_Toggle(LED_RED); HAL_Delay(100); }
}

#if TEST_SCAN
static void Scanner(void)       /* lidar et IMU en continu, jusqu'a l'appui sur USER1 */
{
  uint32_t t_prec = 0;
  Lidar_Preparer();
  I2C_HandleTypeDef *bus = BusI2C1_Ouvrir(BUS_RAPIDE);
  if (bus == NULL) { Journal("ECHEC : bus I2C1\r\n"); AttendreBouton(); return; }
  bool ok = Lidar_Detecter(bus) && Imu_Verifier(bus) && Lidar_Demarrer(bus);
  if (ok && !Imu_FifoDemarrer(bus)) { Journal("ECHEC : FIFO de l'IMU\r\n"); ok = false; }
  Journal("\r\n=== BILAN : %s ===\r\n", ok ? "PRET A SCANNER" : "ECHEC");
  if (!ok) { AttendreBouton(); return; }
  Lidar_ApresLecture = Imu_FifoVider;
  while (!Bouton())
  {
    (void)Imu_FifoVider();
    if (!Lidar_Trame(&t_prec)) { AttendreBouton(); return; }
    BSP_LED_Toggle(LED_GREEN);
  }
}
#elif TEST_LIDAR
/* Une image du lidar, precedee d'une mesure de l'IMU si elle est presente */
static bool Mesurer(I2C_HandleTypeDef *bus, bool imu, uint32_t *t_prec)
{
#if TEST_IMU
  if (imu) { (void)Imu_Ligne(bus); }
#else
  (void)bus; (void)imu;
#endif
  return Lidar_Trame(t_prec);
}

/* TRAMES_ESSAI images a la vitesse demandee. Vrai si aucune erreur I2C. */
static bool EssaiVitesse(uint32_t hz, bool imu)
{
  uint32_t t_prec = 0, nack0 = s_nb_nack, t0 = HAL_GetTick(), n;
  I2C_HandleTypeDef *bus = BusI2C1_Ouvrir(hz);
  if (bus == NULL) { return false; }
  Lidar_Bus(bus);
  for (n = 0; n < TRAMES_ESSAI; n++)
  {
    if (!Mesurer(bus, imu, &t_prec)) { break; }
  }
  uint32_t dt = HAL_GetTick() - t0;
  uint32_t ips100 = (dt != 0) ? (n * 100000u / dt) : 0;
  Journal("    Bus demande a %lu kHz : %lu images sur %u en %lu ms (%lu.%02lu image/s, envoi serie compris), %lu erreur(s) I2C\r\n",
          (unsigned long)(hz / 1000), (unsigned long)n, TRAMES_ESSAI, (unsigned long)dt,
          (unsigned long)(ips100 / 100), (unsigned long)(ips100 % 100), (unsigned long)(s_nb_nack - nack0));
  return (n == TRAMES_ESSAI) && (s_nb_nack == nack0);
}

static void TestLidar(void)     /* avec ou sans l'IMU, jusqu'a l'appui sur USER1 */
{
  bool imu = false;
  Lidar_Preparer();
  I2C_HandleTypeDef *bus = BusI2C1_Ouvrir(BUS_LENT);
  if (bus == NULL) { Journal("ECHEC : bus I2C1\r\n"); AttendreBouton(); return; }
  Scan(bus, "Lidar eteint (XSHUT a 0)");
  bool lidar = Lidar_Detecter(bus);
  Scan(bus, "Lidar allume (XSHUT a 1)");
#if TEST_IMU
  imu = Imu_Verifier(bus);
#endif

  if (lidar)
  {
    Journal("\r\n[LIDAR 1] Demarrage\r\n");
    lidar = Lidar_Demarrer(bus);
  }
  if (lidar)
  {
    Journal("\r\n[LIDAR 2] Mesures a deux vitesses de bus\r\n");
    lidar = EssaiVitesse(BUS_LENT, imu);
  }
  if (lidar)
  {
    bool rapide = EssaiVitesse(BUS_RAPIDE, imu);
    if (!rapide)
    {
      bus = BusI2C1_Ouvrir(BUS_LENT);
      lidar = (bus != NULL) && Lidar_Demarrer(bus);   /* repartir d'un etat propre */
    }
    Journal("    Vitesse retenue : %s\r\n", rapide ? "400 kHz" : "100 kHz");
  }
#if TEST_IMU
  Journal("\r\n=== BILAN : IMU %s, LIDAR %s ===\r\n", imu ? "OK" : "ECHEC", lidar ? "OK" : "ECHEC");
#else
  Journal("\r\n=== BILAN : LIDAR %s ===\r\n", lidar ? "OK" : "ECHEC");
#endif

  if (lidar)
  {
    Journal("Mesures en continu. USER1 : recommencer.\r\n");
    uint32_t t_prec = 0;
    while (!Bouton())
    {
      if (!Mesurer(bus, imu, &t_prec)) { AttendreBouton(); return; }
      BSP_LED_Toggle(LED_GREEN);
    }
  }
  else
  {
    AttendreBouton();
  }
}
#else
static void TestImu(void)       /* IMU seule, jusqu'a l'appui sur USER1 */
{
  I2C_HandleTypeDef *bus = BusI2C1_Ouvrir(BUS_RAPIDE);
  if (bus == NULL) { Journal("ECHEC : bus I2C1\r\n"); AttendreBouton(); return; }
  Scan(bus, "Adresses trouvees");
  bool imu = Imu_Verifier(bus);
  Journal("\r\n=== BILAN : IMU %s ===\r\n", imu ? "OK" : "ECHEC");
  if (!imu) { AttendreBouton(); return; }

  Journal("Mesures en continu. USER1 : recommencer.\r\n");
  uint32_t t = HAL_GetTick();
  while (!Bouton())
  {
    if ((HAL_GetTick() - t) < IMU_PERIODE_MS) { continue; }
    t += IMU_PERIODE_MS;
    if (Imu_Ligne(bus)) { BSP_LED_Toggle(LED_GREEN); }
  }
}
#endif

int main(void)
{
  SCB_EnableICache();
  SCB_EnableDCache();
  HAL_Init();
  SystemClock_Config();
  BSP_LED_Init(LED_GREEN);
  BSP_LED_Init(LED_RED);
  BSP_PB_Init(BUTTON_USER1, BUTTON_MODE_GPIO);

  COM_InitTypeDef com = {0};
  com.BaudRate = 921600;
  com.WordLength = COM_WORDLENGTH_8B;
  com.StopBits = COM_STOPBITS_1;
  com.Parity = COM_PARITY_NONE;
  com.HwFlowCtl = COM_HWCONTROL_NONE;
  BSP_COM_Init(COM1, &com);

  while (1)
  {
    BSP_LED_Off(LED_GREEN);
    BSP_LED_Off(LED_RED);
#if TEST_SCAN
    Journal("\r\n=== TEST SCAN LIDAR + IMU 120 Hz, STM32N6570-DK ===\r\n\r\n");
    Scanner();
#elif TEST_LIDAR
    Journal("\r\n=== TEST LIDAR%s PAR FILS, STM32N6570-DK ===\r\n\r\nRecherche sur le bus I2C1\r\n", TEST_IMU ? " + IMU" : "");
    TestLidar();
#else
    Journal("\r\n=== TEST IMU PAR FILS, STM32N6570-DK ===\r\n\r\nRecherche sur le bus I2C1\r\n");
    TestImu();
#endif
  }
}

void SysTick_Handler(void) { HAL_IncTick(); }
void HardFault_Handler(void) { Journal("\r\nHARDFAULT CFSR=0x%08lX\r\n", (unsigned long)SCB->CFSR); while (1) { } }
void Error_Handler(void) { while (1) { } }
#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line) { Journal("ASSERT %s:%lu\r\n", (char *)file, (unsigned long)line); while (1) { } }
#endif

void SystemClock_Config(void)
{
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};

  /** Configure the System Power Supply */
  if (HAL_PWREx_ConfigSupply(PWR_EXTERNAL_SOURCE_SUPPLY ) != HAL_OK)
  {
    Error_Handler();
  }

  /** Enable HSI
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSIDiv = RCC_HSI_DIV1;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL1.PLLState = RCC_PLL_NONE;
  RCC_OscInitStruct.PLL2.PLLState = RCC_PLL_NONE;
  RCC_OscInitStruct.PLL3.PLLState = RCC_PLL_NONE;
  RCC_OscInitStruct.PLL4.PLLState = RCC_PLL_NONE;
  if(HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Get current CPU/System buses clocks configuration and
 if necessary switch to intermediate HSI clock to ensure target clock can be set
  */
  HAL_RCC_GetClockConfig(&RCC_ClkInitStruct);
  if((RCC_ClkInitStruct.CPUCLKSource == RCC_CPUCLKSOURCE_IC1) ||
     (RCC_ClkInitStruct.SYSCLKSource == RCC_SYSCLKSOURCE_IC2_IC6_IC11))
  {
    RCC_ClkInitStruct.ClockType = (RCC_CLOCKTYPE_CPUCLK|RCC_CLOCKTYPE_SYSCLK);
    RCC_ClkInitStruct.CPUCLKSource = RCC_CPUCLKSOURCE_HSI;
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct) != HAL_OK)
    {
      Error_Handler();
    }
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_NONE;
  RCC_OscInitStruct.PLL1.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL1.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL1.PLLM = 4;
  RCC_OscInitStruct.PLL1.PLLN = 75;
  RCC_OscInitStruct.PLL1.PLLFractional = 0;
  RCC_OscInitStruct.PLL1.PLLP1 = 1;
  RCC_OscInitStruct.PLL1.PLLP2 = 1;
  RCC_OscInitStruct.PLL2.PLLState = RCC_PLL_NONE;
  RCC_OscInitStruct.PLL3.PLLState = RCC_PLL_NONE;
  RCC_OscInitStruct.PLL4.PLLState = RCC_PLL_NONE;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_CPUCLK|RCC_CLOCKTYPE_HCLK
                              |RCC_CLOCKTYPE_SYSCLK|RCC_CLOCKTYPE_PCLK1
                              |RCC_CLOCKTYPE_PCLK2|RCC_CLOCKTYPE_PCLK5
                              |RCC_CLOCKTYPE_PCLK4;
  RCC_ClkInitStruct.CPUCLKSource = RCC_CPUCLKSOURCE_IC1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_IC2_IC6_IC11;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_APB2_DIV1;
  RCC_ClkInitStruct.APB4CLKDivider = RCC_APB4_DIV1;
  RCC_ClkInitStruct.APB5CLKDivider = RCC_APB5_DIV1;
  RCC_ClkInitStruct.IC1Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
  RCC_ClkInitStruct.IC1Selection.ClockDivider = 2;
  RCC_ClkInitStruct.IC2Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
  RCC_ClkInitStruct.IC2Selection.ClockDivider = 3;
  RCC_ClkInitStruct.IC6Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
  RCC_ClkInitStruct.IC6Selection.ClockDivider = 3;
  RCC_ClkInitStruct.IC11Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
  RCC_ClkInitStruct.IC11Selection.ClockDivider = 3;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct) != HAL_OK)
  {
    Error_Handler();
  }
}
