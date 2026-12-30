# hidkvm

An ESP32-S3 board that plugs into a computer as a **real USB keyboard and mouse**
(or pairs with it as a **Bluetooth LE** keyboard and mouse) and takes commands over the **LAN**: type, press shortcuts, move and click at exact
screen coordinates. The computer needs no software, drivers or permissions. The keyboard
speaks the BIOS boot protocol, so it is meant to work in BIOS/UEFI setup too
(implemented; not yet verified on real firmware).

Built for AI agents: look at the screen (screenshot, camera), then `POST` one JSON
request with the steps to perform. A round touchscreen shows everything you need to
debug it, and the BOOT button is a physical kill switch.

```
 agent / script ──HTTP (LAN)──▶  hidkvm board  ──USB HID or BLE HID──▶  target computer
                                  (this repo)                   (sees a keyboard + mouse)
```

Status: USB and Bluetooth LE. Tested on a Waveshare ESP32-S3-Touch-AMOLED-1.43C against
Ubuntu 26.04 (GNOME, including the login screen) and macOS 27 (Apple silicon), each
with its own hardware-in-the-loop suite. Windows, Android and iOS are next
([ROADMAP.md](ROADMAP.md)).

## Features

- **USB HID**: boot-protocol keyboard (BIOS-compatible), relative mouse with 5
  buttons and wheel, absolute pointer (0..32767, position-only) for pixel-exact moves.
- **Bluetooth LE HID** (v0.5): the same keyboard, mouse and absolute pointer plus
  consumer keys over BLE, so the target's USB port stays free (an iPad's USB-C can then
  carry screenshots). Pairing only inside a window you open; one host at a time.
- **HTTP API** on port 80 with a bearer token (or `auth off` for a trusted LAN);
  mDNS name `hidkvm.local`.
- **Steps**: up to 64 actions per request (`type`, `key`, `move`, `moverel`,
  `click`, `down`, `up`, `scroll`, `wait`, `release`), validated before anything
  is sent.
- **Safety**: token required on every API call, rate limits, BOOT button / API pause,
  typed text never logged or shown, everything released on pause or error.
- **Debug screen** (466x466 round AMOLED, tap or swipe to change page):
  overview, network, USB/HID, activity log, pointer map, target, system. The same
  image is available as `GET /api/screen.bmp`.
- **Target view**: push a screenshot of the target computer (`POST /api/target`,
  `hidkvm.py show shot.png`) and the target page shows it, with a crosshair where the
  board last put the pointer, so a human can see what the agent sees and aims at.
- **No-button reflash**: `tools/flash.py` makes the running firmware reboot into the
  ROM bootloader (1200-baud touch, or `POST /api/flashmode`), flashes, and resets.
- **Wi-Fi setup AP** if no network is configured or it cannot connect for 60 s.

## Hardware

| | |
|---|---|
| Board | Waveshare ESP32-S3-Touch-AMOLED-1.43C (ESP32-S3-PICO-1-N8R8: 8 MB flash, 8 MB PSRAM) |
| USB | the board's single USB-C (native USB) goes to the target computer |
| Display | 1.43" 466x466 AMOLED, CO5300 over QSPI; CST820 touch |

Other ESP32-S3 boards with native USB work too: change `config.h` (the display and
touch are optional; the API and HID do not depend on them).

## Build

Requirements: [arduino-cli](https://arduino.github.io/arduino-cli/), the
`esp32:esp32` core (tested with 4.0.0), and the libraries
`GFX Library for Arduino` and `ArduinoJson` (7.x).

```sh
arduino-cli config add board_manager.additional_urls https://espressif.github.io/arduino-esp32/package_esp32_index.json
arduino-cli core update-index && arduino-cli core install esp32:esp32
arduino-cli lib install "GFX Library for Arduino" ArduinoJson
./scripts/build.sh            # -> build/hidkvm.ino.bin and build/hidkvm.ino.merged.bin
make -C test                  # host unit tests
```

## Flash

First time (board still on factory firmware, or anything else):

```sh
pip install esptool pyserial
esptool --chip esp32s3 --port /dev/ttyACM0 write-flash -z 0x0 build/hidkvm.ino.merged.bin
```

After that, no buttons needed:

```sh
python3 tools/flash.py build/hidkvm.ino.bin
```

Last resort if the firmware is broken: hold **BOOT**, press **PWR** (or replug USB),
release BOOT, then flash with esptool as above.

## Provision (once, over USB serial)

```sh
python3 tools/serial_console.py <<'EOF'
wifi-ssid MyNetwork
wifi-psk my-wifi-password
token a-long-random-token-at-least-16-chars
screen 1920 1080
reboot
EOF
```

Secrets are read from stdin so they stay out of shell history and process lists.
The board never echoes them. Other console commands: `status`, `cmd <json>`,
`pause`, `resume`, `flashmode`, `forget` (erase settings), and `auth on|off`.

`auth off` drops the token for a board that only lives on a LAN or tailnet you trust:
every API call is then accepted without `Authorization`. It is a USB-only switch, so
nobody can turn it off over the network, and it survives reboots.

## API

All `/api/*` routes need `Authorization: Bearer <token>` (unless the board is set to
`auth off`). JSON bodies need
`Content-Type: application/json`.

| Method | Path | |
|---|---|---|
| GET | `/api/status` | USB, network, pointer and system state |
| POST | `/api/cmd` | run one step or `{"steps":[...]}` |
| GET | `/api/log` | last 16 commands (typed text masked) |
| POST | `/api/pause`, `/api/resume` | kill switch (also the BOOT button) |
| POST | `/api/config` | `{"screen_w":1920,"screen_h":1080}`, `{"output":"usb\|ble\|both"}` |
| POST | `/api/ble` | `{"pair":true,"seconds":120}` opens the pairing window; `{"disconnect":true,"hold_s":300}` drops the connected host and keeps it out; `{"forget":true}` drops every bond |
| GET | `/api/screen.bmp` | the board's own display |
| POST | `/api/target` | screenshot for the target page (see below) |
| POST | `/api/flashmode`, `/api/reboot` | reboot into the USB bootloader / the app |

Steps:

```json
{"op":"type","text":"hello\n"}
{"op":"key","keys":"ctrl+shift+t"}
{"op":"key","keys":"capslock","hold_ms":200}
{"op":"move","x":960,"y":540}
{"op":"click","x":960,"y":540,"button":"left","count":2}
{"op":"down","button":"left"}  {"op":"up","button":"left"}
{"op":"moverel","dx":-40,"dy":10}
{"op":"scroll","dy":-3}               (notches, -200..200; + shows what is above)
{"op":"wait","ms":250}
{"op":"release"}
```

Coordinates are pixels on the target screen (set its size with `/api/config`), or
add `"space":"hid"` to pass 0..32767 directly. Key names: letters, digits, `f1`-`f24`,
`enter`, `esc`, `tab`, `space`, `backspace`, `delete`, arrows, `home`, `end`,
`pageup`, `pagedown`, `insert`, `capslock`, `printscreen`, `kp0`-`kp9`, ... and
modifiers `ctrl`, `shift`, `alt`/`option`, `cmd`/`win`/`super`/`gui`, and
`rctrl`, `rshift`, `ralt`/`altgr`, `rgui`/`rcmd`. Text is US-layout ASCII.

`hold_ms` (1..10000) keeps a key combo down that long; it counts against the 30 s wait
budget of a request. Caps Lock defaults to 120 ms, because macOS ignores shorter
presses. Scroll sends one report per notch, 20 ms apart: macOS reads any wheel value
as a single notch.

`/api/config` also takes `"scroll_invert": true|false` (stored): flip the wheel so
`+dy` keeps meaning "show what is above" on a Mac with natural scrolling.

## Bluetooth

The board is always a USB device (that is also its serial console and its flashing
port), and can additionally be a Bluetooth LE HID peripheral named `hidkvm`.
`output` picks where reports go: `usb` (default), `ble`, or `both`. Use `ble` when the
target is paired over Bluetooth and the board's USB is only power, or plugged into the
same computer (otherwise every key arrives twice).

```
hidkvm.py output ble          # starts Bluetooth (stored; survives reboots)
hidkvm.py ble pair            # opens the pairing window for 120 s (--seconds 10..600)
# on the target: Bluetooth settings, "hidkvm", Connect
hidkvm.py status              # ble.ready: true once the link is bonded and encrypted
```

Pairing is Just Works (the board has no keypad) with LE Secure Connections and bonding.
What keeps strangers out is the window: outside it the board accepts only hosts it
already bonded with. A host that pairs while it is closed is disconnected and its bond
deleted (`ble.rejected` counts them). That includes a host the board already knows
that forgot the board and pairs from scratch: a fresh pairing needs the window, a
bonded host restoring its keys does not. Asking for new keys with the window closed is
refused without touching the stored bond, so a device that copies a paired host's
address can neither get in nor knock the real host out. With no bonds and no window
the board does not advertise at all. One host at a time; a second connection is
dropped.
Console equivalents: `output ble`, `ble pair [seconds]`, `ble disconnect [hold_s]`, `ble forget`.

### Switching hosts

A bonded host reconnects the moment the board is free, so a plain disconnect would
just hand the board straight back to it. `disconnect` holds the dropped host off
instead (default 300 s, `hold_s` 0..3600, its bond kept): the board refuses it, and
does not advertise for it alone. To move the board to a new host in one call:

```
hidkvm.py ble disconnect --hold 600     # drop the current host, keep it out 10 min
hidkvm.py ble pair                      # then pair the new one from its Bluetooth settings
# or both at once: POST /api/ble {"disconnect":true,"hold_s":600,"pair":true}
```

Once both are bonded, `disconnect` alone switches: the dropped host is held, the other
one reconnects. A hold replaces any earlier one, so `disconnect` with nothing
connected (or `--hold 0`) lifts it. Status shows `ble.held`, `ble.hold_s` and
`ble.held_drops` (connections from the held host refused).

- Hosts cache the HID report map per bond. After a firmware update that changes it,
  "Forget This Device" on the host and `ble forget` on the board, then pair again.
- Scroll notches are 45 ms apart over Bluetooth (20 ms over USB): a connection event
  every 15-30 ms would otherwise merge two notches into one accelerated scroll.
- The board's status shows `ble.disconnects` and the HCI reason of the last one.
- Reconnects on its own: after a board reboot, the host's Bluetooth going off and on,
  and the host rebooting (measured on a Mac mini: encrypted again about 10 s into the
  Mac's boot, 35 s after Restart was clicked).

## Platform notes

**macOS** (tested on macOS 27.3, M1 Mac mini):
- Set the screen size in **points**, not pixels: a 4K display at 2x is 1920x1080. On
  the Mac, `system_profiler SPDisplaysDataType` shows it as "UI Looks like".
- Natural scrolling (the macOS default) inverts the wheel. Read it with
  `defaults read -g com.apple.swipescrolldirection` and set `scroll_invert` to match.
- `cmd` is Command, `alt` is Option. Absolute moves land on the exact point; relative
  moves are accelerated by macOS, so use them only for direction.
- Keep the pointer out of the screen corners: macOS hot corners fire there.
- The Keyboard Setup Assistant can appear when an unknown keyboard is plugged in. Our
  board was not asked about in testing (the dialog that did appear named another USB
  device); if it does, either Quit it or click Continue and press the keys it asks for
  through the board.
- Eyes, with nothing but the board and SSH: `hidkvm.py look --ssh user@mac out.jpg`.
  The board presses cmd+shift+3 (a real keyboard needs no Screen Recording
  permission), the new file is streamed back over SSH (converted to JPEG on the Mac
  with `sips` for a `.jpg` output) and deleted on the Mac straight away. About 8 s,
  7 of which is macOS holding the file while its floating thumbnail shows;
  `defaults write com.apple.screencapture show-thumbnail -bool false` makes it ~1-2 s.
  Plain `screencapture` over SSH fails ("could not create image from display")
  unless Screen Recording is granted to `/usr/libexec/sshd-keygen-wrapper`.
  After a reboot it worked as soon as the board's USB was up (about 37 s on an M1 with
  automatic login).

**Linux**: screen size in pixels; `tools/grab_linux_kms.sh` captures the real display,
including the login screen.

Status codes: `400` invalid request (nothing was sent), `401` bad token, `403` browser
request refused, `409` busy,
`423` paused, `429` rate limited, `503` USB not ready or token not provisioned.

Client: `tools/hidkvm.py` (standard library only; `show` needs Pillow). `look` takes a
screenshot of the target with its own shortcut and fetches it over SSH (see platform
notes).

```sh
export HIDKVM_HOST=hidkvm.local HIDKVM_TOKEN=...
python3 tools/hidkvm.py click 800 450 --double
python3 tools/hidkvm.py steps '[{"op":"key","keys":"super"},{"op":"type","text":"terminal\n"}]'
```

### Target view

`POST /api/target` takes raw RGB565 little-endian pixels, `Content-Type:
application/octet-stream`, with the size in headers: `X-Width`, `X-Height` (each
1..466; the body must be exactly `w*h*2` bytes) and `X-Show: 1` to switch the display
to the page. `hidkvm.py show` does the conversion (needs Pillow) and fits the picture
inside the round display (383x215 for 16:9).

The board has no video input, so the screenshot comes from the target itself (SSH,
VNC) or from anything else that can see it. On Linux, `tools/grab_linux_kms.sh` reads
the real display from the GPU as root, which also works at the login screen and on
Wayland:

```sh
python3 tools/hidkvm.py moverel 5 0          # wake a blanked display
sudo tools/grab_linux_kms.sh /tmp/s.png && python3 tools/hidkvm.py show /tmp/s.png
```

## Testing

- `make -C test`: 100+ host unit tests for the key tables, request parsing and the
  executor's exact report sequences (ASan/UBSan on).
- `tools/hil_test.py`: hardware-in-the-loop on a Linux machine the board is plugged
  into. It grabs the board's input devices and checks what the kernel really
  receives: every printable character, combos, absolute positions, clicks, drags,
  relative moves, scroll, validation, pause, log masking, LEDs, the screen dump,
  rate limiting and (`--flashmode`) the bootloader round trip.
- `tools/hil_macos.py`: the same idea on a Mac, run on the Mac itself. It reads the
  cursor from CoreGraphics and keys/buttons/wheel from a probe window
  (`tools/macos_probe.py`) it opens in the GUI session, so it needs no Accessibility,
  Input Monitoring or Screen Recording permission. Keep the probe window in front.
- `tools/macos_hidsource.py`: proves which device input came from on a Mac. It reads
  every HID event service's `EnqueueEventCount` from `ioreg` (no permission needed)
  and, with `--save` then `--since`, prints the per-product difference. USB input
  shows as `ESP32S3_DEV`, Bluetooth as `hidkvm`. Use it to check a BLE run had no
  USB fallback.

## Security

Anything that can type on a computer controls it. Keep the board on a network you
trust, use a long random token, and do not expose port 80 to the internet. There
is no TLS on the LAN API, so the token is visible to anyone who can watch LAN traffic.

**Browser guard (always on, also with `auth off`).** A web page opened on any machine
on the LAN can send requests to the board. Without a token that would let any site
type on the target. So every `/api` request is refused (`403`) if it carries an
`Origin` header, which browsers add to every POST, or if its `Host` is not an IP
address, `localhost` or the board's own name (`hidkvm`, `hidkvm.local`), which defeats
DNS rebinding. curl, the CLI and agents send neither and are unaffected.

With `auth off`, every device on the network can drive the target. Use it only on a
network where that is acceptable.

## Limits

- Bluetooth is LE only (the ESP32-S3 has no Classic Bluetooth), tested against macOS.
- Tested on Linux and macOS only.
- In BIOS boot protocol only the keyboard is active (pointer reports are dropped).
  Not yet verified against real BIOS/UEFI firmware.
- US keyboard layout only.
- The board is powered by the target's USB port, so it restarts when the target does.

## Roadmap

See [ROADMAP.md](ROADMAP.md): Windows, Android and iOS/iPadOS targets.

## License

MIT
