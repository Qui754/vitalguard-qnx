#!/bin/sh
# VitalGuard: power off (forced) and stop the supervisor; marks the end of the log.
cd "$(dirname "$0")" || exit 1
./vg_ctl off -f 2>/dev/null
slay -f vg_chaos vg_supervisor vg_sensor vg_alarm >/dev/null 2>&1
if [ -f /tmp/vitalguard-current-log ]; then
    LOG=$(cat /tmp/vitalguard-current-log)
    echo "# stopped: $(date)" >> "$LOG"
    rm -f /tmp/vitalguard-current-log
    echo "VitalGuard stopped. Log: $LOG"
else
    echo "VitalGuard stopped."
fi
