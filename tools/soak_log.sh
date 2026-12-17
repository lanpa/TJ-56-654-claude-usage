#!/bin/sh
# Soak test without serial wires: sample http://<ip>/stats every N seconds.
# Usage: tools/soak_log.sh <device-ip> <interval-s> <duration-s> [logfile]
# Keeps the Mac awake (caffeinate) for the duration. Summarise with tools/soak_report.py.
IP=${1:?ip}; EVERY=${2:-60}; DUR=${3:-3600}
cd "$(dirname "$0")/.."
LOG=${4:-logs/soak-$(date +%Y%m%d-%H%M).log}
echo "# soak $IP every ${EVERY}s for ${DUR}s, started $(date '+%F %T')" > "$LOG"
echo "$LOG"
end=$(( $(date +%s) + DUR ))
caffeinate -i -w $$ &
while [ "$(date +%s)" -lt "$end" ]; do
  t0=$(date +%s)
  r=$(curl -s -m 10 "http://$IP/stats") || r=""
  echo "$(date '+%F %T') ${r:-NO_RESPONSE}" >> "$LOG"
  sleep $(( EVERY - ($(date +%s) - t0) > 0 ? EVERY - ($(date +%s) - t0) : 1 ))
done
echo "# done $(date '+%F %T')" >> "$LOG"
