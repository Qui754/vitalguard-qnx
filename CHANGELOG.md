# Changelog

All dates are JST (UTC+9). Target: QNX SDP 8.0 (GA 8.0.6), x86_64 QEMU VM built with `mkqnximage`, toolchain `qcc -Vgcc_ntox86_64` (GCC 12.2).

## [Unreleased] – next
- Investigate the constant per-sensor timer offset that appears after a VM stall (see docs/TEST-RESULTS.md, Run 3).
- Possible fixes: adaptive timer-lead compensation; pin sensors to one CPU; confirm on real hardware (Raspberry Pi 5).
- Watchdog / restart of crashed processes (high-availability demo).
- Live dashboard for the video; README results charts.

## v0.9.0 – 2026-12-11 (fault injection and signal-quality alarms)
- **Fault injection** for testing: `VG_FAULT="HR:spike@2,SpO2:implausible@2,BP:leadoff@2" ./start.sh tag`. Kinds: spike, implausible, leadoff, stuck, silent, brady, desat, hypo, crash. Read from the environment, so sensors started (and restarted) by the supervisor inherit it; the log header records it.
- **CHECK SENSOR technical alarm** in the alarm engine: lead-off flag, physically impossible value (HR 20–250, SpO2 50–100 %, BP 40–260), or a value frozen for 5 s. Bad samples are not judged against patient limits, so a sensor fault cannot raise a false patient alarm.
- **Combined high-priority alarm** when 2 or more vital signs are in alarm at the same time.
- Message `vg_vital_msg_t` gains a `flags` field (`VG_FLAG_LEADOFF`). Report column shows CHECK for a sensor in technical alarm.

## v0.8.4 – 2026-12-10 22:45 (documents only, no code change)
- `docs/TEST-PLAN.md` (VG-TP-001 rev A): requirements with IDs, approach, environment, entry/exit criteria, 33 test cases, defect log, traceability matrix, hardware bring-up tests.
- `docs/hardware/VitalGuard-BOM-revA.xlsx`: 27 lines with reference designators, manufacturer part numbers, prototype and 1k prices (quoted vs estimated), power budget and battery life, price sources.
- `docs/hardware/VitalGuard-Block-Diagrams-revA.pdf` (+ SVG/PNG): hardware and software block diagrams.
- `HARDWARE-BOM.md` links to them.
- Editable Word (.docx) copies of every document: test plan, test scenarios, test results, hardware BOM, block diagrams (drawings as SVG – in Word 365 right-click → Convert to Shape to edit), project plan, submission checklist and user-manual pages.

## v0.8.3 – 2026-12-10 22:05
- Saving never overwrites anything on the PC (the user's rule: old files may hold evidence for problems not yet found):
  - `make logs`: new log → copied; identical → left alone; same name but different → saved beside it as `<name>_copy-<date>.log`.
  - `make snapshot`: if `versions/<version>` already exists and differs, the new copy goes to `versions/<version>-<date>`.
  - `make backup`: always a new time-stamped file; refuses to replace one.
  - `scp -p` keeps the target's file times.
- Verified the v0.8.2 fix (Run 8, test B1): killed HR sensor's slot freed at once, restarted in 521 µs, no SENSOR TIMEOUT.

## v0.8.2 – 2026-12-10 21:55
- vg_alarm: frees a sensor's slot the moment its process dies (QNX `_PULSE_CODE_DISCONNECT`, matched by `scoid`), so a watchdog-restarted sensor is accepted at once (test B1: HR was silent 129 ms while the dead process still held the slot).
- Saving to the PC disk is the primary home (GitHub is an extra copy):
  - `make logs` – run logs from the target → `QNX\results` (logs are no longer committed; `results/` and `*.log` in .gitignore).
  - `make snapshot` – source as it is now → `QNX\versions\<version>` (version from `VERSION.txt`).
  - `make backup` – whole repo incl. git history → `QNX\backups\vitalguard-<date>.tar.gz`.
  - `make save` – all three; run it at the end of every session.

## v0.8.1 – 2026-12-10 21:45
- vg_sensor: reconnects to a restarted alarm engine every 10 ms (was 200 ms; HR was blind ~190 ms in test C3).
- vg_supervisor: status query retries once after an engine restart; `make deploy` removes old binaries first (a running binary cannot be overwritten); config path buffer reduced (compiler warning).

## v0.8 – 2026-12-10 21:20 – power, configuration and watchdog
- **New `vg_supervisor`** (power manager, init and watchdog). States OFF → BOOTING → SELF-TEST → MONITORING → SHUTTING-DOWN, plus FAULT.
  - Boot loads the **burned configuration** and verifies its **CRC-32**; a corrupted or unburned config → FAULT, nothing starts.
  - Starts the alarm engine, waits for its name, starts the three sensors with their **front-end register settings** from the config, then a **self-test** (all sensors must report within 3 s).
  - **Watchdog**: SIGCHLD → pulse → `waitpid` → `posix_spawn`; logs the restart time. Five fast crashes of one process → FAULT (no restart storm).
  - **Safe power-off**: refused while a patient alarm is active unless forced; sensors stop first, alarm engine last.
  - Factory burn: `vg_supervisor -w -c vitalguard.conf` writes the CRC (`make deploy` does it).
- **New `vg_ctl`** (the power button): `vg_ctl on | off [-f] | status`.
- **New `config/vitalguard.conf`**: device id, alarm limits, debounce, priorities, period, adaptive lead, sensor register settings.
- vg_alarm: alarm limits from options (`-H -h -O -B -b`); **alarm debounce** `-n` (default 3 consecutive samples to start and to clear an alarm); `VG_MSG_STATUS` query for the supervisor.
- vg_sensor: `-R` prints the front-end register settings at initialisation.
- start.sh / stop.sh now power the device on and off through the supervisor.

## v0.7 – 2026-12-10 21:10
- vg_sensor `-c <cpu>`: pin the sensor to one CPU (`ThreadCtl(_NTO_TCTL_RUNMASK)`), to test whether the timer offset is per-CPU.
- vg_sensor `-A`: **adaptive timer lead**. Each sample measures how late the timer fired (signed) and nudges a lead value (1/8 step, target 20 µs late, clamped to period − 1 ms); the timer is armed `lead` before the due time. Cancels a steady timer offset. Starvation samples (late > one period) are ignored.
- Message field `reserved` → `lead_us`; the alarm report shows each sensor's lead.
- start.sh: optional second argument passes options to all sensors (`./start.sh pinned "-c 1"`, `./start.sh adaptive "-A"`).

## v0.6 – 2026-12-09 20:10
- vg_sensor: high-resolution timer is now re-armed as a **one-shot absolute timer for every sample** (was periodic), so each sample's due time is exact and the schedule re-aligns to the 10 ms grid after a hiccup.
- scripts/start.sh: logs are named `/tmp/vitalguard-<tag>-YYYYMMDD-HHMMSS.log`, with a header (tag, start time, `uname -a`); `stop.sh` appends the stop time.

## v0.5 – 2026-12-09 20:03
- vg_alarm: **one live sensor per type**. A second sensor of the same type gets `MsgError(EBUSY)` while the first is alive (found when duplicate sensors interleaved readings and caused thousands of false alarm on/off flips).
- vg_sensor: on EBUSY, retries for up to 1 s, then exits with "another <type> sensor is already running".
- New `scripts/start.sh` and `scripts/stop.sh`; `make deploy` copies them to the target.

## v0.4 – 2026-12-09 19:55
- vg_alarm: all output moved to a **low-priority logger thread** (priority 10) fed by a ring buffer. The alarm path never blocks on console I/O. (Before: printing reports to the slow serial console stalled the engine and pushed IPC max to 1–2 ms.)

## v0.3 – 2026-12-09 19:40
- vg_sensor: switched from `clock_nanosleep()` to a **QNX high-resolution timer** (`timer_create` + `TIMER_TOLERANCE`, ability `PROCMGR_AID_HIGH_RESOLUTION_TIMER`) delivering a **pulse** to a private channel. `-L` keeps the old sleep for comparison.
- vg_alarm: removed the `-c` clock-period option: QNX 8 is tickless and `ClockPeriod()` can no longer set the period (returns ENOTSUP). It now only reports the period.
- Fixed a signed/unsigned compare warning (`info.msglen`).

## v0.2 – 2026-12-09 18:50
- vg_alarm: latency split into **wake** (scheduler + timer), **ipc** (MsgSend→MsgReceive) and **e2e**, average and max per 2 s report.
- Report header suppressed until a sensor connects.
- vg_sensor: "waiting for alarm engine" printed once, quiet 200 ms retries.

## v0.1 – 2026-12-09 18:35
- First working system on QNX 8.0 in QEMU.
- vg_alarm: message-passing server (`name_attach`, `MsgReceive`, `MsgReply`), threshold alarms, end-to-end latency, 100 ms timer **pulse** for stale-sensor detection and 2 s reports.
- vg_sensor: simulated HR / SpO2 / BP at 100 Hz, `MsgSend`, abnormal episode every 20 s.
- vg_chaos: CPU load generator (one FIFO spinner per CPU, default priority 8, 30 s).
- Makefile (`make`, `make deploy`), MIT license.

## Setup – 2026-12-04/05
- QNX SDP 8.0 installed in WSL2 Ubuntu 24.04, QEMU + KVM, first `hello` cross-compiled and run on target. Full guide: `../docs/SETUP-GUIDE.md`.
