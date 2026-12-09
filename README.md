# VitalGuard – a real-time patient-vitals monitor on QNX 8.0

VitalGuard watches heart rate, blood-oxygen (SpO2) and blood pressure and raises an alarm within microseconds when a value leaves the safe range, even when the CPUs are fully loaded by other work. It is built to show *why* a medical monitor needs a real-time OS: fixed priorities, fast message passing, precise timers and isolation between processes.

> Prototype for the QNX Global Hackathon 2026, category **Robotics & Medical**. Sensor data is simulated. **Not a medical device.**

## Architecture

```
 vg_sensor HR   ─┐  MsgSend (100 Hz)          ┌─ logger thread (prio 10) → console / log
 vg_sensor SpO2 ─┼──────────────────────►  vg_alarm (prio 50, FIFO)
 vg_sensor BP   ─┘  prio 40 FIFO,            ├─ threshold alarms, latency stats
                    high-res timer pulse     └─ 100 ms timer pulse → stale-sensor check, reports
 vg_chaos: busy threads on every CPU at prio 8 (simulated UI/logging/network load)
```

## QNX features used (where to find them)
| Feature | Where |
|---|---|
| Named message-passing server: `name_attach`, `MsgReceive`, `MsgReply`, `MsgError` | `src/vg_alarm.c` main loop |
| Client: `name_open`, `MsgSend` (+ reconnect) | `src/vg_sensor.c` |
| Pulses from timers: `SIGEV_PULSE_INIT`, `timer_create`, `MsgReceivePulse` | both |
| High-resolution timers: `TIMER_TOLERANCE`, `procmgr_ability(PROCMGR_AID_HIGH_RESOLUTION_TIMER)` | `src/vg_sensor.c` `start_hires_timer()` |
| FIFO priorities, priority inheritance (server, mutexes) | all |
| `ClockCycles()` / `SYSPAGE_ENTRY(qtime)` for µs timing | `src/vg_alarm.c` |
| Disconnect pulses, `_IO_CONNECT` handling | `src/vg_alarm.c` |

## Build and run
Requirements: QNX SDP 8.0 (free QNX Everywhere license), a QNX 8.0 x86_64 target (QEMU via `mkqnximage`, tested). Host setup: `../docs/SETUP-GUIDE.md`.

```bash
source ~/qnx800/qnxsdp-env.sh
make                                   # qcc -Vgcc_ntox86_64 (GCC 12.2)
make deploy TARGET_IP=<vm ip>          # copies binaries + scripts to /tmp/vitalguard
```
On the target:
```sh
/tmp/vitalguard/start.sh demo          # log: /tmp/vitalguard-demo-<date>.log
/tmp/vitalguard/vg_chaos -d 20         # full CPU load at low priority
/tmp/vitalguard/stop.sh
```

## Results so far
See `docs/TEST-RESULTS.md`. In short: QNX message passing ~10–20 µs; high-resolution timers cut wake latency 2–4×; a CPU hog on every CPU did not delay the alarms; every simulated episode was caught.

## Credits
Built by Arnel Perez Posadas with AI-assisted development (Claude; Codex as reviewer). MIT License.
