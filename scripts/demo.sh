#!/bin/sh
# VitalGuard video demo (~90 s). On QNX: cd /tmp/vitalguard && ./demo.sh
cd "$(dirname "$0")" || exit 1
say() { echo; echo "##########  $*  ##########"; echo; sleep 2; }
follow() { kill $TP 2>/dev/null; tail -f "$(cat /tmp/vitalguard-current-log)" & TP=$!; }
hr_pid() { ./vg_ctl status | sed 's/.*HR sensor pid \([0-9]*\).*/\1/'; }

say "1. POWER ON - check burned-in settings (CRC-32), self-test, start monitoring"
./start.sh demo >/dev/null; follow; sleep 1
say "2. PATIENT ALARMS - confirmed by 3 samples, raised within microseconds"
sleep 7
say "3. FULL CPU LOAD - both cores 100% busy with lower-priority work"
./vg_chaos -d 8 >/dev/null 2>&1 &
sleep 7
say "4. CRASH A SENSOR (kill -9) - the watchdog restarts it"
kill -9 $(hr_pid); sleep 3
say "5. CRASH THE ALARM ENGINE - restarted, sensors reconnect"
slay vg_alarm; sleep 3
say "6. TRY TO SWITCH OFF DURING A PATIENT ALARM"
until ./vg_ctl status | grep -q 'alarms [1-9]'; do sleep 1; done
./vg_ctl off; sleep 3
say "7. HEART FAILING - HR 36, SpO2 86 %, BP 76 at the same time"
./stop.sh >/dev/null 2>&1; kill $TP
VG_FAULT="HR:brady@5,SpO2:desat@5,BP:hypo@5" ./start.sh failing >/dev/null; follow; sleep 6
say "8. SENSOR FAULTS - impossible value, lead off: CHECK SENSOR, no false alarm"
./stop.sh >/dev/null 2>&1; kill $TP
VG_FAULT="HR:implausible@5,BP:leadoff@5" ./start.sh faults >/dev/null; follow; sleep 6
say "9. SETTINGS CHANGED IN MEMORY - the device refuses to monitor"
./vg_ctl off -f; cp vitalguard.conf /tmp/vg-good.conf
sed 's/^hr_high=120/hr_high=200/' /tmp/vg-good.conf > vitalguard.conf
./vg_ctl on; sleep 2
cp /tmp/vg-good.conf vitalguard.conf; ./vg_ctl on; sleep 2
./stop.sh >/dev/null 2>&1; kill $TP 2>/dev/null
say "VitalGuard on QNX OS 8.0  -  github.com/Qui754/vitalguard-qnx"
