#!/usr/bin/env python3
"""Event probe for the macOS hardware-in-the-loop test (tools/hil_macos.py).

A plain Tk window that logs every key, button and wheel event it receives to a
JSON-lines file. A window sees its own input without Accessibility or Input
Monitoring permission, which an SSH session cannot get, so this is how the test
observes what the board sent. hil_macos.py launches it into the logged-in GUI
session through Terminal (`open x.command`); nothing here needs to be typed.

  python3 macos_probe.py OUT.jsonl [--geometry WxH+X+Y]
"""
import json, sys, time, tkinter as tk

out_path = sys.argv[1]
geom = sys.argv[sys.argv.index("--geometry") + 1] if "--geometry" in sys.argv else "1200x700+360+190"
out = open(out_path, "a", buffering=1)


def log(kind, **kw):
    out.write(json.dumps({"t": time.time(), "k": kind, **kw}) + "\n")


root = tk.Tk()
root.title("hidkvm probe")
root.geometry(geom)
root.configure(bg="#203040")
root.attributes("-topmost", True)
tk.Label(root, text="hidkvm probe: keep this window in front", fg="white", bg="#203040",
         font=("Menlo", 20)).pack(pady=20)

root.bind_all("<KeyPress>", lambda e: log("kd", sym=e.keysym, ch=e.char, state=e.state, code=e.keycode))
# Tk's focus traversal swallows Tab before the "all" bindings run, so catch Tab on
# the window itself, which comes first in the binding order.
for seq in ("<Tab>", "<Shift-Tab>"):
    root.bind(seq, lambda e: (log("kd", sym=e.keysym, ch=e.char, state=e.state, code=e.keycode), "break")[1])
root.bind_all("<KeyRelease>", lambda e: log("ku", sym=e.keysym, state=e.state, code=e.keycode))
root.bind_all("<ButtonPress>", lambda e: log("bd", b=e.num, x=e.x_root, y=e.y_root))
root.bind_all("<ButtonRelease>", lambda e: log("bu", b=e.num, x=e.x_root, y=e.y_root))
root.bind_all("<MouseWheel>", lambda e: log("wh", d=e.delta, state=e.state))
root.bind_all("<Shift-MouseWheel>", lambda e: log("wh", d=e.delta, state=e.state, shift=True))
root.bind("<FocusIn>", lambda e: log("focus", on=True))
root.bind("<FocusOut>", lambda e: log("focus", on=False))
root.protocol("WM_DELETE_WINDOW", lambda: (log("closed"), root.destroy()))


def ready():
    root.lift()
    root.focus_force()
    log("ready", geometry=root.winfo_geometry())


root.after(300, ready)
root.mainloop()
