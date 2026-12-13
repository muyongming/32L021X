#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
AT32L021 one-shot debug runner
==============================
Connect the hardware, then run this script to:
  1. flash build/firmware.elf with the bundled Artery OpenOCD (ST-Link / DAP-Link),
  2. reset the target so the firmware runs from scratch,
  3. capture the USART1 (PA9/PA10, 115200) debug console,
  4. print the boot log and check I2C2 / FS2105SE init markers (PASS / FAIL).

Hardware wiring:
  SWD : PA13=SWDIO, PA14=SWCLK, GND common with the debugger.
  Debug UART: PA9=TX, PA10=RX -> USB-TTL adapter -> a COM port.

Examples (Windows):
  flash\\debug_run.bat                       # flash + capture, auto-detect COM port
  flash\\debug_run.bat --port COM6            # specify the debug COM port
  flash\\debug_run.bat --interface daplink    # use CMSIS-DAP instead of ST-Link
  flash\\debug_run.bat --no-flash             # skip programming, reset + capture only
  flash\\debug_run.bat --capture-only         # no debugger, press RESET manually

Requires Python 3 and pyserial (pip install pyserial).
"""

import argparse
import os
import shutil
import subprocess
import sys
import threading
import time
from datetime import datetime

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # flash/ -> repo root

DEFAULT_IMAGE = os.path.join(REPO, "build", "firmware.elf")
BUNDLED_OC = os.path.join(REPO, "tools", "artery-openocd",
                          "bin-windows_amd64", "openocd.exe")
SCRIPTS = os.path.join(REPO, "tools", "artery-openocd", "scripts")
UNIFIED_CFG = os.path.join(REPO, "flash", "at32l021.cfg")  # the only cfg

# Startup log markers printed by main.c / i2c.c / fs2105se.c / fs2105se_preset.c
CHECKS = [
    ("Firmware build",     "build: ",                            True),
    ("Clock report",       "SCLK=",                              True),
    ("I2C2 speed",         "CLKCTRL=",                           True),
    ("I2C2 pins (PA0/PA1)","[I2C2] PA0=SCL PA1=SDA",             True),
    ("FS2105SE DEVID",     "[FS] DEVID=0x2019 OK",               True),
    ("Official preset",    "[FS] preset ",                       True),
    ("Preset registers",   "registers done",                     True),
    ("L/R CRAM loaded",    "right CRAM done",                    True),
    ("I2C stats",          "[I2C2] stats:",                      True),
    ("Readback verify",    "[VERIFY] result: PASS",              True),
    ("Amp PLAY state",     "SYSCTRL=0300 OK",                    True),
]


def parse_args():
    p = argparse.ArgumentParser(
        description="Flash AT32L021, reset it, then capture and check the debug UART log.")
    p.add_argument("--image", default=DEFAULT_IMAGE,
                   help="firmware image (default: build/firmware.elf)")
    p.add_argument("--port", default=None,
                   help="debug COM port, e.g. COM6 (default: auto-detect if only one port)")
    p.add_argument("--baud", type=int, default=115200, help="debug UART baud (default: 115200)")
    p.add_argument("--duration", type=float, default=4.0,
                   help="seconds to capture after reset (default: 4)")
    p.add_argument("--interface", choices=("stlink", "daplink"), default="stlink",
                   help="SWD adapter (default: stlink)")
    p.add_argument("--speed", type=int, default=400, help="SWD clock in kHz (default: 400)")
    p.add_argument("--no-flash", action="store_true",
                   help="skip programming, only reset via debugger and capture")
    p.add_argument("--capture-only", action="store_true",
                   help="do not use a debugger at all; press RESET manually")
    p.add_argument("--build", action="store_true",
                   help="run 'bash build.sh x8' before flashing")
    p.add_argument("--log-file", default=os.path.join(REPO, "build", "debug_last.log"),
                   help="where to save the captured console log")
    return p.parse_args()


def resolve(path):
    return path if os.path.isabs(path) else os.path.join(REPO, path)


def find_openocd():
    oc = os.environ.get("OPENOCD")
    if oc and os.path.isfile(oc):
        return oc
    if os.path.isfile(BUNDLED_OC):
        return BUNDLED_OC
    oc = shutil.which("openocd")
    if oc:
        return oc
    raise RuntimeError("OpenOCD not found. Set OPENOCD=<path> or use the bundled "
                       "tools/artery-openocd/bin-windows_amd64/openocd.exe")


def pick_port(want):
    try:
        import serial
        from serial.tools import list_ports
    except ImportError:
        raise RuntimeError("pyserial is required: pip install pyserial")

    ports = list(list_ports.comports())
    if want:
        return want
    if not ports:
        raise RuntimeError("no serial port found - connect the PA9/PA10 USB-TTL adapter")
    if len(ports) == 1:
        return ports[0].device
    listing = ", ".join("%s (%s)" % (p.device, p.description) for p in ports)
    raise RuntimeError("multiple serial ports found: %s - choose one with --port" % listing)


def build_openocd_cmd(args, oc, image):
    """One cfg does it all: target + optional program + vector-table start."""
    iface = "stlink.cfg" if args.interface == "stlink" else "cmsis-dap.cfg"
    transport = "hla_swd" if args.interface == "stlink" else "swd"
    if not os.path.isdir(SCRIPTS):
        raise RuntimeError("OpenOCD scripts directory not found: %s" % SCRIPTS)
    if not os.path.isfile(UNIFIED_CFG):
        raise RuntimeError("Unified OpenOCD config not found: %s" % UNIFIED_CFG)

    cmd = [
        oc,
        "-s", SCRIPTS,
        "-f", os.path.join(SCRIPTS, "interface", iface),
        "-c", "transport select %s" % transport,
        "-c", "adapter speed %d" % args.speed,
    ]
    if not args.no_flash:
        # The cfg programs+verifies when image_path is set, then starts the app
        # from the flash vector table (a plain `reset run` lands in the ROM
        # bootloader and leaves the debug console silent).
        cmd += ["-c", "set image_path %s" % image.replace("\\", "/")]
    cmd += ["-f", UNIFIED_CFG]  # cfg ends with shutdown
    return cmd


def capture_worker(ser, buf, stop):
    while not stop.is_set():
        try:
            data = ser.read_all()
        except Exception:
            break
        if data:
            buf.extend(data)
        time.sleep(0.01)


def main():
    args = parse_args()
    image = resolve(args.image)
    log_file = resolve(args.log_file)

    print("=" * 72)
    print(" AT32L021 one-shot debug")
    print("=" * 72)
    print(" mode      : %s" % ("capture only" if args.capture_only else
                                ("reset only" if args.no_flash else "flash + reset + capture")))
    print(" image     : %s" % image)
    print(" adapter   : %s @ %d kHz" % (args.interface, args.speed))

    rc = 0
    try:
        if args.build:
            print("\n[1/4] Building firmware (bash build.sh x8) ...")
            subprocess.check_call(["bash", "build.sh", "x8"], cwd=REPO)

        oc = None
        cmd = None
        if not args.capture_only:
            oc = find_openocd()
            if not args.no_flash and not os.path.isfile(image):
                raise RuntimeError("firmware not found: %s (run build.sh first)" % image)
            cmd = build_openocd_cmd(args, oc, image)
            print(" OpenOCD   : %s" % oc)

        port = pick_port(args.port)
        print(" debug COM : %s @ %d 8-N-1" % (port, args.baud))

        import serial
        try:
            ser = serial.Serial(port, args.baud, timeout=0.1)
        except PermissionError:
            raise RuntimeError(
                "cannot open %s - it is already in use (close串口助手/其他监视器 first)." % port)
        ser.reset_input_buffer()
        # 部分 CH340 板把 DTR/RTS 接到 NRST：端口打开时默认两线有效会把 CPU
        # 按在复位态，ST-Link 随即报 "init mode failed"。先释放再烧录。
        try:
            ser.dtr = False
            ser.rts = False
        except Exception:
            pass

        buf = bytearray()
        stop = threading.Event()
        thread = threading.Thread(target=capture_worker, args=(ser, buf, stop), daemon=True)
        thread.start()

        if cmd:
            step = "[2/4] Flashing" if not args.no_flash else "[2/4] Resetting"
            print("\n%s via %s ..." % (step, args.interface))
            proc = subprocess.run(cmd, cwd=REPO, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, errors="replace")
            if proc.stdout:
                print(proc.stdout.rstrip())
            rc = proc.returncode
            if rc != 0:
                print("OpenOCD exited with error code %d." % rc)
                print("Check SWDIO/PA13, SWCLK/PA14, GND, BOOT0=0 and target power.")
        else:
            print("\n[2/4] No debugger selected - press the RESET button on the board now.")

        print("\n[3/4] Capturing %s for %.1f s ..." % (port, args.duration))
        time.sleep(max(0.1, args.duration))

        stop.set()
        thread.join(1.0)
        ser.close()

        text = buf.decode("utf-8", errors="replace").replace("\r", "")
        print("\n===== USART1 debug console =====")
        print(text.rstrip() if text.strip() else "(no output captured)")
        print("================================")

        print("\n[4/4] Startup checks")
        # Surface the firmware build stamp so a stale image is immediately obvious.
        for line in text.splitlines():
            if "build: " in line:
                print("  >>> %s" % line.strip())
                break
        image_path = args.image if os.path.isfile(args.image) else DEFAULT_IMAGE
        if os.path.isfile(image_path):
            mtime = datetime.fromtimestamp(os.path.getmtime(image_path))
            print("  (firmware file mtime: %s - compare with build stamp above)"
                  % mtime.strftime("%Y-%m-%d %H:%M:%S"))
        failed = []
        for name, pattern, required in CHECKS:
            ok = pattern in text
            tag = "PASS" if ok else ("FAIL" if required else "WARN")
            print("  [%s] %-22s %s" % (tag, name, pattern))
            if required and not ok:
                failed.append(name)

        devid_bad = "DEVID=0x0000" in text or "DEVID=0xFFFF" in text
        if devid_bad:
            print("  [WARN] FS2105SE DEVID looks invalid - check PA0/PA1 wiring,")
            print("         4.7k pull-ups, PA5 PDN and the 10 ms power-up delay.")

        summary = []
        if rc != 0:
            summary.append("OpenOCD/flash error (code %d)" % rc)
        summary += failed
        if summary:
            print("\nResult: FAIL - %s" % "; ".join(summary))
            if not text.strip():
                print("No console output: verify PA9->USB-TTL RX, PA10->USB-TTL TX, GND, 115200.")
            ret = 1
        else:
            print("\nResult: PASS - firmware booted; I2C2 init + FS2105SE detected correctly.")
            ret = 0

        os.makedirs(os.path.dirname(log_file) or ".", exist_ok=True)
        with open(log_file, "w", encoding="utf-8") as f:
            f.write("# captured %s\n" % datetime.now().strftime("%Y-%m-%d %H:%M:%S"))
            f.write("# port=%s baud=%d mode=%s\n\n" % (
                port, args.baud, "capture-only" if args.capture_only else
                ("reset-only" if args.no_flash else "flash")))
            f.write(text)
            f.write("\n\n----- checks -----\n")
            for name, pattern, required in CHECKS:
                f.write("%-4s %s (%s)\n" % (
                    "PASS" if pattern in text else ("FAIL" if required else "WARN"),
                    name, pattern))
            f.write("\nResult: %s\n" % ("PASS" if ret == 0 else "FAIL"))
        print("\nLog saved to: %s" % log_file)
        return ret

    except Exception as exc:
        print("\nError: %s" % exc)
        return 2
    except KeyboardInterrupt:
        print("\nInterrupted.")
        return 130


if __name__ == "__main__":
    sys.exit(main())
