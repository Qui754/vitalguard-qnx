# VitalGuard – a patient monitor that never blinks

**Hard real-time vital-sign alarms and self-healing software on QNX OS 8.0.**

VitalGuard is the software of a small chest-worn box that watches **heart rate, blood oxygen (SpO2) and blood pressure 100 times a second** and raises an alarm **within microseconds** of the confirming sample. When part of its own software crashes, it restarts that part in **under 1.3 ms** and keeps monitoring.

QNX Global Hackathon 2026 · Category: **Robotics & Medical** · Runs on **QNX OS 8.0** (QEMU x86_64 target) · MIT licence

> Hackathon prototype. **Not a medical device**; it does not diagnose anything.

![Software block diagram](docs/hardware/VitalGuard-SW-Block-Diagram-revA.png)

---

## Why QNX

A patient monitor must react on time, every time, and one failing part must not take the rest down. QNX is built for exactly that:

- every driver and service is its **own process** with its own memory – a crashed sensor cannot corrupt the alarm engine;
- **synchronous message passing with priority inheritance** – the alarm path cannot be blocked by lower-priority work;
- **high-resolution timers** on a tickless kernel and **FIFO real-time priorities**;
- the kernel **tells a server when a client dies** (disconnect pulse) and lets a supervisor **restart a process in under a millisecond**.

## What it does

| Feature | How |
|---|---|
| 3 vital signs at 100 Hz | one `vg_sensor` process per sign, high-resolution timer + adaptive lead |
| Patient alarms | HR 40–120 bpm, SpO2 ≥ 90 %, BP 80–180 mmHg; confirmed by 3 consecutive samples (no false alarm from one spike) |
| Combined alarm | 2+ vital signs in alarm → **HIGH PRIORITY – call for help** |
| Sensor-fault alarms | lead-off, impossible values, frozen value (5 s) → **CHECK SENSOR** – never a false patient alarm |
| Silent sensor | > 3 periods + 50 ms without data → **SENSOR TIMEOUT** |
| Self-healing | supervisor restarts any crashed process; 5 fast crashes → **FAULT** (no endless restart loop); healthy sensors keep monitoring |
| Safe power | OFF → BOOTING → SELF-TEST → MONITORING; **power-off refused while a patient alarm is active** |
| Burned-in settings | limits, priorities and sensor register values from `config/vitalguard.conf`, protected by **CRC-32**; a changed file → FAULT instead of monitoring with wrong limits |
| Fault injection | `VG_FAULT="HR:stuck@4,BP:leadoff@2"` to test every failure on demand |

## QNX features used – where to find them

| QNX feature | File → function | What the logs show |
|---|---|---|
| Named server, `name_attach` / `name_open` | `src/vg_alarm.c` → `main`; `src/vg_sensor.c` → `connect_engine`; `src/vg_ctl.c` | `listening as 'vitalguard'` |
| Synchronous messages `MsgSend` / `MsgReceive` / `MsgReply` | `src/vg_sensor.c` → main loop; `src/vg_alarm.c` → `main`, `on_vital` | `ipc` ≈ 10–20 µs per sample |
| Pulses: periodic tick, child death | `src/vg_alarm.c` → `SIGEV_PULSE_INIT` + `on_tick`; `src/vg_supervisor.c` → SIGCHLD → `MsgSendPulse` → `reap` | `SENSOR TIMEOUT`, `WATCHDOG … restarted` |
| Client-death notification `_PULSE_CODE_DISCONNECT` | `src/vg_alarm.c` → `main` | `HR sensor disconnected (pid …), slot freed` |
| High-resolution timers `timer_create` + `TIMER_TOLERANCE` (with `procmgr_ability`) | `src/vg_sensor.c` → `start_hires_timer`, `arm_hires_timer` | `wake` 40–70 µs vs 400–1200 µs with normal timers |
| FIFO real-time priorities | all processes → `set_priority` (supervisor 55, alarm 50, sensors 40, logger 10) | alarms on time with all CPUs 100 % busy (`vg_chaos`) |
| CPU affinity `ThreadCtl(_NTO_TCTL_RUNMASK)` | `src/vg_sensor.c` (`-c`) | pinned-CPU run |
| Process spawn + watchdog `posix_spawn` / `waitpid` | `src/vg_supervisor.c` → `spawn_child`, `reap`, `power_on`, `power_off` | restart in 0.5–1.3 ms; FAULT after 5 crashes |
| Cycle-accurate timing `ClockCycles` | `src/vg_alarm.c`, `src/vg_supervisor.c` | every latency number in the reports |

## Measured results (QEMU x86_64, 2 vCPUs, QNX OS 8.0)

| Measure | Result |
|---|---|
| Sensor → alarm engine message | ~10–20 µs |
| Timer wake-up lateness (adaptive lead) | 40–73 µs average |
| Alarm raised after the confirming sample | 1 µs – 0.7 ms |
| Power-on to MONITORING (incl. CRC check and self-test) | 0.16 s |
| Crashed sensor / alarm engine restarted | 0.5–1.3 ms, no monitoring gap |
| Alarms under full CPU load (both cores at 100 %) | still detected on time |

**21 of 26 system test cases passed** (the other 5 are optional extras or need real hardware) – patient scenarios, sensor faults, crashes, overload, power and configuration. Plan: [`docs/TEST-PLAN.md`](docs/TEST-PLAN.md) · results with log evidence: [`docs/TEST-RESULTS.md`](docs/TEST-RESULTS.md).

## Build and run

**You need:** QNX SDP 8.0 (free for non-commercial use via QNX Everywhere), Ubuntu 24.04 (native or WSL2) with KVM.

```bash
# 1. QNX target VM (first time only)
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/qnx-vm && cd ~/qnx-vm
mkqnximage --type=qemu --arch=x86_64 --run      # keep this terminal open
mkqnximage --getip                              # in a 2nd terminal, e.g. 192.168.122.190

# 2. Build with qcc and deploy
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/Qui754/vitalguard-qnx && cd vitalguard-qnx
make                                            # qcc -Vgcc_ntox86_64 (GCC 12.2)
make deploy TARGET_IP=192.168.122.190           # copies binaries, burns the config CRC

# 3. Run on QNX
ssh root@192.168.122.190
cd /tmp/vitalguard
./start.sh demo                                 # power on: CRC check, self-test, monitoring
./vg_ctl status                                 # state, alarms, restarts
./vg_chaos -d 20                                # optional: load every CPU
./stop.sh                                       # power off (forced)
```

**Full demo (as in the video):** `./demo.sh` – power on and monitoring, patient alarms, full CPU load, sensor and alarm-engine crashes, power-off refused, heart failing, broken sensors, corrupted settings (about 90 s).

The log is written to `/tmp/vitalguard-<tag>-<date>.log`. Built-in simulated episodes every 20 s: SpO2 86 % (5–7 s), BP 190 (10–12 s), HR 135 (15–17 s).

**Try a failure:**
```sh
kill -9 <HR sensor pid>                                       # watchdog restarts it in < 1.3 ms
./vg_ctl off                                                  # during an alarm → REFUSED
VG_FAULT="HR:brady@2,SpO2:desat@2,BP:hypo@2" ./start.sh failing   # "heart failing" → HIGH PRIORITY
VG_FAULT="HR:crash@0.3" ./start.sh storm                      # restart storm → FAULT
```

For ARM (NXP i.MX 93): `make ARCH=gcc_ntoaarch64le`.

## Repository

| Path | Content |
|---|---|
| `src/` | `vg_supervisor.c`, `vg_alarm.c`, `vg_sensor.c`, `vg_ctl.c`, `vg_chaos.c`, `vg_common.h` |
| `config/vitalguard.conf` | burned-in settings (limits, priorities, sensor registers) + CRC |
| `scripts/` | `start.sh` (power on + dated log), `stop.sh` |
| `docs/TEST-PLAN.md`, `TEST-SCENARIOS.md`, `TEST-RESULTS.md` | verification (requirements, 33 test cases, traceability) |
| `docs/HARDWARE-BOM.md`, `docs/hardware/` | sensors, BOM with prices and power budget, hardware + software block diagrams |
| `CHANGELOG.md` | every version from v0.1 to v0.9.0 |

## From prototype to device

The real device runs the same code on an **NXP i.MX 93** (QNX SDP 8.0 BSP) with an MAX30001 ECG front-end, MAX86141 optical SpO2 front-end, IMU, skin-temperature sensor, fuel gauge and BLE. Estimated cost ≈ $247 per prototype, ≈ $108 at 1,000 units; ≈ 21 h battery (1000 mAh) – v2 moves sampling to the Cortex-M33 for multi-day life. See [`docs/HARDWARE-BOM.md`](docs/HARDWARE-BOM.md) and [`docs/hardware/`](docs/hardware/).

## Credits

Built by Arnel (solo entrant) with AI-assisted development – Claude (Anthropic) for design, code and analysis; Codex as reviewer. Licensed under the MIT licence.
