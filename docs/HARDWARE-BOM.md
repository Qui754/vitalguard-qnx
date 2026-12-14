# VitalGuard wearable: sensors and bill of materials (concept)

Status: **concept design** for the product VitalGuard would become. Today the software runs on QNX 8.0 in QEMU with simulated sensors; this is the hardware it is designed to move to. Part numbers are example choices for a prototype, not a qualified medical design.

**Full BOM with part numbers, reference designators, prices and power budget:** `hardware/VitalGuard-BOM-revA.xlsx` (device cost ≈ $247 prototype / ≈ $108 at 1k units; battery life ≈ 21 h with 1000 mAh). **Block diagrams:** `hardware/VitalGuard-Block-Diagrams-revA.pdf`. **Test plan:** `TEST-PLAN.md`.

## 1. The sensors (what VitalGuard measures)

| ID | Sensor | Measures | How | Example part | Interface | In today's simulation |
|---|---|---|---|---|---|---|
| S1 | ECG front end | Heart electrical signal, R-R interval → **heart rate**, lead-off detect; bioimpedance → **respiration** | 2–3 chest electrodes | ADI **MAX30001** (ECG + BioZ AFE) | SPI | `vg_sensor -t hr` |
| S2 | Optical PPG front end + LEDs/photodiode | Pulse wave, **SpO2**, backup heart rate | Red + IR LEDs, reflective on chest skin | ADI **MAX86141** (2-channel optical AFE) | SPI | `vg_sensor -t spo2` |
| S3 | Cuffless BP (derived, no extra chip) | **Blood-pressure trend** from pulse arrival time (ECG R-wave → PPG pulse) | S1 + S2 timing, calibrated against a cuff | (algorithm) | – | `vg_sensor -t bp` |
| S4 | Motion (IMU) | Movement → motion-artifact rejection, **fall detection**, posture | 6-axis accelerometer + gyroscope | Bosch **BMI270** | SPI/I2C | planned |
| S5 | Skin temperature | Body temperature trend, "device not on body" check | Contact sensor | ADI **MAX30208** | I2C | planned |
| S6 | Battery fuel gauge | **Battery %**, low-battery technical alarm | Coulomb/voltage model | ADI **MAX17048** | I2C | planned |

S3 note: cuffless BP estimates pressure indirectly and needs calibration; it shows **trends**, not cuff-grade values. Treat it as experimental.

## 2. Bill of materials (prototype, 1 unit)

| # | Item | Example part / spec | Qty | Purpose |
|---|---|---|---|---|
| 1 | Application processor running QNX 8.0 | NXP **i.MX 93** (2× Cortex-A55 + Cortex-M33, Arm Cortex-A55 64-bit) on a small SoM | 1 | Runs QNX: alarm engine, sensors' drivers, logger, watchdog |
| 2 | Dev platform for bring-up | NXP i.MX 93 EVK (has a QNX SDP 8.0 BSP) or Raspberry Pi 5 (QNX Everywhere image) | 1 | Development before the custom board |
| 3 | Memory / storage | LPDDR4 (on SoM) + eMMC 8 GB | 1 | QNX image, logs |
| 4 | ECG + bioimpedance AFE | MAX30001 | 1 | S1 |
| 5 | Optical AFE | MAX86141 | 1 | S2 |
| 6 | LEDs + photodiode | Red (660 nm) + IR (880 nm) LEDs, PIN photodiode | 1 set | S2 optics |
| 7 | IMU | BMI270 | 1 | S4 |
| 8 | Skin temperature | MAX30208 | 1 | S5 |
| 9 | Fuel gauge | MAX17048 | 1 | S6 |
| 10 | Battery | Li-Po, 3.7 V, ~800–1000 mAh (size to be confirmed by power budget) | 1 | Power |
| 11 | Charger / PMIC | Li-ion charger + regulators for SoM and AFEs | 1 | Power |
| 12 | Wireless | BLE module over UART (e.g., Nordic nRF52840) | 1 | Send readings/alarms to phone or nurse station |
| 13 | Local alarm | Piezo buzzer + vibration motor + RGB LED | 1 each | Alarm even without phone |
| 14 | User button | Tactile switch | 1 | Start / acknowledge alarm |
| 15 | Electrodes | Snap connectors + disposable Ag/AgCl gel electrodes | 3 | ECG / bioimpedance contact |
| 16 | Enclosure | Small sealed box with chest clip/strap; optical window for PPG | 1 | Housing (target ≤ 60 × 40 × 15 mm) |
| 17 | Custom PCB | 4–6 layer carrier board for SoM + AFEs | 1 | Integration |
| 18 | Configuration EEPROM | Small I2C EEPROM (e.g. 2–16 kbit) | 1 | Burned device config + factory calibration, CRC-protected |
| 19 | PMIC power key | Power button wired to the PMIC (long press = hardware on/off) | 1 | Safe on/off even if software hangs |

## 3. Power-on, configuration and power-off
The sensor chips start blank: every setting (sample rate, gain, LED current, lead-off detection, alarm limits, BP calibration) comes from a **configuration burned at the factory** into the EEPROM (in the simulation: `config/vitalguard.conf`, protected by a CRC-32).
1. **Power key** (long press) → PMIC powers the board → QNX boots from eMMC.
2. **vg_supervisor** reads the config and checks its CRC. Bad or missing → **FAULT**: no monitoring is started on wrong settings, and a technical alarm sounds.
3. It starts the alarm engine, then writes each sensor's registers and starts it.
4. **Self-test**: every sensor must deliver data within 3 s → **MONITORING**.
5. **Power-off** is refused while a patient alarm is active (it must be forced), so the device cannot be switched off by accident during an emergency. A hardware long press on the power key always works as a last resort.

## 4. Why QNX on this device
- **Microkernel isolation**: each sensor driver is its own process; one crashing cannot take down the alarm engine (watchdog restarts it).
- **Fixed priorities + priority inheritance**: the alarm path runs above logging, BLE and UI work (shown in tests with `vg_chaos`).
- **Fast message passing** (~10–20 µs measured in a VM) between drivers and the alarm engine.
- **High-resolution timers** and a tickless kernel: precise sampling, CPU sleeps between samples (battery).
- Same source builds for ARM: `make ARCH=gcc_ntoaarch64le`.

## 5. Standards a real product would face (not claimed)
IEC 60601-1 (electrical safety), IEC 60601-1-8 (alarm systems), IEC 60601-2-47 (ambulatory ECG), ISO 81060-2 / cuffless BP validation protocols, IEC 62304 (medical device software).
