#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
EQ 切换耗时基准（USART1 调试口）
================================
反复在四种音效之间切换，测量"发命令 -> 收到 amp state="的端到端时间，
顺便统计 I2C 写次数和错误数，用来对比"只写差异"前后的差别。

用法：
  python flash/eq_bench.py --port COM6                  # 每对切换各 2 次
  python flash/eq_bench.py --port COM6 --rounds 5
  python flash/eq_bench.py --port COM6 --full           # 先 make，再烧录，再测

判定：先 `amp eq std` 回落到基准，再依次 std->treble->voice->bypass 循环，
每步都打印耗时；表尾给出平均/最快/最慢与 err 计数。
"""
import argparse
import os
import re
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
CFG = toolchain.UNIFIED_CFG
IMAGE = toolchain.DEFAULT_IMAGE

ORDER = ("std", "treble", "voice", "bypass")


def flash(args):
    # 先把串口以 DTR/RTS 释放的状态打开并保持：部分 CH340 板把 DTR/RTS 接到
    # NRST，端口一关就把 CPU 按在复位态，此时 ST-Link 会报
    # "init mode failed (unable to connect to the target)"。
    hold = None
    try:
        hold = serial.Serial(args.port, args.baud, timeout=0.1)
        hold.dtr = False
        hold.rts = False
        time.sleep(0.05)
    except Exception:
        hold = None

    oc = toolchain.ensure_openocd()
    scripts = toolchain.scripts_dir(oc)
    cmd = [oc, "-s", scripts,
           "-f", os.path.join(scripts, "interface", "stlink.cfg"),
           "-c", "transport select hla_swd",
           "-c", "adapter speed %d" % args.speed,
           "-c", "set image_path %s" % toolchain.image_arg(IMAGE),
           "-f", CFG]
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, errors="replace")
    for line in p.stdout.splitlines():
        if any(k in line for k in ("Programming Finished", "Verified", "Error")):
            print("   " + line.strip())
    if hold is not None:
        hold.close()
    return ("Verified OK" in p.stdout) or ("Programming Finished" in p.stdout)


def read_for(ser, seconds, stop=b"amp state="):
    end = time.time() + seconds
    buf = b""
    while time.time() < end:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
            if stop in buf:
                break
        else:
            time.sleep(0.002)
    return buf.decode("utf-8", errors="replace")


def main():
    ap = argparse.ArgumentParser(description="EQ 切换耗时基准")
    ap.add_argument("--port", required=True)
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--rounds", type=int, default=2)
    ap.add_argument("--speed", type=int, default=400)
    ap.add_argument("--full", action="store_true", help="先编译烧录")
    ap.add_argument("--timeout", type=float, default=20.0)
    args = ap.parse_args()
    _ensure_serial()

    if args.full:
        print("[bench] make ...")
        subprocess.run(["make", "-C", REPO], stdout=subprocess.DEVNULL)
        print("[bench] flash ...")
        if not flash(args):
            print("[bench] 烧录失败")
            return 1
        time.sleep(0.5)

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.05)
    except Exception as exc:
        print("[bench] 打不开 %s：%s" % (args.port, exc))
        print("        串口助手（SuperCom 等）先断开该端口再试。")
        return 1

    print("[bench] 串口 %s 已连接，%d 轮" % (args.port, args.rounds))
    read_for(ser, 1.0)

    # 先把芯片落在基准 STD 上，否则第一行的 "cur -> nxt" 标签会与实际不符。
    ser.reset_input_buffer()
    ser.write(b"amp eq std\r\n")
    ser.flush()
    read_for(ser, args.timeout)
    read_for(ser, 0.3)

    results = []
    cur = "std"
    for _ in range(args.rounds):
        for nxt in ORDER:
            if nxt == cur:
                continue
            ser.reset_input_buffer()
            t0 = time.perf_counter()
            ser.write(("amp eq %s\r\n" % nxt).encode())
            ser.flush()
            out = read_for(ser, args.timeout)
            dt = time.perf_counter() - t0
            m = re.search(r"amp state=(\d+)", out)
            patch = re.search(
                r"\[FS\] patch (OK|FAIL): (\d+) word\(s\), (\d+) run\(s\).*?"
                r"(\d+) I2C write", out)
            full = re.search(
                r"\[FS\] full load (OK|FAIL): (\d+) word\(s\)/ch, (\d+) I2C write", out)
            skip = "no reload" in out
            if skip:
                kind = "skip"
            elif patch:
                kind = "patch %sw/%sr %swr" % (patch.group(2), patch.group(3),
                                               patch.group(4))
            elif full:
                kind = "full %swr" % full.group(3)
            else:
                kind = "?"
            ok = m is not None
            bad = ("FAIL" in out) or ("error" in out.lower() and "err=0" not in out)
            results.append((cur, nxt, dt, kind, ok))
            print("  %-6s -> %-6s  %6.0f ms  %-24s %s%s"
                  % (cur, nxt, dt * 1000.0, kind,
                     "" if ok else "!! 无回包", "  !! FAIL" if bad else ""))
            read_for(ser, 0.3)
            cur = nxt

    if results:
        times = [r[2] for r in results if r[4]]
        if times:
            print("\n[bench] 成功 %d/%d，平均 %.0f ms，最快 %.0f ms，最慢 %.0f ms"
                  % (len(times), len(results),
                     sum(times) / len(times) * 1000.0, min(times) * 1000.0,
                     max(times) * 1000.0))

    ser.write(b"status\r\n")
    ser.flush()
    print(read_for(ser, 1.0, stop=b"uart1 rx=").strip())
    read_for(ser, 0.2)
    ser.write(b"i2cstat\r\n")
    ser.flush()
    print(read_for(ser, 1.0).strip())
    ser.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
