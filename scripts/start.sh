#!/bin/sh
# VitalGuard: (re)start the alarm engine and the three sensors.
# Usage: ./start.sh [tag]
#   Log: /tmp/vitalguard-<tag>-YYYYMMDD-HHMMSS.log   (tag defaults to "run")
cd "$(dirname "$0")" || exit 1
TAG=${1:-run}
STAMP=$(date +%Y%m%d-%H%M%S)
LOG=/tmp/vitalguard-$TAG-$STAMP.log

slay -f vg_chaos vg_sensor vg_alarm >/dev/null 2>&1   # clean slate
sleep 1

{
    echo "# VitalGuard log   tag: $TAG   started: $(date)"
    echo "# $(uname -a)"
} > "$LOG"

./vg_alarm >> "$LOG" 2>&1 &
sleep 1
./vg_sensor -t hr   >> "$LOG" 2>&1 &
./vg_sensor -t spo2 >> "$LOG" 2>&1 &
./vg_sensor -t bp   >> "$LOG" 2>&1 &
sleep 1

echo "$LOG" > /tmp/vitalguard-current-log
echo "VitalGuard running. Log: $LOG"
echo "  watch : tail -f $LOG   (Ctrl+C stops watching only)"
echo "  load  : ./vg_chaos -d 20"
echo "  stop  : ./stop.sh"
