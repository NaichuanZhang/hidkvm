#!/usr/bin/env python3
"""Send console lines to hidkvm over its USB serial port and print the replies.

  serial_console.py [--port /dev/ttyACM0] "status" "screen 1920 1080"
Lines are read from stdin when none are given (handy for secrets: they never
appear in the process list). Needs pyserial.
"""
import argparse, sys, time
import serial


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--wait", type=float, default=1.5, help="seconds to collect each reply")
    ap.add_argument("lines", nargs="*")
    a = ap.parse_args()
    lines = a.lines or [l.rstrip("\n") for l in sys.stdin if l.strip()]
    with serial.Serial(a.port, 115200, timeout=0.1) as s:
        time.sleep(0.3)
        s.reset_input_buffer()
        for line in lines:
            s.write((line + "\n").encode())
            s.flush()
            end = time.time() + a.wait
            out = b""
            while time.time() < end:
                out += s.read(4096)
            shown = line.split(" ")[0] if line.split(" ")[0] in ("wifi-psk", "token") else line
            print(f"> {shown}")
            sys.stdout.write(out.decode("utf-8", "replace"))
            sys.stdout.flush()


if __name__ == "__main__":
    main()
