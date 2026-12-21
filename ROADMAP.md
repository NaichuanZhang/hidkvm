# Roadmap

Linux (v0.3) and macOS (v0.4) are tested end to end, and Bluetooth LE HID (v0.5) passes
the macOS suite over Bluetooth only. iPadOS is in progress, with their own
hardware-in-the-loop suites. Windows, Android and iOS are next. Every open item below
is a plan, not a claim: each lands with a hardware test on
the real OS before it is called supported.

## One board, five operating systems

| Target | Link | Pointer | Eyes (screenshots) | Known traps |
|---|---|---|---|---|
| Linux | USB | absolute | `grab_linux_kms.sh` (GPU, works at login) | done in v0.3 |
| macOS | USB | absolute (points) | hardware capture / camera; `screencapture` over SSH only with Screen Recording granted | **done in v0.4**: natural scrolling (`scroll_invert`), one wheel notch per report, Caps Lock hold, hot corners |
| Windows | USB | absolute | a capture task in the user's session (SSH runs in session 0 and sees no desktop) | absolute range vs multi-monitor layout; UAC secure desktop (hardware HID still works) |
| Android | USB OTG or BLE | touch digitizer (exact taps), absolute mouse as fallback | `adb exec-out screencap -p` over Wi-Fi adb | OTG power; BLE pairing |
| iOS / iPadOS | USB-C or BLE | relative only, so home to a corner and then step | none from the device itself: camera, or Mac mirroring | pointer needs AssistiveTouch on iPhone; acceleration makes relative moves inexact |

### Work items

1. **Target profiles.** `hidkvm.py --target linux|macos|windows|android|ios`, and a
   `target` field in `/api/config`, select the key map (`cmd` vs `win`, Mac Option
   keys), the pointer strategy and the default shortcuts (spotlight, start menu, home).
2. **Keyboard identity.** Report a keyboard type that macOS recognises (ANSI), so the
   Keyboard Setup Assistant does not stop the first session; Consumer Control
   (volume, play, brightness) and System Control (sleep, wake, power) reports.
3. **Touch digitizer.** A multi-touch HID collection for Android (and Windows touch):
   tap, long-press, swipe and pinch at exact pixels, the most reliable way to drive a phone.
4. **Relative-pointer homing.** For iOS (and any host without absolute support):
   push to the top-left corner with large relative moves, then step to the target, and
   verify against a screenshot. Calibrate the host's acceleration once per profile.
5. **Bluetooth LE HID** — done in v0.5: keyboard, both pointers, LEDs and a declared
   consumer collection, `output usb|ble|both`, a pairing window, bonds made outside it
   rejected, pairing state on the USB page. Tested end to end on a Mac (BLE
   only, attributed per device): HIL, screenshots, board reboot, host Bluetooth off/on,
   host reboot, hidden when unpaired, pairing through the window, and a fresh pairing
   outside it rejected. Still open: a `consumer` step (Home, volume, brightness), and a
   second, different host (iPad).
6. **Eyes per OS.** `tools/grab_*` helpers for macOS, Windows (scheduled task in the
   user session) and Android (adb); for iOS, a documented camera or mirroring path.
7. **Layouts.** Non-US keyboard layouts, starting with the ones the targets use.
8. **HIL per OS.** The Linux suite reads events with evdev. Each OS gets its own
   reader (macOS: IOHID/Quartz event tap; Windows: Raw Input; Android: `getevent`
   over adb; iOS: screenshot-verified), so "supported" means "tested on that OS".

## Later

- OTA firmware updates over Wi-Fi.
- Request signing (HMAC + timestamp) so a captured token cannot be replayed.
- A read-only token for status and screenshots.
- Battery operation.
