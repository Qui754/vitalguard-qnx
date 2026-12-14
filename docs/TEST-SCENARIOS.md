# VitalGuard robustness test scenarios

Each scenario lists what we inject, what VitalGuard must do (pass criteria), and its status in the simulation.
Status: ✅ done and tested · 🟡 partly · ⬜ to build.

## A. Patient (physiological) scenarios
| ID | Scenario | Inject | Expected | Status |
|---|---|---|---|---|
| A1 | Normal baseline | HR 65–80, SpO2 96–98, BP 115–125 | No alarms, misses ≈ 0 | ✅ |
| A2 | Tachycardia (stress) | HR 133–137 for 2 s | `ALARM HR` within < 1 ms of sample, clears when normal | ✅ |
| A3 | Desaturation | SpO2 86 % | `ALARM SpO2` | ✅ |
| A4 | Hypertensive episode | BP 187–193 | `ALARM BP` | ✅ |
| A5 | Bradycardia | HR 35–38 | `ALARM HR` (low) | ✅ Run 10: `ALARM HR = 36 bpm` |
| A6 | Hypotension | BP 75–78 | `ALARM BP` (low) | ✅ Run 10: `ALARM BP = 76 mmHg` |
| A7 | "Heart failing" (combined) | HR 38 + SpO2 86 + BP 78 | All three alarms + **high-priority combined alarm** | ✅ Run 10: 3 alarms + `HIGH PRIORITY` |
## B. Sensor / signal faults (technical alarms)
| ID | Scenario | Inject | Expected | Status |
|---|---|---|---|---|
| B1 | Sensor process dies | `kill -9` one sensor | Watchdog restarts it; `back online` | ✅ restarted in 521 µs, no sensor timeout (Run 8, v0.8.2) |
| B2 | Electrode/lead off | sensor sends "lead-off" flag | `CHECK SENSOR` technical alarm, **not** a patient alarm | ✅ Run 9: CHECK SENSOR, no patient alarm |
| B3 | Motion artifact (single spikes) | 1-sample outliers (e.g. HR 200 for 10 ms) | **No false alarm** (alarm needs N consecutive samples) | ✅ Run 9: spike HR 180 → no alarm |
| B4 | Implausible value | HR 300, SpO2 120 % | Rejected as sensor fault | ✅ Run 9: SpO2 120 % → CHECK SENSOR |
| B5 | Frozen sensor | same value for > 5 s | `SENSOR STUCK` technical alarm | ✅ Run 9: CHECK SENSOR after 5 s (value frozen) |
| B6 | Duplicate sensor | second `vg_sensor -t hr` | Rejected (EBUSY), first keeps serving | ✅ |
| B7 | Low battery | fuel-gauge sim 15 % / 5 % | Low / critical battery technical alarm | ⬜ |

## C. System / real-time faults
| ID | Scenario | Inject | Expected | Status |
|---|---|---|---|---|
| C1 | CPU overload | `vg_chaos` all CPUs at prio 8 | Alarm latency unchanged, misses ≈ 0 | ✅ |
| C2 | Priority mistake | sensor at prio 5 under chaos | Sensor starves → `SENSOR TIMEOUT` (shows why priorities matter) | 🟡 run once and record |
| C3 | Alarm engine crash | `slay vg_alarm` | Sensors reconnect; **watchdog restarts engine** in < 1 s | ✅ restarted in 527 µs (Run 6) |
| C4 | Timer offset / VM stall | fault injection: delay timer 5 ms | Adaptive lead absorbs it within ~1 s | 🟡 `-A` done; injection ⬜ |
| C5 | Slow I/O on alarm path | slow console | No effect on alarm path (logger thread) | ✅ |
| C6 | Misbehaving client | client floods messages | Engine stays responsive (rate check) | ⬜ |

## D. Power and configuration (v0.8)
| ID | Scenario | Inject | Expected | Status |
|---|---|---|---|---|
| D1 | Normal power-on | `start.sh` / `vg_ctl on` | Config CRC OK → self-test passed → MONITORING | ✅ 0.16 s (Run 6) |
| D2 | Corrupted config | change one value in `vitalguard.conf` without re-burning | Boot refused: CONFIG ERROR, state FAULT, nothing starts | ✅ (Run 6) |
| D3 | Power-off during an alarm | `vg_ctl off` while an alarm is active | REFUSED; `vg_ctl off -f` works | ✅ (Run 6) |
| D4 | Normal power-off | `vg_ctl off` with no alarm | Sensors stop, then alarm engine; state OFF | ✅ forced off/on (Run 6) |
| D5 | Restart storm | a process that keeps crashing | After 5 fast crashes → FAULT, no endless restarts | ✅ Run 11: 6 crashes → FAULT, no more restarts |
## Run plan
Each scenario runs with `start.sh <tag>` so it produces a timestamped log in `results/`, and the result goes into `docs/TEST-RESULTS.md`.
