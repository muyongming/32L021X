#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
上电一键功能验证（USART1 调试口）
==================================
前提：固件已烧好、板子正常上电、串口助手已让出该 COM 口。
按顺序验证六组功能，每组打印 PASS/FAIL：

  1. 归零到 STD（基线）
  2. EQ 切换 std -> treble（走差异补丁）
  3. BYPASS：进入 / 重复同表跳过 / unmute 退出回 STD
  4. 休眠与唤醒：sleep -> state=4，init -> 全量重载回 PLAY
  5. 协议帧：rxcmd 注入 AA 55 20 01 00 21，回包 FF 55 20 01 00 21
  6. 连发 6 条 EQ 命令不等回包，收尾统计 I2C / 协议错误必须为 0

用法：
  python flash/verify_all.py --port COM6
  python flash/verify_all.py --port COM6 -v        # 打印每条命令的原始回包
"""

import argparse
import os
import re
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

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((name, ok, detail))
    print("  [%s] %-30s %s" % ("PASS" if ok else "FAIL", name, detail))
    return ok


def read_for(ser, seconds):
    end = time.time() + seconds
    buf = bytearray()
    while time.time() < end:
        n = ser.in_waiting
        if n:
            buf += ser.read(n)
        else:
            time.sleep(0.003)
    return buf.decode("utf-8", errors="replace")


def grab(text, key):
    """返回第一行包含 key 的内容，没有就返回空串。"""
    for line in text.replace("\r", "").splitlines():
        if key in line:
            return line.strip()
    return ""


def send(ser, line, wait, verbose):
    ser.reset_input_buffer()
    ser.write((line + "\r\n").encode())
    ser.flush()
    out = read_for(ser, wait)
    if verbose:
        for ln in out.replace("\r", "").splitlines():
            if ln.strip():
                print("       | " + ln.strip())
    return out


def stat(ser, verbose):
    return send(ser, "status", 0.6, verbose)


def main():
    ap = argparse.ArgumentParser(description="FS2105SE 上电一键功能验证")
    ap.add_argument("--port", required=True)
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--wait", type=float, default=1.2,
                    help="普通 EQ 命令等待秒数（默认 1.2）")
    ap.add_argument("--long", type=float, default=4.0,
                    help="全量重载/连发等待秒数（默认 4.0）")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    _ensure_serial()

    try:
        ser = serial.Serial(args.port, args.baud, timeout=0.05)
    except Exception as exc:
        print("[verify] 打不开 %s：%s" % (args.port, exc))
        print("         串口助手（SuperCom 等）先断开该端口再试。")
        return 1
    try:
        ser.dtr = False
        ser.rts = False
    except Exception:
        pass

    print("=" * 68)
    print(" FS2105SE 功能验证 @ %s  %s" % (args.port, time.strftime("%H:%M:%S")))
    print("=" * 68)
    read_for(ser, 0.5)

    # ---- 1. 基线：归零到 STD -------------------------------------------
    print("\n[1] 基线 STD")
    send(ser, "amp eq std", args.long, args.verbose)
    out = stat(ser, args.verbose)
    check("EQ = STD", "eq=STD" in out, grab(out, "eq="))
    check("DEVID 0x2019", "devid=2019" in out, grab(out, "devid="))

    # ---- 2. 差异补丁：STD -> TREBLE -------------------------------------
    print("\n[2] 差异补丁 STD -> TREBLE")
    out = send(ser, "amp eq treble", args.wait, args.verbose)
    m = re.search(r"patch (OK|FAIL): (\d+) word\(s\), (\d+) run", out)
    check("补丁写入成功", bool(m) and m.group(1) == "OK",
          m.group(0) if m else grab(out, "patch"))
    check("状态 = TREBLE(8)", "amp state=8" in out, grab(out, "amp state="))

    # ---- 3. BYPASS 进入 / 同表跳过 / 退出 --------------------------------
    print("\n[3] BYPASS")
    out = send(ser, "amp eq bypass", args.wait, args.verbose)
    check("进入 BYPASS(5)", "amp state=5" in out, grab(out, "amp state="))
    out = stat(ser, args.verbose)
    check("eq = BYPASS", "eq=BYPASS" in out, grab(out, "eq="))

    out = send(ser, "amp eq bypass", args.wait, args.verbose)
    check("重复同表跳过", "no reload" in out, grab(out, "reload"))
    check("状态仍为 5", "amp state=5" in out, grab(out, "amp state="))

    out = send(ser, "unmute", args.wait, args.verbose)
    out2 = stat(ser, args.verbose)
    check("unmute 退出回 STD", "eq=STD" in out2, grab(out2, "eq="))

    # ---- 4. 休眠与唤醒 ---------------------------------------------------
    print("\n[4] 休眠 / 唤醒")
    out = send(ser, "amp sleep", args.wait, args.verbose)
    check("进入 SLEEP(4)", "amp state=4" in out, grab(out, "amp state="))
    out = send(ser, "amp init", args.long, args.verbose)
    check("init 重载 CRAM", ("full load OK" in out) or ("registers done" in out),
          grab(out, "full load") or grab(out, "registers"))
    check("唤醒回 PLAY(3)", "amp state=3" in out, grab(out, "amp state="))

    # ---- 5. 协议帧 0x20 BYPASS ------------------------------------------
    print("\n[5] 协议帧 0x20")
    out = send(ser, "rxcmd AA 55 20 01 00 21", args.wait * 2, args.verbose)
    # 命令名表里 0x20 叫 BYPASS（不是 EQ_BYPASS）；rxcmd 注入不经过 RX 镜像，
    # 所以只按 TX 回帧里的命令名 + 长度 + 校验来判定"解析并处理成功"。
    check("帧解析 len=1 sum OK",
          ("[EA038 TX]" in out) and ("BYPASS" in out) and ("len=1" in out),
          grab(out, "[EA038 TX]"))
    check("回包 FF 55 20 01 00 21", "FF 55 20 01 00 21" in out.upper(),
          grab(out, "FF 55"))
    out = stat(ser, args.verbose)
    check("协议后 eq = BYPASS", "eq=BYPASS" in out, grab(out, "eq="))

    # ---- 6. 连发压测 -----------------------------------------------------
    print("\n[6] 连发 6 条不等待")
    burst = ["amp eq std", "amp eq treble", "amp eq voice",
             "amp eq bypass", "amp eq treble", "amp eq std"]
    ser.reset_input_buffer()
    for line in burst:
        ser.write((line + "\r\n").encode())
    ser.flush()
    out = read_for(ser, args.long * 2)
    if args.verbose:
        for ln in out.replace("\r", "").splitlines():
            if ln.strip():
                print("       | " + ln.strip())
    states = re.findall(r"amp state=(\d+)", out)
    check("6 条全部响应", len(states) >= 6, "state 回包 %d 条" % len(states))
    check("无 patch FAIL", "patch FAIL" not in out, "patch FAIL 出现" if "patch FAIL" in out else "")
    out = send(ser, "i2cstat", 0.6, args.verbose)
    err = re.search(r"err=(\d+)", out)
    check("I2C err=0", bool(err) and err.group(1) == "0", grab(out, "stats:"))
    out = send(ser, "proto", 0.6, args.verbose)
    bad = re.search(r"err sum=(\d+) len=(\d+) cmd=(\d+) hdl=(\d+)", out)
    drop = re.search(r"drop ovf=(\d+) ore=(\d+)", out)
    proto_ok = bool(bad) and all(g == "0" for g in bad.groups())
    drop_ok = bool(drop) and all(g == "0" for g in drop.groups())
    check("协议无错误帧", proto_ok, grab(out, "err sum="))
    check("无溢出/丢字节", drop_ok, grab(out, "drop ovf="))

    # ---- 收尾 -----------------------------------------------------------
    send(ser, "amp eq std", args.long, args.verbose)
    print("\n[收尾]")
    print("  " + stat(ser, args.verbose).replace("\r", "").strip().replace("\n", "\n  "))
    ser.close()

    passed = sum(1 for _, ok, _ in RESULTS if ok)
    total = len(RESULTS)
    failed = [n for n, ok, _ in RESULTS if not ok]
    print("\n" + "=" * 68)
    if failed:
        print(" Result: FAIL  %d/%d 通过，未过：%s" % (passed, total, ", ".join(failed)))
        return 1
    print(" Result: PASS  %d/%d 全部通过" % (passed, total))
    print("=" * 68)
    return 0


if __name__ == "__main__":
    sys.exit(main())
