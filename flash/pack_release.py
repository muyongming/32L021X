#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
AT32L021 firmware release packager
==================================
Builds the firmware, then assembles a self-contained zip a colleague can use to
upgrade the board by double-clicking Flash.bat -- no Python, no serial port and
no AT32 IDE needed on the receiving machine.

Package layout (single project):
    AT32L021_FW_20261213_1445/
        Flash.bat                 one-click flash, auto ST-Link / CMSIS-DAP
        README.txt                wiring + steps + troubleshooting (Chinese)
        MANIFEST.txt              version, git commit, sizes, sha256
        at32l021.cfg              the only OpenOCD target config
        msg/*.txt                 Chinese prompts printed by Flash.bat
        firmware/
            firmware.bin  firmware.hex  firmware.elf  firmware.sha256
        tools/
            openocd.exe           bundled Artery OpenOCD (standalone exe)
            scripts/              only the 4 files the config needs

`--both` packs the bare-metal and the RT-Thread build side by side; Flash.bat
then asks which one to flash.

Note on encoding: Flash.bat is deliberately pure ASCII. cmd.exe mis-parses
batch lines that contain non-ASCII text once `chcp 65001` is active (the
`echo` at the start of the following line gets swallowed), so the Chinese
prompts live in msg/*.txt and are printed with `type`.

Examples:
    python flash/pack_release.py                    # build + pack + zip
    python flash/pack_release.py --no-build         # pack existing build/
    python flash/pack_release.py --both             # both firmwares in one zip
    python flash/pack_release.py --name fw_v1.2     # custom package name
    python flash/pack_release.py --no-elf --keep    # smaller, keep the folder
    python flash/pack_release.py --no-tools         # no bundled OpenOCD (CI)
"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import zipfile
from datetime import datetime

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)                       # project root
BASE = os.path.dirname(REPO)                       # parent of both projects

if HERE not in sys.path:
    sys.path.insert(0, HERE)
import toolchain  # noqa: E402  (shared OpenOCD resolver)

TOOLS = toolchain.BUNDLE
# The package ships the Windows OpenOCD because Flash.bat runs on the target
# machine, which is a Windows box in this workflow, so bin-windows_amd64 wins
# when present.  Otherwise fall back to the shared resolver (a custom OPENOCD /
# a differently named bundle); no download happens at import time, so `--help`
# and CI stay offline.  copy_tools() fetches the bundle on demand instead.
OC_WIN = os.path.join(TOOLS, "bin-windows_amd64", "openocd.exe")
OC_EXE = OC_WIN if os.path.isfile(OC_WIN) else (toolchain.find_openocd(required=False) or OC_WIN)
OC_SCRIPTS = toolchain.SCRIPTS
UNIFIED_CFG = toolchain.UNIFIED_CFG
DIST = os.path.join(REPO, "dist")

# Exactly what at32l021.cfg needs; the other 2.4 MB of scripts are not needed
# (the target is created by hand in the cfg, not taken from target/*.cfg).
SCRIPT_FILES = (
    "interface/stlink.cfg",
    "interface/cmsis-dap.cfg",
    "target/swj-dp.tcl",
    "mem_helper.tcl",
)

# name used inside the package -> project directory
PROJECT_DIRS = (
    ("baremetal", "at32l021-baremetal"),
    ("rtthread", "at32l021-baremetal-new"),
)

# printf("%s %s", __DATE__, __TIME__) keeps the two literals apart in .rodata,
# so look for them separately and stitch the stamp back together.
BUILD_DATE = re.compile(rb"(?:Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)"
                        rb" [ 0-9][0-9] 20[0-9]{2}")
BUILD_TIME = re.compile(rb"\b[0-9]{2}:[0-9]{2}:[0-9]{2}\b")


def build_stamp(data):
    d = BUILD_DATE.search(data)
    t = BUILD_TIME.search(data)
    if not d or not t:
        return None
    return "%s %s" % (d.group(0).decode("ascii"), t.group(0).decode("ascii"))


FLASH_BAT = r"""@echo off
chcp 65001 >nul
setlocal EnableExtensions DisableDelayedExpansion
rem ---- colour ---------------------------------------------------------------
rem Green = flashed and verified, red = failed.  Escape sequences only go out
rem when the console renders them (Windows Terminal, ConEmu, ANSICON, mintty)
rem or when forced with --color / FLASH_COLOR=always; plain cmd.exe would print
rem them as ^<ESC^>[92m garbage.  --no-color / NO_COLOR also switch them off.
set "COLOR_MODE=%FLASH_COLOR%"
if not defined COLOR_MODE set "COLOR_MODE=auto"
for %%A in (%*) do (
    if /i "%%~A"=="--color" set "COLOR_MODE=always"
    if /i "%%~A"=="--no-color" set "COLOR_MODE=never"
)
set "C_ON=0"
if /i "%COLOR_MODE%"=="always" set "C_ON=1"
if /i "%COLOR_MODE%"=="never" set "C_ON=0"
if /i not "%COLOR_MODE%"=="auto" goto colors_ready
if defined NO_COLOR goto colors_ready
if /i "%TERM%"=="dumb" goto colors_ready
if defined WT_SESSION set "C_ON=1"
if defined ANSICON set "C_ON=1"
if /i "%ConEmuANSI%"=="ON" set "C_ON=1"
if defined TERM_PROGRAM set "C_ON=1"
if /i "%TERM:~0,5%"=="xterm" set "C_ON=1"
:colors_ready
set "C_ERR="
set "C_OK="
set "C_INFO="
set "C_OFF="
if "%C_ON%"=="0" goto colors_done
for /f %%a in ('echo prompt $E ^| cmd') do set "ESC=%%a"
set "C_ERR=%ESC%[91m"
set "C_OK=%ESC%[92m"
set "C_INFO=%ESC%[96m"
set "C_OFF=%ESC%[0m"
:colors_done
set "HERE=%~dp0"
set "MSG=%HERE%msg\"
set "OC=%HERE%tools\openocd.exe"
set "SCRIPTS=%HERE%tools\scripts"
set "CFG=%HERE%at32l021.cfg"
set "LOG=%HERE%flash_log.txt"
set "SPEED=400"
set "IMG="
set "ONLY="
set "ERASE="
set "NOPAUSE="
set "MISS="

:parse
if "%~1"=="" goto pick
if /i "%~1"=="--help" goto usage
if /i "%~1"=="/?" goto usage
if /i "%~1"=="--erase" set "ERASE=1"
if /i "%~1"=="--stlink" set "ONLY=stlink"
if /i "%~1"=="--daplink" set "ONLY=daplink"
if /i "%~1"=="--no-pause" set "NOPAUSE=1"
if /i "%~1"=="--image" goto take_image
if exist "%~1" set "IMG=%~f1"
shift
goto parse

:take_image
shift
if not "%~1"=="" set "IMG=%~f1"
shift
goto parse

:pick
for %%I in ("%HERE%.") do set "PKG=%%~nxI"
if defined IMG goto have_image
if exist "%HERE%firmware\firmware.bin" set "IMG=%HERE%firmware\firmware.bin"
if defined IMG goto have_image
if exist "%HERE%baremetal\firmware.bin" goto menu
if exist "%HERE%rtthread\firmware.bin" set "IMG=%HERE%rtthread\firmware.bin"
if defined IMG goto have_image
goto broken_pack

:menu
echo.
echo ==============================================================
echo   AT32L021 firmware upgrade - choose one build
echo ==============================================================
type "%MSG%menu.txt"
set "SEL="
set /p "SEL=  > "
if not defined SEL set "SEL=1"
if "%SEL%"=="2" set "IMG=%HERE%rtthread\firmware.bin"
if not "%SEL%"=="2" set "IMG=%HERE%baremetal\firmware.bin"
goto have_image

:have_image
if exist "%IMG%" goto env_ok
set "MISS=IMAGE"
goto broken_pack

:env_ok
if not exist "%OC%" set "MISS=tools\openocd.exe"
if not exist "%CFG%" set "MISS=at32l021.cfg"
if defined MISS goto broken_pack

set "IMG_TCL=%IMG:\=/%"
for %%A in ("%IMG%") do set "IMGSZ=%%~zA"
echo.
set /p "=%C_INFO%" <nul
type "%MSG%banner.txt"
set /p "=%C_OFF%" <nul
echo   package : %PKG%
echo   image   : %IMG%
echo   size    : %IMGSZ% bytes
if defined ERASE echo   mode    : erase only
echo   probe   : ST-Link / CMSIS-DAP (auto)
echo.

if /i "%ONLY%"=="stlink" goto only_stlink
if /i "%ONLY%"=="daplink" goto only_daplink
call :flash stlink
if not errorlevel 1 goto ok
echo.
type "%MSG%retry.txt"
echo.
call :flash daplink
if not errorlevel 1 goto ok
goto failed

:only_stlink
call :flash stlink
if not errorlevel 1 goto ok
goto failed

:only_daplink
call :flash daplink
if not errorlevel 1 goto ok
goto failed

:flash
set "IF_CFG=interface\stlink.cfg"
set "TR=hla_swd"
if /i "%~1"=="daplink" set "IF_CFG=interface\cmsis-dap.cfg"
if /i "%~1"=="daplink" set "TR=swd"
echo %C_INFO%[%DATE% %TIME%]%C_OFF% probe=%~1
>"%LOG%" echo # %TIME% adapter=%~1 image=%IMG%
if defined ERASE goto do_erase
"%OC%" -s "%SCRIPTS%" -f "%SCRIPTS%\%IF_CFG%" -c "transport select %TR%" -c "adapter speed %SPEED%" -c "set image_path {%IMG_TCL%}" -f "%CFG%" >>"%LOG%" 2>&1
set "RC=%ERRORLEVEL%"
goto flash_check

:do_erase
"%OC%" -s "%SCRIPTS%" -f "%SCRIPTS%\%IF_CFG%" -c "transport select %TR%" -c "adapter speed %SPEED%" -c "set erase_only 1" -f "%CFG%" >>"%LOG%" 2>&1
set "RC=%ERRORLEVEL%"

:flash_check
if defined ERASE goto check_erase
findstr /c:"Application resumed" "%LOG%" >nul
if errorlevel 1 if "%RC%"=="0" set "RC=3"
exit /b %RC%

:check_erase
findstr /c:"erase done" "%LOG%" >nul
if errorlevel 1 if "%RC%"=="0" set "RC=3"
exit /b %RC%

:ok
echo.
set /p "=%C_OK%" <nul
if defined ERASE type "%MSG%erase_ok.txt"
if not defined ERASE type "%MSG%ok.txt"
set /p "=%C_OFF%" <nul
echo.
echo   log: %LOG%
if not defined NOPAUSE pause
exit /b 0

:failed
echo.
set /p "=%C_ERR%" <nul
type "%MSG%fail_head.txt"
set /p "=%C_OFF%" <nul
echo   error code: %RC%
findstr /i /c:"no device found" /c:"open failed" /c:"unable to find" "%LOG%" >nul
if not errorlevel 1 type "%MSG%fail_probe.txt"
findstr /i /c:"invalid vector table" "%LOG%" >nul
if not errorlevel 1 type "%MSG%fail_vector.txt"
type "%MSG%fail_tail.txt"
echo.
echo   ---- log tail ----
powershell -NoProfile -Command "Get-Content -LiteralPath '%LOG%' -Tail 12" 2>nul
echo.
if not defined NOPAUSE pause
exit /b 1

:broken_pack
echo.
set /p "=%C_ERR%" <nul
type "%MSG%broken.txt"
set /p "=%C_OFF%" <nul
echo   missing: %MISS%
if not defined NOPAUSE pause
exit /b 2

:usage
type "%MSG%usage.txt"
if not defined NOPAUSE pause
exit /b 0
"""

MSG_FILES = {
    "banner.txt": """==============================================================
  AT32L021 固件升级
==============================================================
""",
    "menu.txt": """  本升级包含两套固件，请选择要烧录的一版：
    [1] 裸机固件      baremetal
    [2] RT-Thread     rtthread
""",
    "ok.txt": """烧录完成：已写入并通过校验。
请按一下板子上的复位键，或重新上电，新固件开始运行。
""",
    "erase_ok.txt": """擦除完成。
""",
    "retry.txt": """[提示] ST-Link 没有连上，改用 CMSIS-DAP 再试一次 ...
""",
    "fail_head.txt": """--------------------------------------------------------------
烧录失败。请检查下面几项：
""",
    "fail_probe.txt": """  · 没有检测到调试探针：确认 USB 线、驱动（设备管理器）
""",
    "fail_vector.txt": """  · 芯片内没有有效固件：先执行 Flash.bat --erase 再烧录
""",
    "fail_tail.txt": """  1. SWDIO 接 PA13，SWCLK 接 PA14，GND 必须与探针共地
  2. 目标板单独供电，BOOT0 保持低电平
  3. 换 USB 口或换一根数据线（有的线只供电）
  4. 完整日志：同目录 flash_log.txt
--------------------------------------------------------------
""",
    "broken.txt": """压缩包内容不完整，请重新解压（不要在压缩包里直接运行）。
""",
    "usage.txt": """用法：Flash.bat [选项] [固件文件]

  无参数            自动识别 ST-Link / DAP-Link，烧录自带固件
  --stlink          只尝试 ST-Link
  --daplink         只尝试 CMSIS-DAP
  --erase           只擦除芯片，不写固件
  --image FILE      烧录指定的 .bin / .hex / .elf
  --no-pause        结束后不等待按键（脚本调用）

也可以把固件文件直接拖到 Flash.bat 上。
""",
}

README_TXT = """AT32L021 固件升级包
====================

版本：%(name)s
生成：%(created)s
固件：%(firmware_list)s

------------------------------------------------------------
一、准备
------------------------------------------------------------
  · Windows 电脑
  · ST-Link（ST-Link/V2、V2-1、V3 都行）或 DAP-Link / CMSIS-DAP
  · 目标板单独供电（3.3 V）

  %(tools_note)s

------------------------------------------------------------
二、接线
------------------------------------------------------------
  探针           目标板
  SWDIO    ->    PA13
  SWCLK    ->    PA14
  GND      ->    GND（必须共地）
  3V3      ->    可不接（目标板自己供电时不要接）

------------------------------------------------------------
三、烧录
------------------------------------------------------------
  1. 把整个压缩包解压到本地硬盘，建议解压到不含中文的路径，
     例如 D:\\AT32L021_FW（不要在压缩包里直接双击运行）
  2. 双击 Flash.bat
  3. 看到“烧录完成：已写入并通过校验”即可
  4. 按一下复位键或重新上电，新固件开始运行

  OpenOCD 写完会逐字节回读比对，校验不过会直接报错，不会出现
  “看起来成功但固件是坏的”情况。

------------------------------------------------------------
四、常用参数（命令行里用）
------------------------------------------------------------
  Flash.bat                 自动选择探针，烧录自带固件
  Flash.bat --stlink        只用 ST-Link
  Flash.bat --daplink       只用 DAP-Link
  Flash.bat --erase         只擦除
  Flash.bat --image X.bin   烧录指定文件（.bin/.hex/.elf）
  把固件文件拖到 Flash.bat 上，等同于 --image

------------------------------------------------------------
五、烧录失败怎么办
------------------------------------------------------------
  未检测到探针
    · 设备管理器里确认 ST-Link / CMSIS-DAP 已识别
    · 换 USB 口、换数据线（有些线只供电）
    · DAP-Link 若是 HID 模式，插上即可；WinUSB 模式需驱动

  Error: init mode failed / 连不上目标
    · 检查 SWDIO/SWCLK 是否接反、是否共地
    · 目标板是否上电，BOOT0 是否被拉高
    · SWD 线尽量短（<15 cm）

  Program/verify 报错
    · 芯片可能开了读保护，先 Flash.bat --erase 再烧
    · 供电不稳会导致校验失败

  详细日志：同目录 flash_log.txt

------------------------------------------------------------
六、说明
------------------------------------------------------------
  · 烧录会写入本包固件，板内原有设置不保留
  · 上电后功放默认为 STD 音效，音量 0 dB
  · 需要改音效/音量用上位机协议即可，不必重新烧录
"""


def parse_args():
    p = argparse.ArgumentParser(
        description="Build + package the firmware into a one-click flashing zip.")
    p.add_argument("--no-build", action="store_true", help="do not run make/build.sh")
    p.add_argument("--both", action="store_true",
                   help="pack bare-metal and RT-Thread builds in one zip")
    p.add_argument("--name", default=None, help="package name (default AT32L021_FW_<time>)")
    p.add_argument("--out", default=DIST, help="output directory (default <project>/dist)")
    p.add_argument("--no-zip", action="store_true", help="keep the folder, skip the zip")
    p.add_argument("--keep", action="store_true", help="keep the unpacked folder")
    p.add_argument("--no-elf", action="store_true", help="leave firmware.elf out")
    p.add_argument("--no-tools", action="store_true",
                   help="leave the bundled Windows OpenOCD out of the package "
                        "(CI runners have no tools/artery-openocd and may not download)")
    p.add_argument("--no-build-check", action="store_true",
                   help="allow packaging when no build stamp is found")
    return p.parse_args()


def run(cmd, cwd, quiet=False):
    if not quiet:
        print("    $ %s" % " ".join(cmd))
    proc = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True, errors="replace")
    return proc.returncode, proc.stdout or ""


def build_project(root):
    """make first (keeps the -MMD incremental state), bash build.sh as fallback."""
    make = shutil.which("make")
    if make:
        rc, out = run([make], root)
        if rc == 0:
            return True, out
        print("    make failed, trying build.sh ...")
    bash = shutil.which("bash")
    if bash:
        rc, out = run([bash, "build.sh", "x8"], root)
        return rc == 0, out
    return False, "neither make nor bash found - build first, then use --no-build"


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def git_info(root):
    def q(*args):
        try:
            return subprocess.check_output(["git"] + list(args), cwd=root,
                                           stderr=subprocess.DEVNULL,
                                           text=True).strip()
        except Exception:
            return ""
    commit = q("rev-parse", "--short", "HEAD")
    branch = q("rev-parse", "--abbrev-ref", "HEAD")
    dirty = bool(q("status", "--porcelain"))
    return commit, branch, dirty


def oc_version():
    try:
        out = subprocess.check_output([OC_EXE, "--version"], stderr=subprocess.STDOUT,
                                      text=True, errors="replace")
        return out.splitlines()[0].replace("Open On-Chip Debugger ", "").strip()
    except Exception:
        return "unknown"


def newest_source(root):
    """mtime of the newest source/Makefile, to warn about a stale build/."""
    newest = 0.0
    for dirpath, dirnames, filenames in os.walk(os.path.join(root, "src")):
        for fn in filenames:
            if fn.endswith((".c", ".h")):
                newest = max(newest, os.path.getmtime(os.path.join(dirpath, fn)))
    for extra in ("Makefile", "build.sh"):
        path = os.path.join(root, extra)
        if os.path.isfile(path):
            newest = max(newest, os.path.getmtime(path))
    return newest


def copy_tools(pkg):
    global OC_EXE
    if not os.path.isfile(OC_EXE):
        # 还没下载过内置包：这一次按需拉下来（离线/CI 可用 OPENOCD_NO_DOWNLOAD=1 关掉）
        OC_EXE = toolchain.ensure_openocd(required=False) or OC_EXE
    if not os.path.isfile(OC_EXE):
        raise SystemExit(
            "找不到要打进包里的 OpenOCD：%s\n"
            "发布包里的 Flash.bat 需要 Windows 版 openocd.exe。\n"
            "跑一次 `python flash/get_openocd.py` 自动下载，或设置 "
            "OPENOCD=C:\\path\\to\\openocd.exe 再运行本脚本。" % OC_EXE)
    tools = os.path.join(pkg, "tools")
    os.makedirs(tools, exist_ok=True)
    shutil.copy2(OC_EXE, os.path.join(tools, "openocd.exe"))
    for rel in SCRIPT_FILES:
        src = os.path.join(OC_SCRIPTS, rel)
        dst = os.path.join(tools, "scripts", rel)
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)
    shutil.copy2(UNIFIED_CFG, os.path.join(pkg, "at32l021.cfg"))


# Shipped instead of tools/openocd.exe by --no-tools.  Flash.bat already detects
# the missing exe and stops with a readable message, this is the explanation of
# why it is missing and how to finish the package.
TOOLS_NOTE = """本包未附带 OpenOCD
==================
这是由 CI 生成的产物：编译机上没有 Windows 版 openocd.exe（内置工具链不进
git，CI 也不联网下载）。固件本身是可用的，只差烧录工具。

两种用法：

1. 用仓库里的烧录脚本（推荐）
   flash\\flash.bat stlink      或      flash\\flash_stlink.bat
   flash\\flash.bat daplink

2. 把 openocd.exe 放进本目录后，即可双击 Flash.bat 一键烧录
   · 在开发机上运行 `python flash/get_openocd.py` 会自动下载 Artery 版
   · 或从 AT32 IDE 目录里拷 OpenOCD\\bin\\openocd.exe
   需要同时补齐 tools\\scripts\\（interface/*.cfg 等），只是拷 exe 不够。
   最省事的做法还是在开发机上直接跑 flash/pack_release.py 出完整包。
"""


def write_tools_note(pkg):
    d = os.path.join(pkg, "tools")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "README.txt"), "w", encoding="utf-8", newline="") as f:
        f.write(TOOLS_NOTE.replace("\r\n", "\n").replace("\n", "\r\n"))


def copy_config_only(pkg):
    """--no-tools: keep the target cfg (Flash.bat needs it), skip OpenOCD exe."""
    write_tools_note(pkg)
    shutil.copy2(UNIFIED_CFG, os.path.join(pkg, "at32l021.cfg"))


def write_messages(pkg):
    msg_dir = os.path.join(pkg, "msg")
    os.makedirs(msg_dir, exist_ok=True)
    for name, text in MSG_FILES.items():
        body = text.replace("\r\n", "\n").replace("\n", "\r\n")
        if not body.endswith("\r\n"):
            body += "\r\n"
        with open(os.path.join(msg_dir, name), "w", encoding="utf-8", newline="") as f:
            f.write(body)


def add_firmware(root, dest, want_elf):
    os.makedirs(dest, exist_ok=True)
    src_dir = os.path.join(root, "build")
    bin_src = os.path.join(src_dir, "firmware.bin")
    if not os.path.isfile(bin_src):
        raise RuntimeError("firmware.bin not found in %s - build the project first" % src_dir)
    shutil.copy2(bin_src, os.path.join(dest, "firmware.bin"))
    for ext in ("hex", "elf"):
        if ext == "elf" and not want_elf:
            continue
        src = os.path.join(src_dir, "firmware." + ext)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(dest, "firmware." + ext))
    digest = sha256_of(os.path.join(dest, "firmware.bin"))
    with open(os.path.join(dest, "firmware.sha256"), "w", encoding="ascii", newline="\n") as f:
        f.write("%s  firmware.bin\n" % digest)
    with open(os.path.join(dest, "firmware.bin"), "rb") as f:
        data = f.read()
    stamp = build_stamp(data)
    return {
        "size": len(data),
        "sha256": digest,
        "stamp": stamp or "n/a",
        "stamp_ok": stamp is not None,
    }


def write_manifest(pkg, name, created, entries, ocv, bundled=True):
    lines = [
        "AT32L021 firmware release package",
        "package   : %s" % name,
        "created   : %s" % created,
        "generator : flash/pack_release.py",
        "",
        "openocd   : %s" % ("%s (bundled, standalone exe)" % ocv if bundled else
                            "NOT bundled (--no-tools) - see tools/README.txt"),
        "config    : at32l021.cfg (single unified target cfg)",
        "flashing  : Flash.bat  (auto ST-Link / CMSIS-DAP, verify on)",
        "",
    ]
    for label, info, git in entries:
        lines += [
            "[%s]" % label,
            "  project  : %s" % info["project"],
            "  firmware : %s" % info["path"],
            "  size     : %d B" % info["size"],
            "  build    : %s" % info["stamp"],
            "  sha256   : %s" % info["sha256"],
            "  git      : %s%s%s" % (git[0] or "-",
                                     (" on " + git[1]) if git[1] else "",
                                     " (dirty)" if git[2] else ""),
            "",
        ]
    with open(os.path.join(pkg, "MANIFEST.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write("\n".join(lines))


def write_flash_bat(pkg):
    text = FLASH_BAT.replace("\r\n", "\n").replace("\n", "\r\n")
    with open(os.path.join(pkg, "Flash.bat"), "w", encoding="ascii", newline="") as f:
        f.write(text)


def make_zip(pkg, zip_path):
    base = os.path.dirname(pkg)
    count = 0
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for dirpath, dirnames, filenames in os.walk(pkg):
            dirnames.sort()
            for fn in sorted(filenames):
                full = os.path.join(dirpath, fn)
                z.write(full, os.path.relpath(full, base))
                count += 1
    return count


def main():
    args = parse_args()
    created = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    name = args.name or ("AT32L021_FW_" + datetime.now().strftime("%Y%m%d_%H%M"))

    if args.both:
        projects = []
        for label, dirname in PROJECT_DIRS:
            root = os.path.join(BASE, dirname)
            if not os.path.isdir(root):
                raise RuntimeError("project not found: %s" % root)
            projects.append((label, root))
    else:
        label = "rtthread" if os.path.basename(REPO).endswith("-new") else "baremetal"
        projects = [(label, REPO)]

    print("=" * 72)
    print(" AT32L021 release packager")
    print("=" * 72)
    print(" package : %s" % name)
    print(" source  : %s" % ", ".join("%s (%s)" % (l, r) for l, r in projects))

    for label, root in projects:
        if args.no_build:
            print("\n[build] %s: skipped (--no-build)" % label)
            continue
        print("\n[build] %s ..." % label)
        ok, out = build_project(root)
        for ln in [x for x in out.splitlines() if x.strip()][-4:]:
            print("    %s" % ln)
        if not ok:
            raise RuntimeError("build failed for %s:\n%s" % (label, out[-2000:]))
        if os.path.getmtime(os.path.join(root, "build", "firmware.bin")) < newest_source(root):
            print("    WARNING: firmware.bin looks older than src/ - build may be stale")

    pkg = os.path.join(os.path.abspath(args.out), name)
    if os.path.isdir(pkg):
        shutil.rmtree(pkg)
    os.makedirs(pkg)
    print("\n[pack] assembling %s ..." % pkg)

    if args.no_tools:
        print("\n[tools] skipped (--no-tools): no openocd.exe in the package")
        copy_config_only(pkg)
    else:
        copy_tools(pkg)
    write_messages(pkg)
    single = len(projects) == 1
    entries = []

    for label, root in projects:
        dest = os.path.join(pkg, "firmware") if single else os.path.join(pkg, label)
        info = add_firmware(root, dest, want_elf=not args.no_elf)
        info["project"] = os.path.basename(root)
        info["path"] = os.path.relpath(os.path.join(dest, "firmware.bin"), pkg)
        if not info["stamp_ok"] and not args.no_build_check:
            print("    WARNING: no build stamp found in %s" % info["path"])
        commit, branch, dirty = git_info(root)
        entries.append((label, info, (commit, branch, dirty)))
        print("    %-9s %-28s %7d B  %s" % (label, info["path"], info["size"], info["stamp"]))

    write_flash_bat(pkg)
    tools_note = ("  · 本包未附带 OpenOCD（CI 产物）：见 tools\\README.txt，\n"
                  "    用仓库里的 flash\\flash.bat 烧录，或把 openocd.exe 补进 tools\\"
                  if args.no_tools else
                  "  · 本包自带 OpenOCD，接收方不需要安装 Python、串口助手或 AT32 IDE。")
    with open(os.path.join(pkg, "README.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(README_TXT % {"name": name, "created": created,
                              "firmware_list": ", ".join(e[1]["path"] for e in entries),
                              "tools_note": tools_note})
    write_manifest(pkg, name, created, entries, oc_version(),
                   bundled=not args.no_tools)

    files = [os.path.join(dp, fn) for dp, _, fns in os.walk(pkg) for fn in fns]
    print("\n[zip] %d files, %.1f MB unpacked"
          % (len(files), sum(os.path.getsize(f) for f in files) / 1e6))
    if args.no_zip:
        print("\nDone (folder only): %s" % pkg)
        return 0

    zip_path = pkg + ".zip"
    if os.path.isfile(zip_path):
        os.remove(zip_path)
    count = make_zip(pkg, zip_path)
    if not args.keep:
        shutil.rmtree(pkg)
    print("\n" + "=" * 72)
    print(" Ready to send: %s" % zip_path)
    print("   %d files, %.2f MB, sha256 %s"
          % (count, os.path.getsize(zip_path) / 1e6, sha256_of(zip_path)[:16]))
    print("   recipient: unzip -> double-click Flash.bat")
    print("=" * 72)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print("\nError: %s" % exc)
        sys.exit(2)
