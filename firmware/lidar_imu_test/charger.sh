#!/bin/bash
# Charge un programme en RAM et enregistre le port serie : ./charger.sh lidar_imu [secondes] [port]
# A lancer dans Git Bash, carte en mode developpement (BOOT1 en 1-3), STM32CubeIDE et terminal serie fermes.
set -e
cd "$(dirname "$0")"
NOM=${1:?programme : imu, lidar, lidar_imu ou scan}; SEC=${2:-30}; PORT=${3:-COM3}
CUBEIDE=${CUBEIDE:-$(ls -d /c/ST/STM32CubeIDE_*/STM32CubeIDE | tail -1)}
GDB=$(ls -d "$CUBEIDE"/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.*/tools/bin | tail -1)
SRV=$(ls -d "$CUBEIDE"/plugins/com.st.stm32cube.ide.mcu.externaltools.stlink-gdb-server.*/tools/bin | tail -1)
PROG=${CUBEPROG:-"C:/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin"}

powershell -NoProfile -ExecutionPolicy Bypass -File capture.ps1 -Out build/sortie_$NOM.txt -Sec $SEC -Port $PORT & CAP=$!
(cd "$SRV" && ./ST-LINK_gdbserver.exe -p 61234 -d -m 1 -k -cp "$PROG") > build/gdbserver.log 2>&1 &
sleep 4
"$GDB/arm-none-eabi-gdb.exe" -batch -ex "set confirm off" -ex "set remotetimeout 20" \
  -ex "target extended-remote localhost:61234" -ex load -ex detach build/test_$NOM.elf > build/gdb.log 2>&1 \
  || { echo "ECHEC du chargement, voir build/gdb.log et build/gdbserver.log"; }
wait $CAP
echo "Enregistre : build/sortie_$NOM.txt"
