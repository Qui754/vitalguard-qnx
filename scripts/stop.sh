#!/bin/sh
# VitalGuard: stop every VitalGuard process and mark the end of the log.
slay -f vg_chaos vg_sensor vg_alarm >/dev/null 2>&1
if [ -f /tmp/vitalguard-current-log ]; then
    LOG=$(cat /tmp/vitalguard-current-log)
    echo "# stopped: $(date)" >> "$LOG"
    echo "VitalGuard stopped. Log: $LOG"
else
    echo "VitalGuard stopped."
fi
