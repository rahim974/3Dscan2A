# 3Dscan2A

*[Version française](README.fr.md)*

A handheld 3D room scanner built around a **VL53L9CX** lidar (54 × 42 zones), an IMU, a camera and Wi-Fi on an **STM32N6570-DK** board. Second-year engineering project at ENSEA.

| Scan in progress, on the PC | Reconstructed room |
|---|---|
| ![Live scan page](../../blob/Note-de-Seb/scan_3d/images/app_scan.png?raw=true) | ![Room rebuilt from a handheld scan](../../blob/Note-de-Seb/scan_3d/images/piece_main_2.png?raw=true) |

## Contents

- [Context](#context)
- [Architecture](#architecture)
- [Hardware](#hardware)
- [Prototype A](#prototype-a)
- [Project status](#project-status)
- [Measured results](#measured-results)
- [Try it](#try-it)
- [Sensor wiring](#sensor-wiring)
- [Branches](#branches)
- [Limitations](#limitations)
- [Schedule](#schedule)
- [Team](#team)

## Context

3Dscan2A is a second-year engineering project at ENSEA (6 students, supervised by Laurent Monchal), with a final demonstration on **26 March 2027**. The setting is fictional: an architecture firm or real estate agency wants to survey a room quickly to draw plans, prepare a layout or renovation, or check the accessibility of a home.

The idea is to replace the tape measure with a handheld device: you turn around, and the PC rebuilds the room.

**Goals**

1. **Measure**: depth with the lidar, orientation with a 6-axis IMU.
2. **Reconstruct**: at least a dimensioned 2D floor plan, then a coloured 3D model.
3. **Recognise** objects in the room with AI: on the PC first, on the STM32N6 eventually.

**Constraints**

| Area | Constraint |
|---|---|
| Parts | STMicroelectronics electronics. Board A uses TI level shifters and an ECS oscillator: exemption pending |
| Budget | €480 incl. VAT (€80 per student); kits and passive components provided |
| Power | Low power required, threshold still to be set |
| Ergonomics | Handheld device |
| Safety and privacy | Class 1 940 nm laser; the camera films a home (GDPR) |

## Architecture

```mermaid
flowchart LR
    subgraph Board["STM32N6570-DK"]
        LID["VL53L9CX lidar<br/>54 × 42 distances"]
        IMU["LSM6DSV16X IMU<br/>orientation"]
        CAM["IMX335 camera"]
        LCD["Screen"]
    end
    subgraph PC["PC (Python)"]
        RX["Reception and checks"]
        ASM["Registration and assembly"]
        VIEW["3D room and measurements"]
    end
    LID -->|USB serial| RX
    IMU -->|USB serial| RX
    CAM --> LCD
    CAM -. "Wi-Fi: photos" .-> RX
    RX --> ASM --> VIEW
```

The diagram shows what works today, spread across several branches. The 3D scan goes through the USB cable; replacing it with Wi-Fi is still to be done.

**Design choices**

- **IMU without magnetometer:** the magnetic field is disturbed indoors. The lidar corrects heading drift.
- **Assembly on the PC:** the STM32N6 lacks the memory for full 3D reconstruction.
- **Three prototypes studied:** **A**, a daughterboard plugged into the kit; **B**, a standalone board based on the STM32H563; **C**, a standalone battery-powered board based on the STM32H7S3, reusing the blocks validated on A.

## Hardware

| Function | Part |
|---|---|
| Development kit | STM32N6570-DK (screen, ST-LINK) |
| Lidar | VL53L9CX (STEVAL-VL53L9 evaluation kit) |
| IMU | LSM6DSV16X (STEVAL-MKI227KA board) |
| Camera | Sony IMX335 (kit module) |
| Wi-Fi 6 / BLE 5.4 | ST67W611M1 (X-NUCLEO-67W61M1 board) |

### The VL53L9CX sensor

| Feature | Value (datasheet) |
|---|---|
| Resolution | up to 54 × 42 zones (2,268) |
| Range | from under 5 cm to 8.8 m |
| Frame rate | up to 100 Hz |
| Field of view | 55° × 42° (71° diagonal) |
| Interfaces | I3C and MIPI CSI-2 |
| Laser | 940 nm VCSEL, Class 1 |

These are manufacturer maximums, not performance measured in this project.

## Prototype A

Prototype A is a **daughterboard** that plugs like an Arduino shield under the STM32N6570-DK kit. The kit provides computing (STM32N6 with NPU), camera and screen; the daughterboard provides the sensors, wireless and their power supplies. It has no microcontroller, BGA or external memory, so it can be soldered by hand.

**State:** routed, Gerber files generated, not yet manufactured or tested.

### Architecture of A

```mermaid
flowchart LR
    subgraph A["Daughterboard A"]
        LID["VL53L9CX lidar"]
        TR["TCA39306<br/>3.3 V / 1.8 V"]
        SH["3 × SN74LVC1T45"]
        OSC["24 MHz oscillator"]
        IMU["LSM6DSV16X IMU"]
        WIFI["ST67W611M1 Wi-Fi"]
    end
    subgraph KIT["STM32N6570-DK"]
        MCU["STM32N6 + NPU"]
        CAM["IMX335 camera"]
        LCD["Screen"]
    end
    MCU <-->|"I3C (D14/D15)"| TR <-->|"1.8 V I3C"| LID
    MCU <-->|"XSHUT, SYNC_IN, INTR"| SH <--> LID
    OSC -->|AP_CLK| LID
    MCU <-->|"I²C (D14/D15)"| IMU
    MCU <-->|SPI5| WIFI
    CAM --> MCU --> LCD
    WIFI -.->|"Wi-Fi 6"| PC["PC: 3D reconstruction"]
```

**Planned processing split** (not fully implemented yet)

- **On the kit**: timestamped acquisition, live display, and eventually object detection on the NPU.
- **On the PC**: point cloud registration, 2D plan, 3D model, and AI at first.
- **Link**: Wi-Fi 6, with USB as fallback.

**Power tree**

```mermaid
flowchart LR
    V5["5 V from kit"] --> L33["LD39150<br/>3.3 V, 1.5 A"]
    L33 --> P33["+3V3: Wi-Fi, IMU, lidar<br/>(analog and laser)"]
    L33 --> L18["LDK130<br/>1.8 V"] --> P18["Lidar I/O,<br/>oscillator"]
    L33 --> L12["LDK130<br/>1.2 V"] --> P12["Lidar digital core"]
```

The 3.3 V rail can draw about 1 A at peak. Power the kit through its CN18 USB-C port.

**Pin assignment**

| Arduino pin | N6 port | Signal |
|---|---|---|
| D0 / D1 | PF6 / PD5 | Wi-Fi module UART |
| D2 | PD0 | Wi-Fi SPI_RDY |
| D3 | PE9 | Lidar SYNC_IN |
| D4 | PH5 | Lidar INTR |
| D5 | PE10 | IMU INT1 |
| D7 | PD6 | Wi-Fi CHIP_EN |
| D8 | PE7 | Lidar XSHUT |
| D9 | PE14 | IMU INT2 |
| D10 to D13 | PA3, PG2, PH8, PE15 | SPI5 to Wi-Fi |
| D14 / D15 | PC1 / PH9 | Lidar and IMU bus |

**Mechanics:** Uno R3 outline (68.6 × 53.3 mm), 4 layers. The scanner is held like a camera: screen towards the user, lidar and camera towards the scene. The camera mounts on the daughterboard (2 M2 holes, ribbon cable around the edge of the kit) so it is rigidly tied to the lidar. The Wi-Fi antenna sits at the board edge with no copper around it.

**To validate during bring-up**

- I3C through the TCA39306, on D14/D15. The I3C tests were run on another bus (STMod+), without board A's level shifter.
- Sharing D14/D15 with the camera, which the kit drives from the same bus.
- The clock: board A uses a 24 MHz oscillator, the tests used a 12.5 MHz clock from the kit.
- The test firmware uses D7 for XSHUT; on board A it is D8.

### Hardware of A

**Active parts** (unit and total prices recorded on 9 November 2026, excl. VAT)

| Ref | Part | Role | Qty on board | Qty ordered | Total |
|---|---|---|---|---|---|
| U4 | VL53L9CX (ST) | 3D lidar, 54 × 42 zones | 1 | 1 | €54.49 |
| U9 | LSM6DSV16X (ST) | 6-axis IMU | 1 | 2 | €11.52 |
| IC1 | ST67W611M1A6B (ST) | Wi-Fi 6 / BLE 5.4, PCB antenna | 1 | 1 | €6.43 |
| U5 | TCA39306DCUR (TI) | I3C level shifter 3.3 V ↔ 1.8 V | 1 | 2 | €2.46 |
| U6 to U8 | SN74LVC1T45DBVR (TI) | XSHUT, SYNC_IN, INTR level shifters | 3 | 4 | €3.03 |
| U1 | LD39150DT33 (ST) | 3.3 V regulator, 1.5 A | 1 | 1 | €1.21 |
| U2 | LDK130M18R (ST) | 1.8 V regulator | 1 | 2 | €0.67 |
| U3 | LDK130M12R (ST) | 1.2 V regulator | 1 | 2 | €0.69 |
| Y1 | ECS-2520MV-240 (ECS) | 24 MHz oscillator | 1 | 2 | €2.00 |

Total: about **€82.50 excl. VAT**, not counting PCB, passives and shipping.

**Passives and connectors**

| Item | Detail |
|---|---|
| Capacitors (36) | 20 × 100 nF, 5 × 1 µF, 2 × 4.7 µF, 4 × 10 µF, 4 × 22 µF, 1 × 100 pF |
| Resistors (14) | 5 × 10 kΩ, 3 × 0 Ω, 2 × 2.2 kΩ, 33 Ω, 1 kΩ, 100 kΩ, 200 kΩ |
| Indicator | 1 green LED (3.3 V present) |
| Connectors | 4 Arduino headers (CN7, CN8, CN11, CN12), one 1×5 header for Wi-Fi firmware updates |
| Test points | IOREF, 5 V, 3.3 V, 1.8 V, 1.2 V, GND |

Full bill of materials: [`Nomenclature_carte_fille_A.md`](../../blob/prototype_A/carte_fille_A/Nomenclature_carte_fille_A.md). Purchases: [`Achats_composants_specifiques.md`](../../blob/prototype_A/Achats_composants_specifiques.md). KiCad project: [`carte_fille_A/`](../../tree/prototype_A/carte_fille_A).

## Project status

As of 9 December 2026. The blocks live in separate branches and are **not yet integrated** into a single firmware.

| Block | State | Branch |
|---|---|---|
| Camera | Validated on the board | `Note-de-Seb` |
| Real lidar | Measuring over I²C and I3C | `module_LIDAR`, `Note-de-Seb` |
| IMU | Self-test passed on 6 axes | `Note-de-Seb` |
| Room scan | One room tested | `Note-de-Seb` |
| Wi-Fi | Works with the camera; the demo sends **simulated** lidar frames | `module-wifi` |
| Daughterboard A | Routed, Gerbers generated; not yet assembled | `prototype_A` |
| Board B (STM32H563) | Schematic | `PCB_final` |
| Board C (STM32H7S3) | Schematic to be finished; not in the repository yet | — |
| Object recognition | Not started | — |

## Measured results

**Sensors and links**

| Measurement | Result |
|---|---|
| Camera | 30.45 frames/s at 800 × 480, no skipped frame |
| Lidar over I²C | 1.94 frames/s; 3.6 mm standard deviation at the centre over 86 frames |
| Lidar over I3C (12.5 MHz) | about 30 frames/s, raw distances not yet calibrated |
| IMU | accelerometer and gyroscope agree within 3.3° (median gap) |
| Wi-Fi throughput | 8.3 Mbit/s over 60 s, 3.8 times the lidar stream |
| Camera and Wi-Fi together | 30 frames/s, 0 lost frames |

**Room scan** (widths A and B, tape measure)

| Scan | A | B | Ceiling height |
|---|---|---|---|
| Tape measure | 3.45 m | about 4.31 m | not measured |
| Turn on a swivel chair | 3.42 m | 4.29 m | |
| Handheld, lidar tilted up | 3.48 m | 4.29 m | |
| Handheld, up then down | 3.49 m | 4.32 m | 2.46 m |
| Handheld, live page | 3.47 m | 4.21 m | 2.42 m |

A single room, taped once.

## Try it

The code and documentation in the branches are in French.

### 1. Replay a scan, no hardware needed

Requires Python 3 and `numpy` (plus `pyserial` with the board).

```bash
git clone -b Note-de-Seb https://github.com/rahim974/3Dscan2A
```

```bash
cd 3Dscan2A/scan_3d
```

```bash
python3 assembler_main.py mesures_main_2.txt nuage_main_2
```

```bash
python3 voir_piece.py nuage_main_2.npz piece_main_2.html
```

Open `piece_main_2.html` in a browser: you can rotate the view and measure the distance between two points. To see the live scan page:

```bash
python3 direct.py essai --rejouer mesures_direct_1.txt
```

### 2. Wi-Fi demo on the kit, no compilation

Requires an STM32N6570-DK, an X-NUCLEO-67W61M1 board and STM32CubeProgrammer. Follow [`GUIDE_FLASHER.md`](../../blob/module-wifi/GUIDE_FLASHER.md) (Mac and Windows). The kit creates its own Wi-Fi network and the computer shows the frames in a web page.

### 3. Scan with the board

Requires STM32CubeIDE, STM32CubeProgrammer, Git Bash (Windows) and the wiring below. See [`scan_3d/README.md`](../../blob/Note-de-Seb/scan_3d/README.md).

## Sensor wiring

Wired I²C setup used by the scan (branch `Note-de-Seb`):

| STM32N6570-DK | Lidar | IMU |
|---|---|---|
| 3V3 | 3V3 | VDD, VDDIO, SDO/SA0, CS |
| GND | GND | GND |
| D14 (PC1) | SDA | SDA |
| D15 (PH9) | SCL | SCL |
| D9 (PE14) | AP CLK, 12.5 MHz | |
| D7 (PD6) | XSHUT | |
| D4 (PH5) | INTR | |

- **Never use 5 V**: the 5V pin sits right next to 3V3.
- Set jumper J3 on the lidar board to **3V3**.
- The AP CLK clock is mandatory with the STEVAL-VL53L9 board.
- Details and photos: [`firmware/lidar_imu_test`](../../tree/Note-de-Seb/firmware/lidar_imu_test).

## Branches

`main` holds only the lidar datasheet and the README.

| Branch | Content | Start with |
|---|---|---|
| [`Note-de-Seb`](../../tree/Note-de-Seb) | Camera, lidar and IMU firmware; Python reconstruction and scan page | `README.md`, `scan_3d/` |
| [`module_LIDAR`](../../tree/module_LIDAR) | Lidar over I²C then I3C on the STM32N6, ST driver, session reports | `rapport/`, `test_lidar_imu_DK/` |
| [`module-wifi`](../../tree/module-wifi) | Wi-Fi kit: firmware, signed binary, receiver and web page | `GUIDE_FLASHER.md` |
| [`prototype_A`](../../tree/prototype_A) | KiCad daughterboard, Gerbers, bill of materials, purchases | `README.md`, `carte_fille_A/` |
| [`PCB_final`](../../tree/PCB_final) | Schematic of board B (STM32H563) | `README.md`, `PCB_final/` |
| [`PCB_prototype_1`](../../tree/PCB_prototype_1) | First daughterboard study (history) | `PCB.md` |
| [`module-IMU`](../../tree/module-IMU) | First IMU tests on a NUCLEO-F410RB | `code C/` |
| [`Note-Léopold`](../../tree/Note-L%C3%A9opold) | Study for the 2D plan (RANSAC) and object detection; the code it cites is not in the repository | `architecture_et_choix_techniques_du_scanner_3d_2d.md` |
| [`Management`](../../tree/Management) | Scoping note, schedule, risks, mid-term presentation | `Note_de_précadrage.pdf` |

## Limitations

- Only one room tested; width B varies by up to 11 cm between scans.
- Floor and ceiling are only partly seen.
- No colour: the camera is not linked to the scan yet.
- The scan needs the USB cable and sensors wired on a breadboard.
- A side step during a scan distorts the room; a slow step is not detected.
- Wi-Fi range and power consumption have not been measured.

## Schedule

| Date | Milestone |
|---|---|
| 8 January 2027 | Board A soldered |
| 22 January 2027 | Board A validated, real lidar on it |
| 19 February 2027 | Sensor fusion, AI on the PC |
| March 2027 | 2D plan, then 3D model |
| 26 March 2027 | Final demonstration |

## Privacy and safety

The scanner films the inside of a home: get the occupants' consent and keep the data local. The demo Wi-Fi password is public, do not reuse it.

## Team

| Work package | Owner |
|---|---|
| Daughterboard A | Moatsembellh E., Ehsann A. |
| Kit firmware | Sébastien P., Moatsembellh E. |
| 2D and 3D plan on PC | Léopold L. |
| Object recognition | Sébastien P. |
| Standalone board C | Rahim C. |
| 3D enclosure and batteries | Mohamad M. |

Supervisor: Laurent Monchal.
