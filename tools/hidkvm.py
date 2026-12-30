#!/usr/bin/env python3
"""hidkvm client. Python 3 standard library only.

  export HIDKVM_HOST=hidkvm.local HIDKVM_TOKEN=...   (no token needed if the board has auth off)
  hidkvm.py status
  hidkvm.py type "hello world"           hidkvm.py key ctrl+alt+t
  hidkvm.py click 800 450 [--right] [--double]
  hidkvm.py move 800 450                 hidkvm.py moverel 30 -10
  hidkvm.py scroll -3                    hidkvm.py drag 100 100 600 400
  hidkvm.py steps '[{"op":"key","keys":"cmd+space"},{"op":"type","text":"Terminal\\n"}]'
  hidkvm.py pause | resume | log | flashmode | reboot
  hidkvm.py output ble | ble pair [--seconds 120] | ble disconnect [--hold 300] | ble forget
  hidkvm.py screen [--size 2560x1440] | shot out.bmp
  hidkvm.py show screenshot.png [--stay]   (target page; needs Pillow)
  hidkvm.py look --ssh alex@mac out.png [--show]   (screenshot via the board, see below)

Exit codes: 0 ok, 1 refused by the board, 2 usage, 3 board unreachable.
"""
import argparse, json, math, os, shlex, struct, subprocess, sys, time, urllib.error, urllib.request

DISPLAY = 466     # round display diameter, px
VIEW_DIAM = 440   # the picture's corners sit on this circle, clear of the bezel


def fit_in_circle(w, h, diam=VIEW_DIAM):
    """Largest w:h rectangle whose corners fit in a circle of `diam` px."""
    t = math.atan2(h, w)
    return max(1, min(DISPLAY, int(diam * math.cos(t)))), max(1, min(DISPLAY, int(diam * math.sin(t))))


def rgb565(rgb_bytes):
    """Packed RGB888 -> RGB565 little-endian, which is the display's native order."""
    out = bytearray(len(rgb_bytes) // 3 * 2)
    for i in range(0, len(rgb_bytes) // 3):
        r, g, b = rgb_bytes[3 * i], rgb_bytes[3 * i + 1], rgb_bytes[3 * i + 2]
        struct.pack_into("<H", out, 2 * i, ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3))
    return bytes(out)


# `look`: the board presses the OS's own screenshot shortcut, then the file is fetched over
# SSH and removed from the target at once. A hardware keyboard needs no Screen Recording
# permission, which is what stops `screencapture` over SSH on a Mac.
LOOK = {
    "macos": {
        "keys": "cmd+shift+3",
        # where the shortcut saves: the user's setting, else the Desktop
        "dir": "d=$(defaults read com.apple.screencapture location 2>/dev/null) || d=~/Desktop; "
               "eval echo \"$d\"",
        "glob": "Screenshot*",
    },
}


# One SSH connection for the whole look (polling makes several round trips).
SSH_OPTS = ["-o", "BatchMode=yes", "-o", "ControlMaster=auto", "-o", "ControlPersist=60",
            "-o", "ControlPath=/tmp/hidkvm-ssh-%C"]


def ssh(target, script, timeout=30):
    r = subprocess.run(["ssh", *SSH_OPTS, target, script], capture_output=True,
                       text=True, timeout=timeout)
    if r.returncode:
        raise RuntimeError(f"ssh {target}: {r.stderr.strip() or r.returncode}")
    return r.stdout.strip()


def look(target, out, os_name="macos", wait=20.0):
    """Press the screenshot shortcut through the board, copy the new file to `out`,
    delete it on the target. Returns the remote file name that was taken."""
    spec = LOOK[os_name]
    mark = f"/tmp/.hidkvm-look-{os.getpid()}"
    d = ssh(target, f"touch {mark}; {spec['dir']}")
    code, r = call("POST", "/api/cmd", {"op": "key", "keys": spec["keys"]})
    if code != 200:
        ssh(target, f"rm -f {mark}")
        raise RuntimeError(f"board refused the shortcut: {code} {r}")
    # The file appears a few seconds later (after the floating thumbnail on macOS) and
    # grows while it is written: wait for a new file whose size stops changing.
    find = (f"find {shlex.quote(d)} -maxdepth 1 -newer {mark} -name {shlex.quote(spec['glob'])} "
            "-exec stat -f '%z %N' {} + 2>/dev/null | head -1")
    end, last = time.time() + wait, None
    while time.time() < end:
        line = ssh(target, find)
        if line:
            size, name = line.split(" ", 1)
            if last == line and int(size) > 0:
                break
            last = line
        time.sleep(0.5)
    else:
        ssh(target, f"rm -f {mark}")
        raise RuntimeError(f"no new screenshot in {d} after {wait:.0f}s (is anyone logged in?)")
    q = shlex.quote(name)
    jpg = f"{mark}.jpg"
    # A 4K PNG is ~13 MB; for a .jpg output convert on the target first (sips is built in).
    send = (f"sips -s format jpeg -s formatOptions 80 {q} --out {jpg} >/dev/null && cat {jpg}"
            if out.lower().endswith((".jpg", ".jpeg")) and os_name == "macos" else f"cat -- {q}")
    try:
        # cat over ssh, not scp: macOS names screenshots with U+202F before "AM", which
        # scp's filename check rejects ("filename does not match request").
        with open(out, "wb") as f:
            subprocess.run(["ssh", *SSH_OPTS, target, send], stdout=f, check=True, timeout=60)
    finally:
        ssh(target, f"rm -f {q} {mark} {jpg}")  # the user's rule: leave no screenshot on the target
    return name


def show(path, stay=False):
    """Fit an image into the round display and push it to the target page."""
    try:
        from PIL import Image
    except ImportError:
        sys.exit("show needs Pillow: pip install pillow")
    img = Image.open(path).convert("RGB")
    w, h = fit_in_circle(*img.size)
    img = img.resize((w, h), Image.LANCZOS)
    return call("POST", "/api/target", data=rgb565(img.tobytes()),
                headers={"Content-Type": "application/octet-stream", "X-Width": str(w),
                         "X-Height": str(h), "X-Show": "0" if stay else "1"})


def call(method, path, body=None, raw=False, data=None, headers=None):
    host = os.environ.get("HIDKVM_HOST", "hidkvm.local")
    token = os.environ.get("HIDKVM_TOKEN", "")
    if data is None and body is not None:
        data = json.dumps(body).encode()
        headers = {"Content-Type": "application/json", **(headers or {})}
    req = urllib.request.Request(f"http://{host}{path}", data=data, method=method)
    if token:  # not needed when the board runs with auth off
        req.add_header("Authorization", "Bearer " + token)
    for k, v in (headers or {}).items():
        req.add_header(k, v)
    try:
        with urllib.request.urlopen(req, timeout=60) as r:
            b = r.read()
            return r.status, b if raw else json.loads(b or b"{}")
    except urllib.error.HTTPError as err:
        b = err.read()
        try:
            return err.code, json.loads(b)
        except ValueError:
            return err.code, {"ok": False, "error": b.decode("utf-8", "replace")}
    except OSError as err:
        print(f"board unreachable at {host}: {err}", file=sys.stderr)
        sys.exit(3)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name in ("status", "pause", "resume", "log", "flashmode", "reboot"):
        sub.add_parser(name)
    p = sub.add_parser("type"); p.add_argument("text")
    p = sub.add_parser("key"); p.add_argument("keys"); p.add_argument("--hold", type=int, metavar="MS", help="hold the keys down this long")
    p = sub.add_parser("click"); p.add_argument("x", type=int, nargs="?"); p.add_argument("y", type=int, nargs="?")
    p.add_argument("--right", action="store_true"); p.add_argument("--middle", action="store_true")
    p.add_argument("--double", action="store_true")
    p = sub.add_parser("move"); p.add_argument("x", type=int); p.add_argument("y", type=int)
    p = sub.add_parser("moverel"); p.add_argument("dx", type=int); p.add_argument("dy", type=int)
    p = sub.add_parser("scroll"); p.add_argument("dy", type=int, help="+ up, - down")
    p = sub.add_parser("drag")
    for n in ("x1", "y1", "x2", "y2"):
        p.add_argument(n, type=int)
    p = sub.add_parser("steps"); p.add_argument("json", help="JSON array of steps, or @file")
    p = sub.add_parser("screen"); p.add_argument("--size", help="target screen WxH in pixels")
    p = sub.add_parser("shot"); p.add_argument("out", help="write the board's own display as BMP")
    p = sub.add_parser("show", help="put a screenshot of the target computer on the board's target page")
    p.add_argument("image"); p.add_argument("--stay", action="store_true", help="don't switch the display to it")
    p = sub.add_parser("output", help="where reports go: usb, ble (Bluetooth) or both")
    p.add_argument("to", choices=("usb", "ble", "both"))
    p = sub.add_parser("ble", help="Bluetooth: open the pairing window, drop the connected host, or forget every bond")
    p.add_argument("action", choices=("pair", "disconnect", "forget")); p.add_argument("--seconds", type=int, default=120)
    p.add_argument("--hold", type=int, default=300, metavar="S", help="disconnect: keep that host out this long (0..3600)")
    p = sub.add_parser("look", help="screenshot the target with its own shortcut, fetch it over SSH, delete it there")
    p.add_argument("out"); p.add_argument("--ssh", required=True, metavar="USER@HOST", help="the target, over SSH")
    p.add_argument("--os", default="macos", choices=sorted(LOOK)); p.add_argument("--show", action="store_true",
                                                                                   help="also put it on the board's target page")
    a = ap.parse_args()

    if a.cmd in ("status", "log"):
        code, r = call("GET", "/api/" + a.cmd)
    elif a.cmd in ("pause", "resume", "flashmode", "reboot"):
        code, r = call("POST", "/api/" + a.cmd)
    elif a.cmd == "screen":
        if a.size:
            w, h = (int(v) for v in a.size.lower().split("x"))
            code, r = call("POST", "/api/config", {"screen_w": w, "screen_h": h})
        else:
            code, s = call("GET", "/api/status")
            r = s.get("pointer", s)
    elif a.cmd == "output":
        code, r = call("POST", "/api/config", {"output": a.to})
    elif a.cmd == "ble":
        body = {"pair": {"pair": True, "seconds": a.seconds}, "disconnect": {"disconnect": True, "hold_s": a.hold},
                "forget": {"forget": True}}[a.action]
        code, r = call("POST", "/api/ble", body)
    elif a.cmd == "shot":
        code, b = call("GET", "/api/screen.bmp", raw=True)
        if code == 200:
            with open(a.out, "wb") as f:
                f.write(b)
            r = {"ok": True, "saved": a.out, "bytes": len(b)}
        else:
            r = b
    elif a.cmd == "look":
        t0 = time.time()
        try:
            name = look(a.ssh, a.out, a.os)
        except (RuntimeError, subprocess.SubprocessError) as e:
            print(json.dumps({"ok": False, "error": str(e)}, indent=2))
            sys.exit(1)
        code, r = 200, {"ok": True, "saved": a.out, "taken": os.path.basename(name), "deleted_on_target": True,
                        "seconds": round(time.time() - t0, 1)}
        if a.show:
            scode, sr = show(a.out, False)
            r["shown_on_board"] = scode == 200
    elif a.cmd == "show":
        code, r = show(a.image, a.stay)
    else:
        step = {}
        if a.cmd == "type":
            step = {"op": "type", "text": a.text}
        elif a.cmd == "key":
            step = {"op": "key", "keys": a.keys, **({"hold_ms": a.hold} if a.hold else {})}
        elif a.cmd == "click":
            step = {"op": "click", "button": "right" if a.right else "middle" if a.middle else "left",
                    "count": 2 if a.double else 1}
            if a.x is not None and a.y is not None:
                step.update(x=a.x, y=a.y)
        elif a.cmd == "move":
            step = {"op": "move", "x": a.x, "y": a.y}
        elif a.cmd == "moverel":
            step = {"op": "moverel", "dx": a.dx, "dy": a.dy}
        elif a.cmd == "scroll":
            step = {"op": "scroll", "dy": a.dy}
        elif a.cmd == "drag":
            step = {"steps": [{"op": "down", "x": a.x1, "y": a.y1}, {"op": "wait", "ms": 50},
                              {"op": "move", "x": a.x2, "y": a.y2}, {"op": "wait", "ms": 50}, {"op": "up"}]}
        elif a.cmd == "steps":
            src = open(a.json[1:]).read() if a.json.startswith("@") else a.json
            steps = json.loads(src)
            step = {"steps": steps} if isinstance(steps, list) else steps
        code, r = call("POST", "/api/cmd", step)

    print(json.dumps(r, indent=2))
    sys.exit(0 if 200 <= code < 300 else 1)


if __name__ == "__main__":
    main()
