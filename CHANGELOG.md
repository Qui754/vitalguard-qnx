# Changelog

All dates are JST (UTC+9). Target: QNX SDP 8.0 (GA 8.0.6), x86_64 QEMU VM built with `mkqnximage`, toolchain `qcc -Vgcc_ntox86_64` (GCC 12.2).

## [Unreleased] – next
- Investigate the constant per-sensor timer offset that appears after a VM stall (see docs/TEST-RESULTS.md, Run 3).
- Possible fixes: adaptive timer-lead compensation; pin sensors to one CPU; confirm on real hardware (Raspberry Pi 5).
- Watchdog / restart of crashed processes (high-availability demo).
- Live dashboard for the video; README results charts.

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
