#!/usr/bin/env python3
"""Hardware-in-the-loop test against a Mac: run it ON the Mac the board is plugged into.

  HIDKVM_HOST=hidkvm.local [HIDKVM_TOKEN=...] /usr/bin/python3 tools/hil_macos.py

What it reads back, none of which needs Accessibility, Input Monitoring or Screen
Recording permission (an SSH session cannot be granted those):
  - the cursor position, from CoreGraphics (ctypes, no PyObjC);
  - keys, buttons and wheel, from a Tk window (tools/macos_probe.py) that it opens in
    the logged-in GUI session with `open`. Keep that window in front while it runs.

Needs a Python with Tk for the probe (Homebrew's; set PROBE_PYTHON otherwise). The
pointer never visits the screen corners, which macOS uses for hot corners.
"""
import ctypes, ctypes.util, json, os, shutil, subprocess, sys, tempfile, time, urllib.error, urllib.request

HOST = os.environ.get("HIDKVM_HOST", "hidkvm.local")
TOKEN = os.environ.get("HIDKVM_TOKEN", "")
PROBE_PY = os.environ.get("PROBE_PYTHON", "/opt/homebrew/bin/python3")
HERE = os.path.dirname(os.path.abspath(__file__))
WIN = (360, 190, 1200, 700)  # probe window x, y, w, h in points


def api(method, path, body=None):
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(f"http://{HOST}{path}", data=data, method=method)
    if TOKEN:
        req.add_header("Authorization", "Bearer " + TOKEN)
    if data is not None:
        req.add_header("Content-Type", "application/json")
    try:
        with urllib.request.urlopen(req, timeout=40) as r:
            return r.status, json.loads(r.read() or b"{}")
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b"{}")


def cmd(body):
    code, r = api("POST", "/api/cmd", body)
    check(code == 200, f"cmd {code} {r}")
    return r


# ---- CoreGraphics: cursor and display size, in points ----
_cg = ctypes.CDLL(ctypes.util.find_library("CoreGraphics"))


class _Pt(ctypes.Structure):
    _fields_ = [("x", ctypes.c_double), ("y", ctypes.c_double)]


_cg.CGEventCreate.restype = ctypes.c_void_p
_cg.CGEventCreate.argtypes = [ctypes.c_void_p]
_cg.CGEventGetLocation.restype = _Pt
_cg.CGEventGetLocation.argtypes = [ctypes.c_void_p]
_cg.CGMainDisplayID.restype = ctypes.c_uint32
_cg.CGDisplayPixelsWide.restype = _cg.CGDisplayPixelsHigh.restype = ctypes.c_size_t
_cg.CFRelease.argtypes = [ctypes.c_void_p]


def cursor():
    e = _cg.CGEventCreate(None)
    p = _cg.CGEventGetLocation(e)
    _cg.CFRelease(e)
    return round(p.x), round(p.y)


def display():
    d = _cg.CGMainDisplayID()
    return _cg.CGDisplayPixelsWide(d), _cg.CGDisplayPixelsHigh(d)


# ---- probe window ----
class Probe:
    def __init__(self):
        self.dir = tempfile.mkdtemp(prefix="hidkvm-probe-")
        self.log = os.path.join(self.dir, "events.jsonl")
        self.pos = 0
        x, y, w, h = WIN
        args = [f"{HERE}/macos_probe.py", self.log, "--geometry", f"{w}x{h}+{x}+{y}"]
        # A framework Python ships an app bundle; `open` starts it in the GUI session
        # (an SSH child cannot reach the window server) and leaves no Terminal window.
        app = subprocess.run([PROBE_PY, "-c", "import os, sys; print(os.path.join(sys.base_prefix, 'Resources', 'Python.app'))"],
                             capture_output=True, text=True).stdout.strip()
        if app and os.path.isdir(app):
            subprocess.run(["open", "-n", app, "--args", *args], check=True)
        else:  # fall back to Terminal, which leaves a finished window behind
            script = os.path.join(self.dir, "probe.command")
            with open(script, "w") as f:
                f.write("#!/bin/sh\nexec '" + "' '".join([PROBE_PY, *args]) + "'\n")
            os.chmod(script, 0o700)
            subprocess.run(["open", script], check=True)
        end = time.time() + 20
        while time.time() < end and not any(e["k"] == "ready" for e in self.read()):
            time.sleep(0.2)
        check(os.path.exists(self.log), "probe window did not start (Tk missing? see PROBE_PYTHON)")

    def read(self):
        if not os.path.exists(self.log):
            return []
        with open(self.log) as f:
            f.seek(self.pos)
            data = f.read()
            self.pos = f.tell()
        return [json.loads(l) for l in data.splitlines() if l.strip()]

    def drain(self, settle=0.5):
        time.sleep(settle)
        return self.read()

    def close(self):
        subprocess.run(["pkill", "-f", self.log])
        shutil.rmtree(self.dir, ignore_errors=True)  # leave nothing behind on the target


def check(cond, msg):
    if not cond:
        raise AssertionError(msg)


CASES = []


def case(name):
    def wrap(fn):
        CASES.append((name, fn))
        return fn
    return wrap


def inside(dx=600, dy=420):
    return WIN[0] + dx, WIN[1] + dy


@case("status: USB mounted in report protocol")
def t_status(p):
    code, s = api("GET", "/api/status")
    check(code == 200 and s["usb"]["mounted"] and s["usb"]["protocol"] == "report", f"status {code} {s.get('usb')}")


@case("move: absolute pixels land exactly (points)")
def t_move(p):
    w, h = display()
    code, r = api("POST", "/api/config", {"screen_w": w, "screen_h": h})
    check(code == 200, f"config {code}")
    for x, y in [(400, 300), (w // 2, h // 2), (8, h // 2), (w - 9, h // 2), (w // 2, 8), (w - 300, h - 200)]:
        cmd({"op": "move", "x": x, "y": y})
        time.sleep(0.15)
        got = cursor()
        check(abs(got[0] - x) <= 1 and abs(got[1] - y) <= 1, f"move to {(x, y)} landed at {got}")


@case("click: left, right, middle, double, at the pointer position")
def t_click(p):
    x, y = inside()
    cmd({"op": "click", "x": x, "y": y})  # also focuses the probe
    p.drain()
    for button, num in (("left", 1), ("right", 2), ("middle", 3)):
        cmd({"op": "click", "x": x, "y": y, "button": button})
        ev = [e for e in p.drain() if e["k"] in ("bd", "bu")]
        check([(e["k"], e["b"]) for e in ev] == [("bd", num), ("bu", num)], f"{button}: {ev}")
        check(all((e["x"], e["y"]) == (x, y) for e in ev), f"{button} at {[(e['x'], e['y']) for e in ev]}")
    cmd({"op": "click", "x": x, "y": y, "count": 2})
    ev = [e["k"] for e in p.drain() if e["k"] in ("bd", "bu")]
    check(ev == ["bd", "bu", "bd", "bu"], f"double: {ev}")


@case("type: printable ASCII arrives exactly")
def t_type(p):
    x, y = inside()
    cmd({"op": "click", "x": x, "y": y})
    p.drain()
    text = "Hello, World! 123 ~`{}|:\"<>? [];'\\,./ -=_+ end"
    cmd({"op": "type", "text": text})
    got = "".join(e["ch"] for e in p.drain(0.8) if e["k"] == "kd" and e["ch"] and e["sym"] not in ("Shift_L", "Shift_R"))
    check(got == text, f"typed {text!r}, got {got!r}")


@case("keys: modifiers (cmd = Meta, alt = Option) and named keys")
def t_keys(p):
    want = [("cmd", "Meta_L"), ("alt", "Alt_L"), ("ctrl", "Control_L"), ("shift", "Shift_L"),
            ("rcmd", "Meta_R"), ("ralt", "Alt_R"), ("left", "Left"), ("right", "Right"), ("up", "Up"),
            ("down", "Down"), ("home", "Home"), ("end", "End"), ("pageup", "Prior"), ("pagedown", "Next"),
            ("esc", "Escape"), ("tab", "Tab"), ("enter", "Return"), ("backspace", "BackSpace"),
            ("delete", "Delete"), ("f5", "F5"), ("f6", "F6")]
    p.drain()
    for name, sym in want:
        cmd({"op": "key", "keys": name})
        downs = [e["sym"] for e in p.drain(0.25) if e["k"] == "kd"]
        check(sym in downs, f"{name}: expected {sym}, got {downs}")
    cmd({"op": "key", "keys": "ctrl+shift+a"})
    ev = [e for e in p.drain() if e["k"] == "kd"]
    a = [e for e in ev if e["sym"].lower() == "a"]
    check(a and a[0]["state"] & 0x5 == 0x5, f"ctrl+shift+a: {ev}")


@case("drag: down at one point, up at another")
def t_drag(p):
    (x1, y1), (x2, y2) = inside(200, 300), inside(800, 500)
    cmd({"steps": [{"op": "down", "x": x1, "y": y1}, {"op": "wait", "ms": 80},
                   {"op": "move", "x": x2, "y": y2}, {"op": "wait", "ms": 80}, {"op": "up"}]})
    ev = [e for e in p.drain() if e["k"] in ("bd", "bu")]
    check([(e["k"], e["x"], e["y"]) for e in ev] == [("bd", x1, y1), ("bu", x2, y2)], f"drag {ev}")


@case("scroll: +dy shows what is above, one wheel event per notch")
def t_scroll(p):
    natural = subprocess.run(["defaults", "read", "-g", "com.apple.swipescrolldirection"],
                             capture_output=True, text=True).stdout.strip() != "0"
    code, r = api("POST", "/api/config", {"scroll_invert": natural})
    check(code == 200 and r["scroll_invert"] == natural, f"config {code} {r}")
    x, y = inside()
    cmd({"op": "move", "x": x, "y": y})
    p.drain()
    for dy in (3, -3, 1, -1):
        cmd({"op": "scroll", "dy": dy})
        d = [e["d"] for e in p.drain(0.6) if e["k"] == "wh"]
        # Tk: positive delta = scroll up. macOS accelerates, so magnitudes vary; the count
        # of events and every sign must not.
        check(len(d) == abs(dy) and all((v > 0) == (dy > 0) for v in d), f"scroll {dy}: deltas {d}")


@case("moverel: moves in the asked direction (macOS accelerates, so not exact)")
def t_moverel(p):
    x, y = inside()
    cmd({"op": "move", "x": x, "y": y})
    time.sleep(0.1)
    for dx, dy in ((60, 0), (0, 60), (-60, 0), (0, -60)):
        a = cursor()
        cmd({"op": "moverel", "dx": dx, "dy": dy})
        time.sleep(0.15)
        b = cursor()
        mx, my = b[0] - a[0], b[1] - a[1]
        check((mx > 0) == (dx > 0) if dx else abs(mx) <= 2, f"moverel {dx},{dy}: moved {mx},{my}")
        check((my > 0) == (dy > 0) if dy else abs(my) <= 2, f"moverel {dx},{dy}: moved {mx},{my}")


@case("leds: Caps Lock toggles, and the Mac's LED state comes back to the board")
def t_leds(p):
    def caps():
        return api("GET", "/api/status")[1]["usb"]["caps_lock"]
    start = caps()
    for want in (not start, start):
        cmd({"op": "key", "keys": "capslock"})  # firmware holds it 120 ms; macOS needs ~100
        time.sleep(0.4)
        check(caps() == want, f"caps lock should be {want}")


@case("pause: commands refused while paused, then work again")
def t_pause(p):
    p.drain()
    check(api("POST", "/api/pause")[0] == 200, "pause")
    code, _ = api("POST", "/api/cmd", {"op": "type", "text": "x"})
    check(code == 423, f"paused cmd got {code}")
    check(api("POST", "/api/resume")[0] == 200, "resume")
    got = [e["sym"] for e in p.drain() if e["k"] == "kd"]
    check(not got, f"input arrived while paused: {got}")
    cmd({"op": "wait", "ms": 0})


def ble():
    return api("GET", "/api/status")[1]["ble"]


@case("ble disconnect: the host stays out while held, and comes back once the hold is lifted")
def t_ble_disconnect(p):
    b = ble()
    if not b["ready"]:
        print("     (skipped: not linked over Bluetooth)")
        return
    peer, drops = b["peer"], b["held_drops"]
    code, r = api("POST", "/api/ble", {"disconnect": True, "hold_s": 60})
    check(code == 200 and r["held"] == peer, f"disconnect {code} {r}")
    # With the window open the board advertises, so the Mac tries to come back and is refused.
    check(api("POST", "/api/ble", {"pair": True, "seconds": 15})[0] == 200, "pair")
    time.sleep(12)
    b = ble()
    check(not b["ready"] and b["held"] == peer and b["hold_s"] > 0, f"held host got back in: {b}")
    print(f"     (refused the held host {b['held_drops'] - drops} time(s))")
    # A disconnect with nothing connected only lifts the hold.
    code, r = api("POST", "/api/ble", {"disconnect": True, "hold_s": 0})
    check(code == 200 and r["held"] == "-", f"lift hold {code} {r}")
    deadline = time.time() + 60
    while time.time() < deadline and not ble()["ready"]:
        time.sleep(0.5)
    b = ble()
    check(b["ready"] and b["peer"] == peer, f"host did not come back: {b}")


def main():
    print(f"board {HOST}, display {display()} points")
    p = Probe()
    failed = 0
    try:
        for name, fn in CASES:
            t0 = time.time()
            try:
                p.drain(0.3)  # nothing left over from the previous case
                fn(p)
                print(f"ok   {name} ({time.time() - t0:.1f}s)")
            except Exception as x:  # noqa: BLE001
                failed += 1
                print(f"FAIL {name}: {x}")
    finally:
        api("POST", "/api/cmd", {"op": "release"})
        p.close()
    print(f"\n{len(CASES) - failed}/{len(CASES)} passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
