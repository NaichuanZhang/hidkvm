# Roadmap

v0.3 is tested end to end against Linux (Ubuntu 26.04 / GNOME, including the login
screen). The next version makes macOS, Windows, Android and iOS first-class
targets. Every item below is a plan, not a claim: each lands with a hardware test on
the real OS before it is called supported.

## v0.4: one board, five operating systems

| Target | Link | Pointer | Eyes (screenshots) | Known traps |
|---|---|---|---|---|
| Linux | USB | absolute | `grab_linux_kms.sh` (GPU, works at login) | done in v0.3 |
| macOS | USB | absolute | `screencapture` over SSH (needs Screen Recording permission; not at the login window) | Keyboard Setup Assistant on first plug; "Allow accessory to connect?" on Apple Silicon |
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
5. **Bluetooth LE HID** (the ESP32-S3 has BLE, not Classic): keyboard, mouse and
   consumer control as a second link, selectable per target, with pairing shown on the
   display. Needed for phones without a spare port, and for iOS.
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
