#!/bin/sh
# VitalGuard: power on (starts the supervisor, which boots everything from the burned config).
# Usage: [VG_FAULT="HR:stuck@6,..."] ./start.sh [tag]        Log: /tmp/vitalguard-<tag>-YYYYMMDD-HHMMSS.log
cd "$(dirname "$0")" || exit 1
TAG=${1:-run}
STAMP=$(date +%Y%m%d-%H%M%S)
LOG=/tmp/vitalguard-$TAG-$STAMP.log

slay -f vg_supervisor vg_chaos vg_sensor vg_alarm >/dev/null 2>&1   # clean slate
sleep 1

{
    echo "# VitalGuard log   tag: $TAG   started: $(date)"
    echo "# $(uname -a)"
    echo "# fault injection: ${VG_FAULT:-none}"
} > "$LOG"
./vg_supervisor -c ./vitalguard.conf >> "$LOG" 2>&1 &
sleep 3

echo "$LOG" > /tmp/vitalguard-current-log
./vg_ctl status
echo "Log: $LOG"
echo "  watch : tail -f $LOG     power: ./vg_ctl on | off [-f] | status"
echo "  load  : ./vg_chaos -d 20  stop : ./stop.sh"
