#!/usr/bin/env bash
# Compile the firmware. Output: build/hidkvm.ino.merged.bin (+ app/bootloader/partitions).
set -euo pipefail
cd "$(dirname "$0")/.."
FQBN="esp32:esp32:esp32s3:USBMode=default,CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB,PSRAM=opi,FlashMode=qio"
ARDUINO_CLI="${ARDUINO_CLI:-arduino-cli}"
"$ARDUINO_CLI" compile --fqbn "$FQBN" --warnings default --output-dir build firmware/hidkvm "$@"
ls -l build/*.bin
