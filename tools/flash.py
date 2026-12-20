#!/usr/bin/env python3
"""Flash hidkvm over USB without touching the board.

Run on the computer the board is plugged into. Steps:
  1. find the board (running hidkvm, or already in the ROM bootloader)
  2. if running hidkvm: open its serial port at 1200 baud -> it reboots into the bootloader
  3. wait for the ROM's "USB JTAG/serial debug unit" port
  4. esptool write-flash, then a watchdog reset back into the app (an RTS reset
     re-enters the bootloader after a software-requested download boot)

  flash.py build/hidkvm.ino.bin            # app only (fast, keeps settings)
  flash.py --merged build/hidkvm.ino.merged.bin   # whole flash image at 0x0
If nothing works: hold BOOT, tap PWR (or replug USB), release BOOT, then re-run.
Needs pyserial and esptool (pip install esptool).
"""
import argparse, shutil, subprocess, sys, time
import serial
from serial.tools import list_ports

ESPRESSIF_VID = 0x303A
ROM_PRODUCT = "USB JTAG/serial debug unit"


def ports():
    try:  # pyserial can trip over sysfs while the device re-enumerates
        return [p for p in list_ports.comports() if p.vid == ESPRESSIF_VID]
    except (TypeError, ValueError, OSError):
        return []


def is_rom(p):
    return ROM_PRODUCT.lower() in (p.product or p.description or "").lower()


def wait_for(pred, timeout, what):
    end = time.time() + timeout
    while time.time() < end:
        for p in ports():
            if pred(p):
                return p
        time.sleep(0.25)
    sys.exit(f"timed out after {timeout}s waiting for {what}")


def esptool_cmd():
    for name in ("esptool", "esptool.py"):
        path = shutil.which(name)
        if path:
            return [path]
    return [sys.executable, "-m", "esptool"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image")
    ap.add_argument("--merged", action="store_true", help="image is a full flash image for offset 0x0")
    ap.add_argument("--baud", default="921600")
    a = ap.parse_args()

    found = ports()
    if not found:
        sys.exit("no Espressif USB device found")
    rom = next((p for p in found if is_rom(p)), None)
    if rom is None:
        app = found[0]
        print(f"board running on {app.device} ({app.product}); asking it to enter the bootloader")
        try:
            s = serial.Serial(app.device, 1200)
            time.sleep(0.2)
            s.close()
        except Exception:  # macOS raises OSError or termios.error as the port vanishes
            pass  # the port can vanish while closing; that is the reboot
        rom = wait_for(is_rom, 15, "the ROM bootloader port")
    print(f"bootloader on {rom.device}")
    time.sleep(0.5)
    offset = "0x0" if a.merged else "0x10000"
    tool = esptool_cmd()
    v = subprocess.run(tool + ["version"], capture_output=True, text=True).stdout.strip().splitlines()
    # esptool 5 spells options with dashes; 4.x only accepts underscores
    dash = (lambda s: s) if v and not v[-1].startswith(("2.", "3.", "4.")) else (lambda s: s.replace("-", "_"))
    cmd = tool + ["--chip", "esp32s3", "--port", rom.device, "-b", a.baud,
                  "--before", dash("no-reset"), "--after", dash("watchdog-reset"),
                  dash("write-flash"), "-z", offset, a.image]
    print(" ".join(cmd))
    r = subprocess.run(cmd)
    if r.returncode:
        sys.exit(f"esptool failed ({r.returncode})")
    app = wait_for(lambda p: not is_rom(p), 30, "hidkvm to come back up")
    print(f"hidkvm running on {app.device}")


if __name__ == "__main__":
    main()
