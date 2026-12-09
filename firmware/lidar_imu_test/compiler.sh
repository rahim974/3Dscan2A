#!/bin/bash
# Compile un des quatre programmes, ou les quatre : ./compiler.sh [imu|lidar|lidar_imu|scan]
# A lancer dans Git Bash. Utilise le compilateur de STM32CubeIDE (autre dossier : CUBEIDE=... ./compiler.sh)
set -e
cd "$(dirname "$0")"
CUBEIDE=${CUBEIDE:-$(ls -d /c/ST/STM32CubeIDE_*/STM32CubeIDE | tail -1)}
BIN=$(ls -d "$CUBEIDE"/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.*/tools/bin | tail -1)
export PATH="$BIN:$PATH"

P=../camera_imx335                      # HAL, BSP et demarrage viennent du projet camera
H=$P/Drivers/STM32N6xx_HAL_Driver/Src
T=ST/Middlewares/ST/vl53l9-transform-c/vl53l9-transform-c-lib
M=ST/Middlewares/ST/media-object
CPU="-mcpu=cortex-m55 -mfpu=fpv5-d16 -mfloat-abi=hard -mthumb --specs=nano.specs"
DEF="-DSTM32N657xx -DUSE_HAL_DRIVER -DUSE_FULL_ASSERT -DHAL_TIM_MODULE_ENABLED"
INC="-IInc -I$P/FSBL/Inc -I$P/Drivers/BSP/STM32N6570-DK -I$P/Drivers/BSP/Components/Common
 -I$P/Drivers/STM32N6xx_HAL_Driver/Inc -I$P/Drivers/CMSIS/Device/ST/STM32N6xx/Include -I$P/Drivers/CMSIS/Include"
INC_LIDAR="-IST/Drivers/BSP/Components/vl53l9 -IST/Utilities/vl53l9-common -IST/Utilities/vl53l9-common/vl53l9
 -I$T/include/public -I$T/include/private -I$M/media-c/header-lib/include/public -I$M/transform-c/header-lib/include/public"

COMMUN="Src/main.c Src/bus_i2c1.c $P/FSBL/Src/system_stm32n6xx_fsbl.c
 $P/STM32CubeIDE/FSBL/Application/User/syscalls.c $P/STM32CubeIDE/FSBL/Application/User/sysmem.c
 $P/STM32CubeIDE/FSBL/Application/Startup/startup_stm32n657x0hxq_fsbl.s
 $P/Drivers/BSP/STM32N6570-DK/stm32n6570_discovery.c $H/stm32n6xx_hal.c"
for x in cortex dma dma_ex exti gpio i2c i2c_ex pwr pwr_ex rcc rcc_ex tim tim_ex uart uart_ex; do COMMUN="$COMMUN $H/stm32n6xx_hal_$x.c"; done
LIDAR="Src/lidar.c Src/vl53l9_platform_n6.c Src/vl53l9_device.c ST/Drivers/BSP/Components/vl53l9/vl53l9.c
 ST/Utilities/vl53l9-common/vl53l9/vl53l9_utils.c $(echo $T/src/*.c $T/src/algo/*.c)"

for NOM in ${1:-imu lidar lidar_imu scan}; do
  case $NOM in
    imu)       SRC="$COMMUN Src/imu.c";        OPT="-DTEST_IMU=1 -DTEST_LIDAR=0";;
    lidar)     SRC="$COMMUN $LIDAR";           OPT="-DTEST_IMU=0 -DTEST_LIDAR=1";;
    lidar_imu) SRC="$COMMUN Src/imu.c $LIDAR"; OPT="-DTEST_IMU=1 -DTEST_LIDAR=1";;
    scan)      SRC="$COMMUN Src/imu.c $LIDAR"; OPT="-DTEST_IMU=1 -DTEST_LIDAR=1 -DTEST_SCAN=1";;
    *) echo "Programme inconnu : $NOM (imu, lidar, lidar_imu ou scan)"; exit 1;;
  esac
  O=build/$NOM; rm -rf "$O"; mkdir -p "$O"; OBJ=""
  for f in $SRC; do
    o=$O/$(basename "$f").o
    case $f in Src/*) W="-Wall -Wextra";; *) W="-w";; esac
    arm-none-eabi-gcc -c "$f" $CPU -std=gnu11 -g3 -O2 -mcmse -ffunction-sections -fdata-sections $DEF $OPT $W $INC $INC_LIDAR -o "$o"
    OBJ="$OBJ $o"
  done
  arm-none-eabi-gcc -o build/test_$NOM.elf $OBJ $CPU -TSTM32N657_lidar_imu.ld --specs=nosys.specs -static \
    -Wl,--gc-sections -Wl,-Map=$O/test.map -Wl,--no-warn-rwx-segments -Wl,--start-group -lc -lm -Wl,--end-group
  echo "OK : build/test_$NOM.elf"
done
