#!/usr/bin/env python3
"""hidkvm client. Python 3 standard library only.

  export HIDKVM_HOST=hidkvm.local HIDKVM_TOKEN=...
  hidkvm.py status
  hidkvm.py type "hello world"           hidkvm.py key ctrl+alt+t
  hidkvm.py click 800 450 [--right] [--double]
  hidkvm.py move 800 450                 hidkvm.py moverel 30 -10
  hidkvm.py scroll -3                    hidkvm.py drag 100 100 600 400
  hidkvm.py steps '[{"op":"key","keys":"cmd+space"},{"op":"type","text":"Terminal\\n"}]'
  hidkvm.py pause | resume | log | flashmode | reboot
  hidkvm.py screen [--size 2560x1440] | shot out.bmp

Exit codes: 0 ok, 1 refused by the board, 2 usage, 3 board unreachable.
"""
import argparse, json, os, sys, urllib.error, urllib.request


def call(method, path, body=None, raw=False):
    host = os.environ.get("HIDKVM_HOST", "hidkvm.local")
    token = os.environ.get("HIDKVM_TOKEN", "")
    data = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(f"http://{host}{path}", data=data, method=method)
    req.add_header("Authorization", "Bearer " + token)
    if data is not None:
        req.add_header("Content-Type", "application/json")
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
    p = sub.add_parser("key"); p.add_argument("keys")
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
    elif a.cmd == "shot":
        code, b = call("GET", "/api/screen.bmp", raw=True)
        if code == 200:
            with open(a.out, "wb") as f:
                f.write(b)
            r = {"ok": True, "saved": a.out, "bytes": len(b)}
        else:
            r = b
    else:
        step = {}
        if a.cmd == "type":
            step = {"op": "type", "text": a.text}
        elif a.cmd == "key":
            step = {"op": "key", "keys": a.keys}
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
