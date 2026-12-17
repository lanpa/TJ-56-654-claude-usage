#!/bin/sh
# Over-the-air update. The raw image (~530 KB) is too big for OTA on 1 MB flash,
# so this uploads a gzip image (~385 KB); the ESP8266 bootloader unpacks it.
# Usage: tools/ota_upload.sh <device-ip>
set -e
IP=${1:?usage: tools/ota_upload.sh <device-ip>}
cd "$(dirname "$0")/.."
PIO=$(command -v pio || echo ~/.local/bin/pio)
"$PIO" run -e esp01_1m
BIN=.pio/build/esp01_1m/firmware.bin
gzip -9 -k -f "$BIN"
# OTA password: from .env, else from include/secrets.h
PASS=$(python3 -I -c 'import re,sys
for l in open(sys.argv[1]):
    m = re.match(r"\s*(?:export\s+)?OTA_PASSWORD\s*=\s*(.*)", l)
    if m:
        v = m.group(1).strip()
        print(v[1:-1] if len(v) > 1 and v[0] == v[-1] and v[0] in "\"\x27" else re.split(r"\s+#", v)[0]); break' .env 2>/dev/null || true)
[ -n "$PASS" ] || PASS=$(sed -nE 's/^[[:space:]]*#define[[:space:]]+OTA_PASSWORD[[:space:]]+"(.*)".*/\1/p' include/secrets.h)
python3 ~/.platformio/packages/framework-arduinoespressif8266/tools/espota.py -i "$IP" -a "$PASS" -f "$BIN.gz"
