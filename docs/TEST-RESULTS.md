# VitalGuard test results

Environment: QNX 8.0 (kernel 2026/10/30, GA 8.0.6 packages) in a QEMU x86_64 VM with KVM, **2 vCPUs**, on Windows 11 / WSL2 Ubuntu 24.04. Sensors at 100 Hz (10 ms period), priority 40 FIFO; alarm engine priority 50 FIFO; deadline 1000 µs end-to-end. Raw logs: `../../results/`.

Terms: **wake** = how late a sensor woke vs. its schedule; **ipc** = MsgSend → MsgReceive; **e2e** = wake + ipc; **miss** = samples with e2e > 1000 µs (per 2 s report, 200 samples per sensor).

## Summary

| Version / condition | wake avg | ipc avg | misses per 2 s |
|---|---|---|---|
| v0.1 normal `clock_nanosleep` (1 ms-aligned) | 400–1200 µs | (not split) | 60–200 |
| v0.2 split metrics, same timer | 380–790 µs | **12–19 µs** | 0–14 |
| v0.3 high-resolution timer | 180–270 µs | 14–28 µs | 0–3 |
| v0.4 + logger thread | 180–230 µs | 11–18 µs | 0–1 |
| v0.6 (Run 3, first 44 s) | 200–370 µs | 8–39 µs | 0–3 |
| Under full CPU load (`vg_chaos`, both CPUs 100 % at prio 8) | **~50 µs** (BP, Run 2) | 7–9 µs | 0 |
| v0.7 all sensors pinned to CPU 1 (Run 4, 174 s) | 120–330 µs | 1–20 µs | 0–2 |
| **v0.7 adaptive timer lead `-A` (Run 5)** | **40–73 µs** | 9–33 µs | 0–1 |

**Every simulated episode was detected in every run** (HR 133–137 bpm, SpO2 86 %, BP 187–193 mmHg), typically 100–300 µs after the sample, including under full CPU load.

## Findings

1. **QNX message passing is fast**: ipc averages ~10–20 µs inside a VM.
2. **Timers dominate latency.** QNX 8 is tickless; normal timers align to the 1 ms clock period. High-resolution timers cut wake latency roughly 2–4×. `ClockPeriod()` can no longer set the period in QNX 8.
3. **Priorities work**: a low-priority CPU hog on every CPU did not delay the priority-40/50 alarm path. Latency even improved under load, because busy vCPUs are not halted by QEMU and wake faster.
4. **Never do slow I/O on the real-time path**: printing to the serial console from the engine pushed ipc max to 1–2 ms; a priority-10 logger thread fixed it.
5. **Robustness**: duplicate sensors of one type interleaved readings and caused false alarm flapping; the engine now rejects them (EBUSY).

## Open issue: constant timer offset after a VM stall (Run 3)

`vitalguard-chaos-20261209-121245.log`: for 44 s all three sensors were healthy (wake ~200–370 µs, 0–3 misses). At ~45 s and ~79 s all three sensors stalled at once for 12–43 ms. After each stall every sensor kept waking a **constant** amount late, different per sensor (HR ~7.3 ms; SpO2 and BP ~1.6 ms, then ~3.2 ms after the second stall), with very small jitter. Alarms were still detected, but late.

The v0.6 one-shot absolute re-arm did **not** remove it, so the earlier hypothesis (periodic-timer phase drift) was wrong. Current hypothesis: a VM artifact. QNX 8 uses per-core timers; after the VM is descheduled by the host, a vCPU's virtual timer and the guest's monotonic clock appear to drift apart by a fixed amount, different per vCPU. To confirm: (a) run on real hardware (Raspberry Pi 5), (b) pin all sensors to one CPU and compare, (c) add adaptive lead compensation and check if the offset disappears.

## Run 4 and 5 (v0.7, 2026-12-10)

**Run 4 – pinned** (`vitalguard-pinned-20261210-120337.log`, all sensors on CPU 1, 174 s, chaos twice): no stall and no offset occurred, so it neither confirms nor rules out the per-CPU hypothesis. Wake 120–330 µs, 0–2 misses per 2 s; under chaos wake fell to ~40–50 µs (busy vCPUs are not halted). All 26 episodes detected.

**Run 5 – adaptive lead** (`vitalguard-adaptive-20261210-120718.log`, 32 s): each sensor learned a lead of ~140–460 µs within the first report. Average wake fell from ~150–300 µs to **40–73 µs**, alarms were detected **1–64 µs after the sample** (before: 90–280 µs), misses 0–1 per 2 s. The VM's steady timer overhead is itself an offset, and the compensator removes it.

Still open: no stall happened in either run, so recovery from the large post-stall offset (Run 3) is not yet shown. Planned: a fault-injection option that delays the timer on purpose, to show the compensator absorbing a multi-millisecond offset.

## Run 6 – power, configuration and watchdog (v0.8, 2026-12-10)
`vitalguard-power-20261210-123152.log`

| ID | Scenario | Result | Evidence |
|---|---|---|---|
| D1 | Power-on | PASS | CRC verified → sensors initialised with register settings → self-test passed → MONITORING in **0.16 s** |
| C3 | Alarm-engine crash (`slay vg_alarm`) | PASS | Watchdog restarted it in **527 µs**; sensors reconnected (HR blind ~190 ms → fixed in v0.8.1) |
| D3 | Power-off during an alarm | PASS | `power-off REFUSED: patient alarm active (mask 2)` during the SpO2 alarm |
| D4 | Forced off / on | PASS | Stop order BP → SpO2 → HR → engine; back to MONITORING in 0.15 s |
| D2 | Tampered config (`hr_high` 120 → 200) | PASS | `CRC mismatch (stored 38BC3C90, computed FA064E6C)` → FAULT, nothing started; restored → ON |
| B3 | Debounce | working | All alarms `confirmed by 3 samples`; no false alarms in 170 s |
| B1 | Sensor crash (`kill -9` HR, Run 7) | PASS | Restarted in **983 µs**; HR silent 129 ms because the dead process still held its slot → fixed in v0.8.2 |
| B1 | Sensor crash again (Run 8, v0.8.2) | **PASS** | `HR sensor disconnected (pid 2695190), slot freed` at 3.07 s → restarted in **521 µs** → taken over at 3.08 s; **no SENSOR TIMEOUT**, HR n=200 in the next report |
| C3 | Alarm-engine crash again (Run 7, v0.8.1) | PASS | Restarted in **787 µs**; with 10 ms reconnect all sensors back with no visible gap (HR n=199 next report) |

With `-A` on by default, wake averaged **32–67 µs**, ipc 9–18 µs, 0–1 misses per 2 s across the run.


## Runs 9–11 – fault injection, patient scenarios, restart storm (v0.9.0, 2026-12-11)

| Test | What was injected (`VG_FAULT`) | Result | Evidence from the log |
|---|---|---|---|
| B3 | `HR:spike@2` – one sample HR 180 | **PASS** | No alarm: debounce needs 3 samples |
| B4 | `SpO2:implausible@2` – SpO2 120 % for 1 s | **PASS** | `!!! CHECK SENSOR SpO2: implausible value (value 120)` at 2.06 s; `signal OK again` at 3.06 s; no patient alarm |
| B2 | `BP:leadoff@2` – lead-off flag for 3 s | **PASS** | `!!! CHECK SENSOR BP: lead off / poor contact` at 2.06 s; report shows `CHECK`; OK again at 5.06 s |
| B5 | `HR:stuck@4` – value frozen 8 s | **PASS** | `!!! CHECK SENSOR HR: value frozen for 5 s (value 78)` at 9.05 s (exactly 5 s); OK again at 12.06 s |
| F04 | `SpO2:silent@8` – no samples for 2 s | **PASS** | `!!! SENSOR TIMEOUT SpO2 silent for 147 ms` at 8.20 s; `back online` at 10.06 s |
| A5 | `HR:brady@2` – HR 36 | **PASS** | `*** ALARM HR = 36 bpm (confirmed by 3 samples, 14 us after the last)` |
| A6 | `BP:hypo@2` – BP 76 | **PASS** | `*** ALARM BP = 76 mmHg` |
| A7 | all three at once ("heart failing") | **PASS** | `*** HIGH PRIORITY: 2 vital signs in alarm at once ( HR SpO2 ) - call for help`, then BP joins; cleared at 5.08 s (cosmetic DEF-08: count not updated to 3) |
| D5 | `HR:crash@0.3` – sensor crashes 0.3 s after every start | **PASS** | Restarted 5 times (789–1256 µs each), 6th crash → `HR sensor keeps crashing, not restarting` → `state MONITORING -> FAULT` at 1.99 s |

**Finding (good):** in FAULT the device keeps monitoring with the healthy sensors: HR is reported as `SENSOR TIMEOUT`/`STALE`, and the SpO2 alarm at 5.08 s was still detected in 156 µs. One broken sensor does not blind the others.

Logs: `vitalguard-faults-20261211-134513.log`, `vitalguard-failing-20261211-134531.log`, `vitalguard-storm-20261211-134541.log`.

## Runs
- Run 1: `runA.log` (v0.5 build; duplicate sensors from a previous run still alive; shows the problem v0.5 fixed).
- Run 2: v0.4, high-res timer + logger, chaos load around 34–52 s.
- Run 3: `vitalguard-chaos-20261209-121245.log` (v0.6).
- Run 4: `vitalguard-pinned-20261210-120337.log` (v0.7, `-c 1`).
- Run 5: `vitalguard-adaptive-20261210-120718.log` (v0.7, `-A`).
- Run 6: `vitalguard-power-20261210-123152.log` (v0.8).
- Run 7: `vitalguard-crash-20261210-123846.log` (v0.8.1).
- Run 8: `vitalguard-crash2-20261210-125745.log` (v0.8.2) – B1 verified; power-off also shows every slot freed in order.
