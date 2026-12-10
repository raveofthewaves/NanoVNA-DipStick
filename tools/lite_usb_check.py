#!/usr/bin/env python3
"""DipStick Lite USB command check, run on a real H after flashing.

Sends each USB command PC programs rely on and checks the H answers it, then
checks the commands Lite left out answer "name?" (unknown). Read-only: it
doesn't save, calibrate or reset anything.

    python3 tools/lite_usb_check.py [/dev/ttyACM0]

Needs pyserial (pip install pyserial). Exit code 0 when everything passes.
"""
import sys
import time

import serial

PROMPT = b"ch> "

# command, check on the answer (text without the echo and prompt)
KEPT = [
    ("version", lambda r: len(r.strip()) > 0),
    ("info", lambda r: "Board" in r),
    ("help", lambda r: "scan" in r and "data" in r),
    ("frequencies", lambda r: len(r.split()) >= 2 and r.split()[0].isdigit()),
    ("data 0", lambda r: len(r.splitlines()) >= 2 and len(r.splitlines()[0].split()) == 2),
    ("data 1", lambda r: len(r.splitlines()) >= 2 and len(r.splitlines()[0].split()) == 2),
    ("scan 7000000 7300000 11 7", lambda r: len(r.splitlines()) == 11 and len(r.splitlines()[0].split()) == 5),
    ("sweep", lambda r: len(r.split()) >= 2),
    ("pause", lambda r: "?" not in r),
    ("resume", lambda r: "?" not in r),
    ("cal", lambda r: "?" not in r),
    ("bandwidth", lambda r: "?" not in r),
    ("vbat", lambda r: "mV" in r or r.strip().isdigit()),
]
REMOVED = ["trace", "marker", "edelay", "s21offset", "measure", "smooth",
           "color", "transform", "config", "dump"]


def command(port, cmd, timeout=5.0):
    port.reset_input_buffer()
    port.write(cmd.encode() + b"\r")
    buf, end = b"", time.time() + timeout
    while time.time() < end:
        buf += port.read(port.in_waiting or 1)
        if buf.endswith(PROMPT):
            break
    text = buf.decode(errors="replace").replace("\r", "")
    lines = text.split("\n")
    if lines and lines[0].strip() == cmd:      # the H echoes the command
        lines = lines[1:]
    return "\n".join(l for l in lines if not l.startswith("ch>")).strip()


def main():
    dev = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
    port = serial.Serial(dev, 115200, timeout=0.2)
    command(port, "", 2)                        # wake the shell, read the banner
    fails = 0
    print("Kept commands")
    for cmd, ok in KEPT:
        r = command(port, cmd, 15 if cmd.startswith("scan") else 5)
        good = not r.endswith(cmd.split()[0] + "?") and ok(r)
        print(f"  {'ok  ' if good else 'FAIL'} {cmd}: {r.splitlines()[0][:60] if r else '(nothing)'}")
        fails += not good
    print("Left out of Lite (should be unknown)")
    for cmd in REMOVED:
        r = command(port, cmd)
        good = r.endswith(cmd + "?")
        print(f"  {'ok  ' if good else 'FAIL'} {cmd}: {r[:40] or '(nothing)'}")
        fails += not good
    command(port, "resume")
    print(f"\n{'ALL PASSED' if not fails else 'FAILED'}: {fails} failure(s)")
    return fails != 0


if __name__ == "__main__":
    sys.exit(main())
