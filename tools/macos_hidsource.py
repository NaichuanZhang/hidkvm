#!/usr/bin/env python3
"""Count, from the Mac's own HID event system, how many events each input device produced.

  macos_hidsource.py                 # one snapshot as JSON {"<product>": count}
  macos_hidsource.py --since FILE    # the difference against a snapshot saved earlier

macOS keeps, per HID event service, an "EnqueueEventCount" in the debug state of its user
client (`ioreg`). Reading it needs no permission, unlike IOHIDManager (Input Monitoring),
so a test over SSH can prove which link the input actually arrived on: the board as a USB
device is "ESP32S3_DEV", the board over Bluetooth is "hidkvm".
"""
import argparse, json, re, subprocess, sys

SERVICE = re.compile(r"\+-o \S+\s+<class AppleUserHIDEventService")
PRODUCT = re.compile(r'"Product" = "([^"]*)"')
COUNT = re.compile(r'"EnqueueEventCount"=(\d+)')


def snapshot():
    out = subprocess.run(["ioreg", "-l", "-w0", "-r", "-c", "AppleUserHIDEventService"],
                         capture_output=True, text=True, check=True).stdout
    counts, product = {}, None
    for line in out.splitlines():
        if SERVICE.search(line):
            product = None
        m = PRODUCT.search(line)
        if m and product is None:
            product = m.group(1)
            counts.setdefault(product, 0)
        c = COUNT.search(line)
        if c and product is not None:
            counts[product] += int(c.group(1))
    return counts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--since", help="snapshot file to diff against")
    ap.add_argument("--save", help="also write this snapshot to a file")
    a = ap.parse_args()
    now = snapshot()
    if a.save:
        with open(a.save, "w") as f:
            json.dump(now, f)
    if a.since:
        before = json.load(open(a.since))
        now = {k: v - before.get(k, 0) for k, v in now.items() if v != before.get(k, 0)}
    print(json.dumps(now, sort_keys=True))


if __name__ == "__main__":
    sys.exit(main())
