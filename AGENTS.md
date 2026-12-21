Shortest distance is a straight line.

# AGENTS.md

Guidance for AI agents (and humans) working on this repo, and for agents that
*use* a hidkvm board to drive a computer.

## Principles

- Do the direct thing. Fewest moving parts, fewest layers, fewest files touched.
- No speculative features. OTA and multi-board are later.
- Every behaviour change comes with a test: host unit test for `src/core`, and a
  case in `tools/hil_test.py` when it touches real USB.
- Secrets (Wi-Fi password, API token) never go into source, build flags, logs or
  the screen. They are set over USB serial and live only in the board's NVS.

## Layout

| Path | What |
|---|---|
| `firmware/hidkvm/hidkvm.ino` | entry point: globals, `setup()`, `loop()` |
| `firmware/hidkvm/config.h` | board pins and constants (Waveshare ESP32-S3-Touch-AMOLED-1.43C) |
| `firmware/hidkvm/src/core/` | pure C++, no Arduino: key tables, JSON command parsing, executor, utils |
| `firmware/hidkvm/src/usb_hid.*` | TinyUSB HID devices (boot keyboard, relative mouse, absolute pointer) |
| `firmware/hidkvm/src/net.*` | Wi-Fi, mDNS, HTTP API |
| `firmware/hidkvm/src/ui.*` | round debug screen, touch, BOOT button |
| `firmware/hidkvm/src/console.*` | USB serial console (provisioning) |
| `test/` | host unit tests for `src/core` (`make -C test`) |
| `tools/` | `hidkvm.py` client, `flash.py`, `serial_console.py`, `hil_test.py` |

## Build, flash, test

```sh
make -C test                              # unit tests, any machine with g++
./scripts/build.sh                        # needs arduino-cli + esp32 core 3.x/4.x, see README
python3 tools/flash.py build/hidkvm.ino.bin   # on the machine the board is plugged into
sudo HIDKVM_HOST=... HIDKVM_TOKEN=... python3 tools/hil_test.py --flashmode   # Linux target
HIDKVM_HOST=... /usr/bin/python3 tools/hil_macos.py                          # on a Mac target
```

`hil_test.py` grabs the board's input devices exclusively, so keystrokes never
reach the desktop. Run it before every merge that changes firmware.

## Rules that bit us (keep them)

- `auth off` removes the token, never the browser guard: a web page on the LAN must
  not be able to type. Requests with an `Origin` header or a foreign `Host` get 403.

- The first `USBHID` object constructed sets the interface protocol. The
  keyboard must be constructed first (all HID objects live in `usb_hid.cpp`).
- The absolute pointer reports position only. Buttons and wheel go through the
  relative mouse; Linux drops buttons declared in a second pointer collection.
- In boot protocol (BIOS) the report ID is stripped, so pointer reports are
  dropped instead of being misread as keystrokes.
- After a software-requested bootloader entry, reset with esptool
  `--after watchdog-reset`; an RTS reset lands back in the bootloader.
- The web server does not parse query args for raw bodies, so `/api/target` takes
  its size in `X-Width`/`X-Height` headers.
- macOS reads any wheel value as one notch, so scroll is one report per notch.
- macOS ignores Caps Lock pressed for less than ~100 ms; it defaults to 120 ms.
- In Tk, `<Tab>` is eaten by focus traversal before `bind_all` handlers run, so the
  macOS probe binds it on the window. A missing key in a probe log can be the probe.
- macOS hot corners: never park the pointer in a screen corner.
- Bluetooth: hosts cache the report map per bond. Change it and the host keeps the old
  one (and drops the link now and then) until it forgets the device and pairs again,
  so add collections before the first pairing, not after.
- Bluetooth: macOS sometimes re-runs security on a link that is already encrypted, and
  that round can "fail". Only drop a link that never became secure.
- Bluetooth: never delete a bond (or call anything that tears down security state)
  inside a NimBLE callback; it panics the board. Flag it and do it in `blePoll()`.
- Bluetooth: to show input really went over BLE on a Mac, diff
  `tools/macos_hidsource.py` around the run: only `hidkvm` may grow, not `ESP32S3_DEV`.
- Bluetooth: with `output both` and the board's USB in the same computer, every key
  arrives twice. Pick `ble` when the target is paired.
- The kernel only reports an absolute axis that changed. Tests read the final
  `absinfo` value instead of counting events.

## Driving a computer with it

1. Look first, then act. On a Mac, `hidkvm.py look --ssh user@mac shot.jpg` (the
   board presses cmd+shift+3, the file comes back over SSH and is removed there). On
   Linux, `sudo tools/grab_linux_kms.sh` over SSH.
   It captures even the login screen. Add `--show` to `look` (or run
   `hidkvm.py show shot.png`) so the human watching the board sees the same picture
   and your pointer crosshair. Delete your local copy once you have read it.
2. Prefer one `/api/cmd` call with `steps` over many calls (rate limit: 5/s).
3. Coordinates are target-screen pixels (points on a Mac); set the size once with
   `hidkvm.py screen --size WxH`. Multi-monitor: the absolute range spans the
   whole desktop bounding box.
4. Text is US layout ASCII only. Use `key` for shortcuts (`cmd+space`, `ctrl+alt+t`).
5. Clean up after yourself: once you have the image, `rm` the screenshot file, on the
   target (a macOS cmd+shift+3 lands on the Desktop), on any relay host and locally.
   Delete from the command line (over SSH for the target), not through the GUI, and
   only the exact files you made. Never loop a screenshot shortcut without deleting
   what it made.
6. A human can pause everything with the BOOT button. `423` means paused: stop
   and tell the human, do not retry in a loop.
