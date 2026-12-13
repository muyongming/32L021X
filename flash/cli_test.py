#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
AT32L021 debug-CLI interactive test
===================================
Opens the USART1 debug console and sends CLI commands from a script, printing
everything the board replies.  Optionally flashes + resets first.

Examples:
  python cli_test.py --port COM6
  python cli_test.py --port COM6 --flash
  python cli_test.py --port COM6 --cmd "status" --cmd "i2c 68 3"
  python cli_test.py --port COM6 --script       # run the built-in demo sequence
"""
import argparse
import os
import subprocess
import sys
import time

_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

import toolchain

# pyserial 延迟到真正开串口时再导入：`--help` 不该因为没装依赖就失败，
# CI 也就不必为了跑一次 --help 去联网 pip install pyserial。
serial = None


def _ensure_serial():
    global serial
    if serial is None:
        serial = toolchain.require_pyserial()
    return serial

REPO = toolchain.REPO
SCRIPTS = toolchain.SCRIPTS
UNIFIED_CFG = toolchain.UNIFIED_CFG   # the only cfg
IMAGE = toolchain.DEFAULT_IMAGE

DEMO = [
    "help",
    "status",
    "i2c 68 3",
    "mute",
    "unmute",
    "eq bass",
    "rxcmd AA 55 01 01 00 02",   # inject a real MUTE frame into local parser
    "tx AA 55 02 01 00 03",      # forward a raw frame out PA2
]


def flash_and_reset(args):
    iface = "stlink.cfg" if args.interface == "stlink" else "cmsis-dap.cfg"
    transport = "hla_swd" if args.interface == "stlink" else "swd"
    img = toolchain.image_arg(IMAGE)
    oc = toolchain.ensure_openocd()
    scripts = toolchain.scripts_dir(oc)
    cmd = [
        oc, "-s", scripts,
        "-f", os.path.join(scripts, "interface", iface),
        "-c", "transport select %s" % transport,
        "-c", "adapter speed %d" % args.speed,
        "-c", "set image_path %s" % img,
        "-f", UNIFIED_CFG,  # program + vector-table start + shutdown
    ]
    print("[test] flashing %s ..." % img)
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, errors="replace")
    if p.stdout:
        print("\n".join(l for l in p.stdout.splitlines()
                        if any(k in l for k in ("Programming", "Verified", "Error", "error"))))
    return p.returncode


def drain(ser, seconds):
    end = time.time() + seconds
    out = ""
    while time.time() < end:
        n = ser.in_waiting
        if n:
            out += ser.read(n).decode("utf-8", errors="replace")
        else:
            time.sleep(0.01)
    return out


def main():
    ap = argparse.ArgumentParser(description="Debug-CLI interactive test over USART1")
    ap.add_argument("--port", required=True, help="debug COM port, e.g. COM6")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--flash", action="store_true", help="flash + reset before testing")
    ap.add_argument("--interface", choices=("stlink", "daplink"), default="stlink")
    ap.add_argument("--speed", type=int, default=400)
    ap.add_argument("--cmd", action="append", default=[], help="a CLI command to send")
    ap.add_argument("--script", action="store_true", help="run built-in demo sequence")
    ap.add_argument("--wait", type=float, default=0.5, help="seconds to wait per command")
    args = ap.parse_args()
    _ensure_serial()

    if args.flash:
        rc = flash_and_reset(args)
        if rc != 0:
            print("[test] flash failed (code %d)" % rc)
            return 1
        time.sleep(0.5)

    ser = serial.Serial(args.port, args.baud, timeout=0.1)
    ser.reset_input_buffer()

    # Banner after reset / connection
    print("===== board output =====")
    print(drain(ser, 1.0).rstrip())

    commands = args.cmd if args.cmd else (DEMO if args.script else [])
    if not commands:
        print("[test] no commands given; use --cmd or --script (or open a terminal).")
        ser.close()
        return 0

    for c in commands:
        print("\n>>> %s" % c)
        ser.write((c + "\r\n").encode())
        ser.flush()
        reply = drain(ser, args.wait)
        print(reply.rstrip() if reply.strip() else "(no reply)")

    print("\n===== done =====")
    ser.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
