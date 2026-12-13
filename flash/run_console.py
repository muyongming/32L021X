#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
AT32L021: flash firmware, then open an INTERACTIVE debug console on USART1.

`make run` calls this script.  Flow:
  1) Program the firmware with OpenOCD and start the app deterministically
     (load MSP / reset vector from the flash vector table - a plain
     `reset run` leaves this chip stuck in its ROM bootloader).
  2) Open the USART1 debug port and relay keystrokes <-> serial bytes so you
     can type CLI commands (help/status/mute/unmute/i2c/...) and see replies.

The board's own CLI does local echo + line editing (backspace), so raw
keystrokes are forwarded one byte at a time and the MCU handles the display.

If --port is omitted, the first available COM port on this PC is used
automatically (each candidate is probed by actually opening it).

Examples:
  python flash/run_console.py                       # auto-detect first COM port
  python flash/run_console.py --port COM6
  python flash/run_console.py --interface daplink --no-flash
  python flash/run_console.py --cmd status --cmd unmute   # script mode
"""
import argparse
import os
import subprocess
import sys
import threading
import time

# Running as `python flash/run_console.py` puts flash/ on sys.path already, but
# `python -m flash.run_console` or an absolute invocation from another cwd does
# not - add it explicitly so `import toolchain` always resolves.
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
DEFAULT_IMAGE = toolchain.DEFAULT_IMAGE


def build_openocd_cmd(args, image):
    """One cfg does it all: target + optional program + vector-table start."""
    iface = "stlink.cfg" if args.interface == "stlink" else "cmsis-dap.cfg"
    transport = "hla_swd" if args.interface == "stlink" else "swd"
    oc = toolchain.ensure_openocd()      # $OPENOCD -> bundled -> PATH -> download
    scripts = toolchain.scripts_dir(oc)  # bundled first, else next to openocd
    toolchain.require_unified_cfg()

    cmd = [
        oc, "-s", scripts,
        "-f", os.path.join(scripts, "interface", iface),
        "-c", "transport select %s" % transport,
        "-c", "adapter speed %d" % args.speed,
    ]
    if not args.no_flash:
        cmd += ["-c", "set image_path %s" % toolchain.image_arg(image)]
    cmd += ["-f", UNIFIED_CFG]  # cfg ends with shutdown
    return cmd


def flash(args, image):
    if args.no_flash:
        print("[run] --no-flash: skipping programming, restarting flashed app only.")
    else:
        print("[run] programming %s via %s ..." % (image, args.interface))
    cmd = build_openocd_cmd(args, image)
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, errors="replace")
    keep = ("Starting app", "Programming", "Verified", "Verified OK",
            "Error", "error", "ERROR", "Programming failed", "** ")
    for line in p.stdout.splitlines():
        if any(k in line for k in keep):
            print("  " + line)
    if p.returncode != 0:
        print("[run] OpenOCD exited with code %d" % p.returncode)
        return p.returncode
    print("[run] firmware started.")
    return 0


def detect_port(baud):
    """Return the first COM port we can actually open, else None.

    Enumerates every serial port on the PC in the OS-reported order and probes
    each one by opening/closing it.  Ports held by a serial monitor (or with no
    driver access) are skipped, so the returned port is guaranteed usable.
    """
    from serial.tools import list_ports

    ports = list(list_ports.comports())
    if ports:
        print("[run] detected serial ports: %s" %
              ", ".join("%s (%s)" % (p.device, p.description) for p in ports))
        candidates = [p.device for p in ports]
    elif toolchain.IS_WINDOWS:
        # Some virtual COM drivers fail to enumerate; fall back to probing the
        # standard COM numbering so auto-detect still works in that case.
        # (Only meaningful on Windows - on Linux the device names are
        # /dev/ttyUSB0, /dev/ttyACM0, ... and cannot be guessed this way.)
        print("[run] enumeration returned no ports - probing COM1..COM256.")
        candidates = ["COM%d" % i for i in range(1, 257)]
    else:
        print("[run] enumeration returned no ports - checking /dev/ttyUSB*, /dev/ttyACM*.")
        import glob
        candidates = sorted(glob.glob("/dev/ttyUSB*") + glob.glob("/dev/ttyACM*")
                            + glob.glob("/dev/tty.usb*"))

    for device in candidates:
        try:
            probe = serial.Serial(device, baud, timeout=0.1)
            probe.close()
            print("[run] auto-selected first available port: %s" % device)
            return device
        except (serial.SerialException, OSError):
            continue
    print("[run] no openable serial port found - close your serial monitor or check the cable.")
    return None


def rx_relay(ser, stop):
    """Background: dump every byte from the board to stdout as it arrives."""
    while not stop.is_set():
        try:
            n = ser.in_waiting
            if n:
                data = ser.read(n)
                sys.stdout.buffer.write(data)
                sys.stdout.buffer.flush()
            else:
                time.sleep(0.01)
        except (serial.SerialException, OSError):
            break


def drain_boot_log(ser, quiet_window=0.4, limit=4.0):
    """Dump the board's power-on log before sending any scripted command.

    Programming ends with `resume`, so the MCU starts printing while OpenOCD
    is still shutting down.  Without draining first, those lines get mixed
    into the first command's reply and can be mistaken for I2C errors.
    """
    print("[console] --- boot log ---")
    end = time.time() + limit
    last = time.time()
    while time.time() < end:
        if ser.in_waiting:
            sys.stdout.buffer.write(ser.read(ser.in_waiting))
            sys.stdout.buffer.flush()
            last = time.time()
        elif time.time() - last >= quiet_window:
            break
        else:
            time.sleep(0.01)
    print("[console] --- end boot log ---\n")


def script_mode(ser, commands, wait):
    print("[console] script mode: %d command(s)" % len(commands))
    for c in commands:
        print("\n>>> %s" % c)
        ser.write((c + "\r\n").encode())
        ser.flush()
        end = time.time() + wait
        out = ""
        while time.time() < end:
            if ser.in_waiting:
                out += ser.read(ser.in_waiting).decode("utf-8", "replace")
            else:
                time.sleep(0.01)
        print(out.rstrip() if out.strip() else "(no reply)")


def interactive_mode(ser):
    print("[console] INTERACTIVE: type a command + Enter. ':q' or Ctrl+C to quit.")
    print("[console] try: help, status, mute, unmute, i2c 68 3, verify\r\n")
    try:
        import msvcrt  # Windows: raw per-keystroke reads
        line = bytearray()
        while True:
            if msvcrt.kbhit():
                ch = msvcrt.getwch()
                if ch in ("\r", "\n"):
                    ser.write(bytes(line) + b"\r\n")
                    ser.flush()
                    line.clear()
                elif ord(ch) == 3:          # Ctrl+C
                    print("\n[console] quit.")
                    break
                elif ch in ("\x00", "\xe0"):  # extended key: swallow + prefix
                    if msvcrt.kbhit():
                        msvcrt.getwch()
                else:
                    # Forward each keystroke; the board echoes and handles backspace.
                    b = ord(ch) & 0xFF
                    line.append(b)
                    ser.write(bytes([b]))
                    ser.flush()
            else:
                time.sleep(0.01)
    except ImportError:
        # POSIX fallback: line-buffered input (terminal echo stays local).
        try:
            for line in sys.stdin:
                if line.strip() == ":q":
                    break
                ser.write(line.encode())
                ser.flush()
        except KeyboardInterrupt:
            pass


def main():
    ap = argparse.ArgumentParser(description="Flash AT32L021 and open an interactive debug console")
    ap.add_argument("--port", default=None,
                    help="debug COM port (default: first available port detected)")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--image", default=DEFAULT_IMAGE)
    ap.add_argument("--interface", choices=("stlink", "daplink"), default="stlink")
    ap.add_argument("--speed", type=int, default=400)
    ap.add_argument("--no-flash", action="store_true", help="do not program, just restart the app")
    ap.add_argument("--no-console", action="store_true", help="flash/start only, do not open the console")
    ap.add_argument("--cmd", action="append", default=[], help="script command (enables script mode)")
    ap.add_argument("--wait", type=float, default=0.6, help="seconds to wait per scripted command")
    args = ap.parse_args()
    _ensure_serial()

    # Resolve the debug port: explicit --port wins, otherwise auto-detect the
    # first openable COM port (skip ones held by a serial monitor).
    if not args.port:
        args.port = detect_port(args.baud)
        if not args.port:
            return 1

    image = args.image if os.path.isfile(args.image) else DEFAULT_IMAGE
    if not os.path.isfile(image):
        print("[run] firmware image not found: %s (run make first)" % image)
        return 1

    rc = flash(args, image)
    if rc != 0:
        return rc
    if args.no_console:
        print("[run] done (console not requested).")
        return 0

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.1)
    except serial.SerialException as e:
        print("[run] cannot open %s: %s" % (args.port, e))
        print("[run] close any serial monitor holding this port, then retry.")
        return 1
    # In script mode the commands and the replies must be read by ONE owner;
    # the background relay thread would steal bytes and interleave the log.
    stop = threading.Event()
    t = None
    try:
        if args.cmd:
            drain_boot_log(ser)
            script_mode(ser, args.cmd, args.wait)
        else:
            t = threading.Thread(target=rx_relay, args=(ser, stop), daemon=True)
            t.start()
            interactive_mode(ser)
    finally:
        stop.set()
        if t is not None:
            t.join(1.0)
        ser.close()
        print("\n[console] closed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
