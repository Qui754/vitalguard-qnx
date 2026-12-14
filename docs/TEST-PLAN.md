# VitalGuard – Test Plan

| | |
|---|---|
| Document | VG-TP-001, revision A |
| Product | VitalGuard chest-worn vital-sign monitor, software v0.8.3 on QNX OS 8.0 |
| Date | 2026-12-10 (JST) |
| Author | Arnel (AI-assisted: Claude; Codex as reviewer) |
| Related | `TEST-SCENARIOS.md` (scenario catalogue) · `TEST-RESULTS.md` (results and evidence) · `HARDWARE-BOM.md` · `hardware/VitalGuard-BOM-revA.xlsx` · `hardware/VitalGuard-Block-Diagrams-revA.pdf` |

Status of this product: hackathon prototype, **not a medical device**. The plan follows the structure of IEEE 829 / ISO/IEC/IEEE 29119-3 so it can grow into a real verification plan.

---

## 1. Purpose and scope

This plan defines how VitalGuard is verified: what is tested, how, in which environment, and what counts as pass.

**In scope (phase 1 – simulation, now):** the QNX software running on QEMU x86_64: alarm engine, simulated sensors, supervisor (power, configuration, watchdog), control tool, and their timing under load and faults.

**In scope (phase 2 – hardware bring-up, after the hackathon):** the same software on an NXP i.MX 93 board with the real sensor chips (section 10).

**Out of scope:** clinical accuracy of the measurements, cuffless BP validation, electrical safety and EMC testing, BLE app, usability study. These are listed in section 12 as future work.

## 2. Requirements under test

Each requirement has an ID so every test case can be traced back to it (section 9).

### 2.1 Functional
| ID | Requirement |
|---|---|
| REQ-F01 | The device samples HR, SpO2 and BP at 100 Hz each. |
| REQ-F02 | A patient alarm is raised when HR > 120 or < 40 bpm, SpO2 < 90 %, or BP > 180 or < 80 mmHg (limits from configuration). |
| REQ-F03 | An alarm is confirmed only after N consecutive out-of-range samples (N = 3 from configuration) and clears when values return to range. |
| REQ-F04 | A sensor that sends nothing for more than 3 periods + 50 ms raises a SENSOR TIMEOUT technical alarm. |
| REQ-F05 | Only one source per vital sign is accepted; a second one is rejected. |
| REQ-F06 | The status of the device (state, active alarms, silent sensors) can be read at any time. |
| REQ-F07 | Faulty sensor data (lead-off, implausible or frozen values) raises a technical alarm, not a patient alarm. *(v0.9)* |

### 2.2 Timing (real-time)
| ID | Requirement |
|---|---|
| REQ-T01 | Sensor → alarm-engine message latency < 100 µs average. |
| REQ-T02 | An alarm is detected < 1 ms after the confirming sample. |
| REQ-T03 | Sample deadline: end-to-end delay < 1000 µs for ≥ 99.9 % of samples in normal operation. |
| REQ-T04 | With all CPUs fully loaded by lower-priority work, REQ-T02 still holds. |

### 2.3 Safety and robustness
| ID | Requirement |
|---|---|
| REQ-S01 | A crashed sensor or alarm-engine process is restarted automatically in < 1 s. |
| REQ-S02 | Monitoring continues after a restart without operator action. |
| REQ-S03 | Repeated crashes (5 in a row, each < 1 s apart) stop the restarts and put the device in FAULT. |
| REQ-S04 | Settings are protected by a CRC-32; a mismatch prevents monitoring (FAULT). |
| REQ-S05 | Power-off is refused while a patient alarm is active, unless forced. |
| REQ-S06 | Slow logging or output never delays the alarm path. |

### 2.4 Power and lifecycle
| ID | Requirement |
|---|---|
| REQ-P01 | Power-on goes OFF → BOOTING → SELF-TEST → MONITORING in < 3 s; self-test requires all sensors to report. |
| REQ-P02 | Power-off stops sensors first and the alarm engine last, ending in OFF. |
| REQ-P03 | Low battery raises a technical alarm at 15 % and a critical alarm at 5 %. *(planned)* |

## 3. Test items

| Item | Version | Source |
|---|---|---|
| vg_supervisor, vg_alarm, vg_sensor, vg_ctl | v0.8.3 | `src/` |
| vg_chaos (test tool, load generator) | v0.8.3 | `src/vg_chaos.c` |
| start.sh / stop.sh (run and log) | v0.8.3 | `scripts/` |
| vitalguard.conf (burned settings) | CRC 38BC3C90 | `config/` |

## 4. Approach

| Level | What | How |
|---|---|---|
| Build | Every version compiles with no warnings | `make` with `-Wall -Wextra` |
| Integration | Processes find each other, message formats match | start-up log, `vg_ctl status` |
| System – functional | Alarms, limits, debounce, timeouts | simulated episodes every 20 s (SpO2 86 %, BP 190, HR 135) |
| System – timing | Latency, wake-up lateness, deadline misses | 2-second reports from vg_alarm (wake, ipc, e2e, miss) |
| Robustness / fault injection | Crashes, overload, bad config, duplicate sources | `kill -9`, `slay`, `vg_chaos`, edited config, second sensor |
| Regression | Re-run of A1–A4, C1, D1 after every change | same commands, compare with the previous log |

Every run is started with `./start.sh <tag>`, which writes a date-stamped log (`/tmp/vitalguard-<tag>-YYYYMMDD-HHMMSS.log`). Logs are copied to the PC with `make save` and are never overwritten.

## 5. Test environment

| Part | Detail |
|---|---|
| Host | Windows 11 PC, WSL2 Ubuntu 24.04 |
| Toolchain | QNX SDP 8.0 (GA 8.0.6), `qcc -Vgcc_ntox86_64` (GCC 12.2) |
| Target | QNX OS 8.0 VM built with `mkqnximage`, QEMU x86_64 + KVM, 2 vCPUs, IP 192.168.122.190 |
| Clock | QNX tickless kernel, 1 ms clock period; high-resolution timers used by the sensors |
| Deploy | `make deploy` (copies binaries, scripts and config, burns the config CRC) |
| Known limit | A VM can be paused by the host; such stalls are not a target fault (see TEST-RESULTS, Run 3) |

## 6. Entry, exit, pass/fail

**Entry criteria:** clean build; deploy successful; `vg_ctl status` shows MONITORING with all three sensors.

**Pass/fail per test case:** the expected result in section 7 must be visible in the run log. Timing values are read from the 2-second reports.

**Exit criteria for the hackathon release:**
- every test case marked *Must* has passed on the release version;
- no open defect of severity *High*;
- results and logs saved on the PC (`make save`) and summarised in `TEST-RESULTS.md`.

**Suspension:** stop testing if the VM or WSL becomes unstable; restart the VM, re-check entry criteria, repeat the interrupted case.

## 7. Test cases

Priority: **M** = must pass for release, **S** = should, **C** = could. Status as of v0.9.0: ✅ pass · 🟡 partly · ⬜ not run yet.

### 7.1 Patient scenarios (A)
| TC | Title | Req | Pri | Procedure | Expected result | Status |
|---|---|---|---|---|---|---|
| A1 | Normal baseline | F01, T01–T03 | M | `start.sh base`, run 60 s | n≈200 per 2 s per sensor; no patient alarm; ipc < 100 µs | ✅ |
| A2 | Tachycardia | F02, F03, T02 | M | simulated HR 133–137 | `ALARM HR … confirmed by 3 samples`, < 1 ms; clears after | ✅ |
| A3 | Desaturation | F02, F03 | M | simulated SpO2 86 % | `ALARM SpO2`, clears after | ✅ |
| A4 | Hypertension | F02, F03 | M | simulated BP 187–193 | `ALARM BP`, clears after | ✅ |
| A5 | Bradycardia | F02 | S | `VG_FAULT="HR:brady@2"` | `ALARM HR` (low) | ✅ |
| A6 | Hypotension | F02 | S | `VG_FAULT="BP:hypo@2"` | `ALARM BP` (low) | ✅ |
| A7 | Heart failing (combined) | F02 | S | `VG_FAULT="HR:brady@2,SpO2:desat@2,BP:hypo@2"` | three alarms, combined high-priority alarm | ✅ |
### 7.2 Sensor faults (B)
| TC | Title | Req | Pri | Procedure | Expected result | Status |
|---|---|---|---|---|---|---|
| B1 | Sensor process dies | S01, S02 | M | `kill -9` HR sensor | slot freed, restart < 1 ms, no SENSOR TIMEOUT | ✅ 521 µs |
| B2 | Lead off | F07 | S | `VG_FAULT="BP:leadoff@2"` | CHECK SENSOR technical alarm, no patient alarm | ✅ |
| B3 | Single-sample spike | F03 | M | `VG_FAULT="HR:spike@2"` | no alarm | ✅ |
| B4 | Implausible value | F07 | S | `VG_FAULT="SpO2:implausible@2"` | rejected as sensor fault | ✅ |
| B5 | Frozen sensor | F07 | S | `VG_FAULT="HR:stuck@4"` | SENSOR STUCK technical alarm | ✅ |
| B6 | Duplicate sensor | F05 | M | start a second HR sensor | second one rejected (EBUSY), first keeps serving | ✅ |
| B7 | Low battery | P03 | C | fuel-gauge simulation 15 % / 5 % | low / critical technical alarm | ⬜ |

### 7.3 System and real-time (C)
| TC | Title | Req | Pri | Procedure | Expected result | Status |
|---|---|---|---|---|---|---|
| C1 | CPU overload | T04, S06 | M | `vg_chaos` on all CPUs at prio 8 | alarm detection unchanged; misses ≈ 0 | ✅ |
| C2 | Wrong priority | T04 | S | sensor at prio 5 under chaos | sensor starves → SENSOR TIMEOUT (shows why priorities matter) | 🟡 |
| C3 | Alarm engine crash | S01, S02 | M | `slay vg_alarm` | restart < 1 s, sensors reconnect within 10 ms | ✅ 527 µs |
| C4 | Timer offset after a stall | T03 | C | inject a 5 ms timer delay | adaptive lead recovers within ~1 s | 🟡 |
| C5 | Slow output | S06 | M | heavy console output | no effect on ipc / alarm timing (logger thread) | ✅ |
| C6 | Message flood | T01 | C | client sends messages in a loop | engine stays responsive | ⬜ |
| C7 | Long run (soak) | T03 | S | 30 min continuous | no memory growth, miss rate < 0.1 % | ⬜ |

### 7.4 Power and configuration (D)
| TC | Title | Req | Pri | Procedure | Expected result | Status |
|---|---|---|---|---|---|---|
| D1 | Power-on | P01 | M | `start.sh on` | CRC verified → self-test passed → MONITORING < 3 s | ✅ 0.16 s |
| D2 | Corrupted config | S04 | M | change one value without re-burning, `vg_ctl on` | CONFIG ERROR, FAULT, nothing started; restore → ON | ✅ |
| D3 | Power-off during alarm | S05 | M | `vg_ctl off` while alarm active | REFUSED; `vg_ctl off -f` works | ✅ |
| D4 | Normal power-off | P02 | M | `vg_ctl off` with no alarm | sensors stop, then engine; state OFF | ✅ |
| D5 | Restart storm | S03 | S | `VG_FAULT="HR:crash@0.3"` | 5 fast crashes → FAULT, no endless restarts | ✅ |
## 8. Defects found so far

| ID | Found by | Symptom | Cause | Fix | Version | Sev |
|---|---|---|---|---|---|---|
| DEF-01 | A1 | Wake-up 400–1200 µs late | normal timers align to the 1 ms clock period | high-resolution timers | v0.3 | High |
| DEF-02 | A1 | IPC max 1–2 ms | console `printf` on the alarm path | logger thread at prio 10 | v0.4 | High |
| DEF-03 | B6 | Alarms flapping | two sensors sending for the same vital | EBUSY for a second source | v0.5 | Med |
| DEF-04 | Run 3 | Constant offset after VM stall | per-vCPU timer drift (hypothesis) | adaptive timer lead `-A` | v0.7 | Med (open: large-offset recovery) |
| DEF-05 | C3 | HR blind 190 ms after engine restart | 200 ms reconnect interval | 10 ms reconnect | v0.8.1 | Med |
| DEF-06 | B1 | HR silent 129 ms after sensor restart | dead process still held its slot | free slot on disconnect pulse | v0.8.2 | Med |
| DEF-08 | A7 | Combined-alarm line says "2 vital signs" when a 3rd joins later | message printed only when the combined alarm starts | cosmetic; print an update when the count rises | open | Low |
| DEF-07 | Deploy | `scp` "dest open failure" | running binaries cannot be overwritten | `rm` before copy in `make deploy` | v0.8.1 | Low |

## 9. Traceability (requirement → test cases)

| Requirement | Test cases | Covered |
|---|---|---|
| REQ-F01 | A1 | ✅ |
| REQ-F02 | A2, A3, A4, A5, A6, A7 | ✅ |
| REQ-F03 | A2–A4, B3 | ✅ |
| REQ-F04 | B1 (negative), Run 9 silent SpO2 | ✅ |
| REQ-F05 | B6 | ✅ |
| REQ-F06 | D1–D4 (`vg_ctl status`) | ✅ |
| REQ-F07 | B2, B4, B5 | ✅ |
| REQ-T01 | A1, C6 | ✅ |
| REQ-T02 | A2–A4, C1 | ✅ |
| REQ-T03 | A1, C4, C7 | 🟡 |
| REQ-T04 | C1, C2 | ✅ |
| REQ-S01 | B1, C3 | ✅ |
| REQ-S02 | B1, C3 | ✅ |
| REQ-S03 | D5 | ✅ |
| REQ-S04 | D2 | ✅ |
| REQ-S05 | D3 | ✅ |
| REQ-S06 | C1, C5 | ✅ |
| REQ-P01 | D1 | ✅ |
| REQ-P02 | D4 | ✅ |
| REQ-P03 | B7 | ⬜ |

## 10. Phase 2 – hardware bring-up tests (i.MX 93, planned)

| TC | Title | Procedure | Pass |
|---|---|---|---|
| H1 | Board boots QNX | flash the QNX SDP 8.0 BSP image (i.MX 93 EVK) | shell on serial console |
| H2 | Cross-build | `make ARCH=gcc_ntoaarch64le`, deploy | same logs as on QEMU |
| H3 | SPI to MAX30001 | read the chip's ID/info register | expected value, 100 reads without error |
| H4 | SPI to MAX86141 | read part ID; set LED current from config | expected value; LED current visible on scope |
| H5 | I2C bus scan | scan I2C1 | IMU, temperature, fuel gauge and EEPROM answer at their addresses |
| H6 | EEPROM config | write config + CRC at the factory step, read at boot | D1/D2 behave as in simulation |
| H7 | Interrupt latency | sensor data-ready INT → sample in the process | < 100 µs measured with GPIO toggle + scope |
| H8 | Real signals | ECG simulator / pulse-oximeter simulator on the inputs | HR and SpO2 within simulator setting ± tolerance |
| H9 | Alarm outputs | trigger each alarm | buzzer, vibration and LED patterns as specified |
| H10 | Power-key off | long press while software hung | hardware power-off via PMIC |
| H11 | Battery life | full charge, normal monitoring | ≥ estimate in the BOM power budget (≈ 21 h, rev A) |

## 11. Schedule and responsibilities

| When (JST) | Tests | Who |
|---|---|---|
| Dec 9–10 ✅ | A1–A4, B1, B6, C1, C3, C5, D1–D4 | Arnel runs; Claude analyses logs |
| Dec 11 | B2–B5 (fault injection `-J`), B7 | same |
| Dec 12 | A5–A7, C2, C7, D5 | same |
| Dec 13–14 | Regression on the release build; results into README and video | same |
| After hackathon | Phase 2 (section 10) | – |

## 12. Risks and not tested

| Item | Note |
|---|---|
| Clinical accuracy | needs real sensors and reference instruments (phase 2+) |
| Cuffless BP | trend only; needs a validation protocol (ISO 81060-2 / IEEE 1708) |
| Electrical safety, EMC | IEC 60601-1, IEC 60601-1-2 – lab tests |
| Alarm system standard | IEC 60601-1-8 alarm priorities and sounds – partially addressed |
| Software lifecycle | IEC 62304 – this plan is a starting point |
| VM timing artefacts | QEMU stalls are not representative of hardware; repeat timing tests on the board |

## 13. Test records

- Logs: `C:\SecureData_WHITE_PC\DEV\QNX\results\vitalguard-<tag>-<date>.log` (never overwritten).
- Summary and evidence: `docs/TEST-RESULTS.md`.
- Source used for each result: `C:\SecureData_WHITE_PC\DEV\QNX\versions\<version>\`.
