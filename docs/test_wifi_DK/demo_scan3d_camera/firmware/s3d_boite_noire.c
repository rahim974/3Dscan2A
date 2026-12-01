#include <inttypes.h>
#include "main.h"
#include "logging.h"
#include "s3d_boite_noire.h"

volatile uint32_t s3d_spi_erreurs, s3d_spi_dernier_code;

static void ouvrir(void)
{
  __HAL_RCC_RTCAPB_CLK_ENABLE();
  __HAL_RCC_RTC_CLK_ENABLE();
  HAL_PWR_EnableBkUpAccess();
}

void s3d_faute(uint32_t code, uint32_t valeur, uint32_t adresse)
{
  __disable_irq();
  ouvrir();
  TAMP->BKP0R = 0x53334400U | (code & 0xFFU);      /* "S3D" + code */
  TAMP->BKP1R = valeur;
  TAMP->BKP2R = adresse;
  TAMP->BKP3R = s3d_spi_dernier_code;
  __DSB();
  HAL_GPIO_WritePin(CHIP_EN_GPIO_Port, CHIP_EN_Pin, GPIO_PIN_RESET);
  NVIC_SystemReset();
}

void s3d_boite_noire_lire(void)
{
  static const char *const nom[] = {"?", "HardFault", "MemManage", "BusFault", "UsageFault", "SecureFault",
                                    "configASSERT", "Error_Handler"};
  ouvrir();
  uint32_t m = TAMP->BKP0R;
  if ((m & 0xFFFFFF00U) == 0x53334400U)
  {
    uint32_t c = m & 0xFFU;
    LogError("BOITE NOIRE: arret precedent = %s, valeur 0x%08" PRIx32 ", adresse 0x%08" PRIx32 ", spi 0x%" PRIx32 "\n",
             (c <= (uint32_t)S3D_ERROR_HANDLER) ? nom[c] : "?", TAMP->BKP1R, TAMP->BKP2R, TAMP->BKP3R);
  }
  else
  {
    LogInfo("BOITE NOIRE: vide\n");
  }
  TAMP->BKP0R = 0U;
}
