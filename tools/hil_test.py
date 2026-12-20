#!/usr/bin/env python3
"""Hardware-in-the-loop test: drive hidkvm over the LAN and check what the
computer it is plugged into actually receives.

Run on a Linux machine that the board is plugged into (needs root for
/dev/input and python3-evdev). The board's input devices are grabbed
exclusively for the whole run, so nothing it types reaches the desktop.

  sudo HIDKVM_HOST=hidkvm.local HIDKVM_TOKEN=... python3 tools/hil_test.py [--flashmode]
"""
import argparse, json, os, queue, select, struct, sys, threading, time, urllib.error, urllib.request

import evdev
from evdev import ecodes as e

VID = 0x303A
HOST = os.environ.get("HIDKVM_HOST", "hidkvm.local")
TOKEN = os.environ.get("HIDKVM_TOKEN", "")

# US layout: evdev key -> (plain, shifted)
US = {}
for i, c in enumerate("abcdefghijklmnopqrstuvwxyz"):
    US[getattr(e, "KEY_" + c.upper())] = (c, c.upper())
for k, p, s in [("1", "1", "!"), ("2", "2", "@"), ("3", "3", "#"), ("4", "4", "$"), ("5", "5", "%"),
                ("6", "6", "^"), ("7", "7", "&"), ("8", "8", "*"), ("9", "9", "("), ("0", "0", ")")]:
    US[getattr(e, "KEY_" + k)] = (p, s)
for k, p, s in [("MINUS", "-", "_"), ("EQUAL", "=", "+"), ("LEFTBRACE", "[", "{"), ("RIGHTBRACE", "]", "}"),
                ("BACKSLASH", "\\", "|"), ("SEMICOLON", ";", ":"), ("APOSTROPHE", "'", '"'), ("GRAVE", "`", "~"),
                ("COMMA", ",", "<"), ("DOT", ".", ">"), ("SLASH", "/", "?"), ("SPACE", " ", " "),
                ("ENTER", "\n", "\n"), ("TAB", "\t", "\t")]:
    US[getattr(e, "KEY_" + k)] = (p, s)


class Events:
    def __init__(self, devices):
        self.devices = devices
        self.q = queue.Queue()
        self.stop = False
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        fds = {d.fd: d for d in self.devices}
        while not self.stop:
            r, _, _ = select.select(list(fds), [], [], 0.1)
            for fd in r:
                for ev in fds[fd].read():
                    if ev.type in (e.EV_KEY, e.EV_REL, e.EV_ABS):
                        self.q.put((ev.type, ev.code, ev.value))

    def drain(self, settle=0.4):
        out, last = [], time.time()
        while time.time() - last < settle:
            try:
                out.append(self.q.get(timeout=0.05))
                last = time.time()
            except queue.Empty:
                pass
        return out


def api(method, path, body=None, token=None, raw=False, headers=None):
    token = TOKEN if token is None else token
    data = None if body is None else (body if isinstance(body, bytes) else json.dumps(body).encode())
    req = urllib.request.Request(f"http://{HOST}{path}", data=data, method=method)
    if token:
        req.add_header("Authorization", "Bearer " + token)
    if data is not None:
        req.add_header("Content-Type", "application/octet-stream" if isinstance(body, bytes) else "application/json")
    for k, v in (headers or {}).items():
        req.add_header(k, v)
    try:
        with urllib.request.urlopen(req, timeout=40) as r:
            b = r.read()
            return r.status, (b if raw else json.loads(b or b"{}"))
    except urllib.error.HTTPError as err:
        b = err.read()
        try:
            return err.code, json.loads(b)
        except ValueError:
            return err.code, b


def px_to_hid(px, extent):
    return (px * 32767 + (extent - 1) // 2) // (extent - 1)


def decode_text(evs):
    shift, out = False, []
    for t, c, v in evs:
        if t != e.EV_KEY:
            continue
        if c in (e.KEY_LEFTSHIFT, e.KEY_RIGHTSHIFT):
            shift = v != 0
        elif v == 1 and c in US:
            out.append(US[c][1 if shift else 0])
    return "".join(out)


def keys_held_at_end(evs):
    held = set()
    for t, c, v in evs:
        if t == e.EV_KEY:
            if v == 1:
                held.add(c)
            elif v == 0:
                held.discard(c)
    return held


RESULTS = []


def case(name):
    def wrap(fn):
        RESULTS.append((name, fn))
        return fn
    return wrap


def check(cond, msg):
    if not cond:
        raise AssertionError(msg)


def run_cmd(ev, body, expect=200):
    code, r = api("POST", "/api/cmd", body)
    check(code == expect, f"HTTP {code} {r}")
    return r, ev.drain()


# ---- cases ----

def auth_open():
    return api("GET", "/api/status")[1].get("auth") == "off"


@case("auth: token checked (or auth off), browser requests always refused")
def t_auth(ev, st):
    if auth_open():
        check(api("GET", "/api/status", token="")[0] == 200, "auth off but no-token request refused")
    else:
        check(api("GET", "/api/status", token="")[0] == 401, "no token should be 401")
        check(api("GET", "/api/status", token="x" * 32)[0] == 401, "wrong token should be 401")
    # What a web page can send: an Origin header, or a rebound Host name. Neither may act.
    for hdr in ({"Origin": "https://evil.example"}, {"Origin": "null"}, {"Host": "evil.example"},
                {"Host": "hidkvm.evil.example"}):
        code, _ = api("POST", "/api/cmd", {"op": "type", "text": "x"}, headers=hdr)
        check(code == 403, f"browser-like request {hdr} got {code}")
    check(not ev.drain(), "a refused browser request produced input")
    code, s = api("GET", "/api/status", headers={"Host": "hidkvm.local"})
    check(code == 200, f"Host hidkvm.local refused: {code}")
    code, s = api("GET", "/api/status")
    check(code == 200 and s["ok"], f"status {code}")
    check(s["usb"]["mounted"] and s["usb"]["protocol"] == "report", f"usb {s['usb']}")


@case("type: printable ASCII arrives exactly")
def t_type(ev, st):
    text = "Hello, World! 123 ~`{}|:\"<>? [];'\\,./ -=_+\tend\n"
    r, evs = run_cmd(ev, {"op": "type", "text": text})
    got = decode_text(evs)
    check(got == text, f"typed {text!r} got {got!r}")
    check(not keys_held_at_end(evs), f"keys left held: {keys_held_at_end(evs)}")


@case("key: ctrl+shift+t presses and releases in order")
def t_combo(ev, st):
    r, evs = run_cmd(ev, {"op": "key", "keys": "ctrl+shift+t"})
    downs = [c for t, c, v in evs if t == e.EV_KEY and v == 1]
    check(downs[:3] == [e.KEY_LEFTCTRL, e.KEY_LEFTSHIFT, e.KEY_T] or
          (set(downs[:2]) == {e.KEY_LEFTCTRL, e.KEY_LEFTSHIFT} and downs[2] == e.KEY_T), f"downs {downs}")
    check(not keys_held_at_end(evs), "keys left held")


@case("key: f-keys, arrows and named keys")
def t_named(ev, st):
    r, evs = run_cmd(ev, {"steps": [{"op": "key", "keys": k} for k in ("f5", "up", "pagedown", "esc", "alt+f4", "cmd")]})
    downs = [c for t, c, v in evs if t == e.EV_KEY and v == 1]
    for k in (e.KEY_F5, e.KEY_UP, e.KEY_PAGEDOWN, e.KEY_ESC, e.KEY_F4, e.KEY_LEFTALT, e.KEY_LEFTMETA):
        check(k in downs, f"{e.KEY[k]} missing from {downs}")


def abs_dev(ev):
    return next(d for d in ev.devices if e.EV_ABS in d.capabilities())


def abs_now(ev):
    d = abs_dev(ev)
    return d.absinfo(e.ABS_X).value, d.absinfo(e.ABS_Y).value


@case("move: absolute pixel position maps to 0..32767")
def t_move(ev, st):
    w, h = st["pointer"]["screen_w"], st["pointer"]["screen_h"]
    check(abs_dev(ev).absinfo(e.ABS_X).max == 32767, "ABS_X range should be 0..32767")
    for x, y in [(0, 0), (w - 1, h - 1), (w // 2, h // 2), (123, 456)]:
        run_cmd(ev, {"op": "move", "x": x, "y": y})
        want = (px_to_hid(x, w), px_to_hid(y, h))
        check(abs_now(ev) == want, f"({x},{y}) -> {abs_now(ev)} want {want}")
    code, s = api("GET", "/api/status")
    check(s["pointer"]["known"] and s["pointer"]["x"] == px_to_hid(123, w), f"pointer {s['pointer']}")
    run_cmd(ev, {"op": "move", "x": 16384, "y": 0, "space": "hid"})
    check(abs_now(ev) == (16384, 0), f"space=hid -> {abs_now(ev)}")


@case("click: left click at a position, double right click")
def t_click(ev, st):
    w, h = st["pointer"]["screen_w"], st["pointer"]["screen_h"]
    r, evs = run_cmd(ev, {"op": "click", "x": 100, "y": 200})
    seq = [(c, v) for t, c, v in evs if t == e.EV_KEY]
    check(seq == [(e.BTN_LEFT, 1), (e.BTN_LEFT, 0)], f"left {seq}")
    check(abs_now(ev) == (px_to_hid(100, w), px_to_hid(200, h)), f"click position {abs_now(ev)}")
    i_move = next(i for i, x in enumerate(evs) if x[0] == e.EV_ABS)
    i_btn = next(i for i, x in enumerate(evs) if x[0] == e.EV_KEY)
    check(i_move < i_btn, "pointer must move before the button goes down")
    r, evs = run_cmd(ev, {"op": "click", "button": "right", "count": 2})
    seq = [(c, v) for t, c, v in evs if t == e.EV_KEY]
    check(seq == [(e.BTN_RIGHT, 1), (e.BTN_RIGHT, 0)] * 2, f"double right {seq}")
    r, evs = run_cmd(ev, {"op": "click", "button": "middle"})
    check([(c, v) for t, c, v in evs if t == e.EV_KEY] == [(e.BTN_MIDDLE, 1), (e.BTN_MIDDLE, 0)], "middle")


@case("drag: down, move, up across steps")
def t_drag(ev, st):
    r, evs = run_cmd(ev, {"steps": [{"op": "down", "x": 10, "y": 10}, {"op": "move", "x": 500, "y": 400}, {"op": "up"}]})
    seq = [(t, c, v) for t, c, v in evs if t == e.EV_KEY or (t == e.EV_ABS and c == e.ABS_X)]
    btn = [(c, v) for t, c, v in seq if t == e.EV_KEY]
    check(btn == [(e.BTN_LEFT, 1), (e.BTN_LEFT, 0)], f"buttons {btn}")
    i_down = next(i for i, x in enumerate(seq) if x[0] == e.EV_KEY and x[2] == 1)
    i_up = next(i for i, x in enumerate(seq) if x[0] == e.EV_KEY and x[2] == 0)
    moved = [x for x in seq[i_down:i_up] if x[0] == e.EV_ABS]
    check(moved and moved[-1][2] == px_to_hid(500, st["pointer"]["screen_w"]), f"move while held {moved}")


@case("moverel and scroll: totals arrive, split into chunks")
def t_rel(ev, st):
    r, evs = run_cmd(ev, {"op": "moverel", "dx": 300, "dy": -50})
    check(sum(v for t, c, v in evs if t == e.EV_REL and c == e.REL_X) == 300, "REL_X total")
    check(sum(v for t, c, v in evs if t == e.EV_REL and c == e.REL_Y) == -50, "REL_Y total")
    code, s = api("GET", "/api/status")
    check(not s["pointer"]["known"], "absolute position should be unknown after moverel")
    r, evs = run_cmd(ev, {"op": "scroll", "dy": -3})
    check(sum(v for t, c, v in evs if t == e.EV_REL and c == e.REL_WHEEL) == -3, "wheel total")


@case("validation: bad requests are refused and send nothing")
def t_validation(ev, st):
    bad = [b"not json", {"op": "nope"}, {"op": "move", "x": 99999, "y": 1}, {"op": "type", "text": "caf\u00e9"},
           {"op": "click", "button": "left", "count": 9}, {"steps": []}, {"op": "key", "keys": "ctrl+"}]
    for b in bad:
        code, r = api("POST", "/api/cmd", b)
        check(code == 400 and not r["ok"] and r["error"], f"{b!r} -> {code} {r}")
    check(not ev.drain(), "events were sent for a rejected request")


@case("pause: commands refused while paused, then work again")
def t_pause(ev, st):
    check(api("POST", "/api/pause")[0] == 200, "pause")
    code, r = api("POST", "/api/cmd", {"op": "type", "text": "x"})
    check(code == 423, f"paused cmd -> {code}")
    check(not ev.drain(), "events sent while paused")
    check(api("POST", "/api/resume")[0] == 200, "resume")
    r, evs = run_cmd(ev, {"op": "type", "text": "ok"})
    check(decode_text(evs) == "ok", "after resume")


@case("log: records commands, never the typed text")
def t_log(ev, st):
    secret = "hunter2secret"
    run_cmd(ev, {"op": "type", "text": secret})
    code, lg = api("GET", "/api/log")
    blob = json.dumps(lg)
    check(code == 200 and secret not in blob, "typed text leaked into the log")
    check(any(x["what"] == f"type ({len(secret)} chars)" for x in lg["entries"]), "masked entry missing")


@case("leds: caps lock set by the host shows up in status")
def t_leds(ev, st):
    kbd = next(d for d in ev.devices if e.EV_LED in d.capabilities())
    kbd.set_led(e.LED_CAPSL, 1)
    time.sleep(0.5)
    on = api("GET", "/api/status")[1]["usb"]["caps_lock"]
    kbd.set_led(e.LED_CAPSL, 0)
    time.sleep(0.5)
    off = api("GET", "/api/status")[1]["usb"]["caps_lock"]
    check(on and not off, f"caps on={on} off={off}")


@case("screen: framebuffer is a valid 466x466 16-bit BMP")
def t_screen(ev, st):
    code, b = api("GET", "/api/screen.bmp", raw=True)
    check(code == 200 and b[:2] == b"BM", f"HTTP {code}")
    size, off = struct.unpack_from("<I", b, 2)[0], struct.unpack_from("<I", b, 10)[0]
    w, h, bpp = struct.unpack_from("<iiH", b, 18)[0], struct.unpack_from("<i", b, 22)[0], struct.unpack_from("<H", b, 28)[0]
    check(len(b) == size and (w, h, bpp) == (466, 466, 16), f"bmp {len(b)} {size} {w}x{h}x{bpp}")
    with open("/tmp/hidkvm-screen.bmp", "wb") as f:
        f.write(b)


@case("target view: a pushed screenshot shows on the target page")
def t_target(ev, st):
    w, h = 200, 100
    red, blue = struct.pack("<H", 0xF800), struct.pack("<H", 0x001F)
    img = b"".join((red * (w // 2) + blue * (w // 2)) for _ in range(h))
    hdr = {"X-Width": str(w), "X-Height": str(h), "X-Show": "1"}
    if not auth_open():
        check(api("POST", "/api/target", img, token="wrong-token-wrong", headers=hdr)[0] == 401, "bad token accepted")
    check(api("POST", "/api/target", img, headers={**hdr, "Origin": "https://evil.example"})[0] == 403, "browser push accepted")
    check(api("POST", "/api/target", img[:-2], headers=hdr)[0] == 400, "short body accepted")
    check(api("POST", "/api/target", img, headers={**hdr, "X-Width": "467"})[0] == 400, "oversize accepted")
    code, r = api("POST", "/api/target", img, headers=hdr)
    check(code == 200 and r.get("w") == w and r.get("h") == h, f"push {code} {r}")
    time.sleep(0.8)  # one UI frame is 250 ms
    code, b = api("GET", "/api/screen.bmp", raw=True)
    check(code == 200, f"bmp {code}")
    off = struct.unpack_from("<I", b, 10)[0]
    px = lambda x, y: struct.unpack_from("<H", b, off + ((465 - y) * 466 + x) * 2)[0]
    x0, y0 = 233 - w // 2, 233 - h // 2
    left, right = px(x0 + 20, y0 + 20), px(x0 + w - 20, y0 + 20)
    check(left == 0xF800 and right == 0x001F, f"display shows {left:04x}/{right:04x}, want f800/001f")
    code, s = api("GET", "/api/status")
    check(s["target_view"]["w"] == w and s["target_view"]["count"] >= 1, f"status {s.get('target_view')}")


@case("rate limit: a burst of commands is throttled")
def t_rate(ev, st):
    codes = [api("POST", "/api/cmd", {"op": "wait", "ms": 0})[0] for _ in range(60)]
    check(429 in codes and codes[0] == 200, f"codes {sorted(set(codes))}")
    time.sleep(3)
    check(api("POST", "/api/cmd", {"op": "wait", "ms": 0})[0] == 200, "did not recover")


def flashmode_case():
    from serial.tools import list_ports
    code, r = api("POST", "/api/flashmode")
    check(code == 200, f"flashmode {code}")
    end = time.time() + 15
    rom = None
    while time.time() < end and not rom:
        try:  # pyserial can trip over sysfs while the device re-enumerates
            rom = next((p for p in list_ports.comports() if p.vid == VID and "JTAG" in (p.product or "")), None)
        except (TypeError, ValueError, OSError):
            rom = None
        time.sleep(0.25)
    check(rom, "ROM bootloader port did not appear")
    import subprocess
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "--port", rom.device, "--before", "no-reset",
                    "--after", "watchdog-reset", "chip-id"], check=True, capture_output=True)
    end = time.time() + 40
    while time.time() < end:
        try:
            if api("GET", "/api/status")[0] == 200:
                return
        except OSError:
            pass
        time.sleep(1)
    raise AssertionError("board did not come back after flashmode")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--flashmode", action="store_true", help="also test the reboot-to-bootloader API (board reboots)")
    a = ap.parse_args()
    devs = [evdev.InputDevice(p) for p in evdev.list_devices()]
    devs = [d for d in devs if d.info.vendor == VID]
    if not devs:
        sys.exit("no hidkvm input devices found")
    for d in devs:
        d.grab()
    print("grabbed: " + ", ".join(f"{d.path} {d.name}" for d in devs))
    ev = Events(devs)
    code, st = api("GET", "/api/status")
    if code != 200:
        sys.exit(f"status failed: {code} {st}")
    api("POST", "/api/resume")
    failed = 0
    for name, fn in RESULTS:
        ev.drain(0.2)
        t0 = time.time()
        try:
            fn(ev, st)
            print(f"ok   {name} ({time.time() - t0:.1f}s)")
        except Exception as x:  # noqa: BLE001 - report every failure and keep going
            failed += 1
            print(f"FAIL {name}: {x}")
    ev.stop = True
    for d in devs:
        try:
            d.ungrab()
        except OSError:
            pass
    if a.flashmode:
        try:
            flashmode_case()
            print("ok   flashmode: API reboot into the bootloader and back")
        except Exception as x:  # noqa: BLE001
            failed += 1
            import traceback
            traceback.print_exc()
            print(f"FAIL flashmode: {x}")
    total = len(RESULTS) + (1 if a.flashmode else 0)
    print(f"\n{total - failed}/{total} passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
