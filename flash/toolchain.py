#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""跨平台公共设施：定位 OpenOCD、统一路径、检查依赖。

存在的理由：早期每个脚本都各自写死

    <repo>/tools/artery-openocd/bin-windows_amd64/openocd.exe

这行在 Windows 上能跑，到了 Linux/macOS（或者 Windows 上没解压内置包）就变成
`FileNotFoundError`，而不是退回去用 PATH 里的 openocd。集中到一处以后，两边
的查找顺序完全一致：

    1. 环境变量 OPENOCD（可以是路径，也可以是命令名）
    2. 仓库内置的 tools/artery-openocd/bin-<platform>/openocd[.exe]
    3. PATH 里的 openocd
    4. 常见安装位置（Windows 的 AT32 IDE，Linux/macOS 的 /opt、/usr/local）

所有脚本都通过本模块拿路径，不再自己拼。
"""

import os
import shutil
import sys

# flash/ 的上一级就是仓库根目录。
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(REPO, "tools")
BUNDLE = os.path.join(TOOLS, "artery-openocd")
SCRIPTS = os.path.join(BUNDLE, "scripts")
UNIFIED_CFG = os.path.join(REPO, "flash", "at32l021.cfg")   # 唯一的 OpenOCD cfg
DEFAULT_IMAGE = os.path.join(REPO, "build", "firmware.elf")

IS_WINDOWS = os.name == "nt"
EXE = ".exe" if IS_WINDOWS else ""

# 内置包可能以任一平台目录名解压出来；按当前平台排前面，找到哪个用哪个。
_BUNDLED = (
    os.path.join(BUNDLE, "bin-windows_amd64", "openocd.exe"),
    os.path.join(BUNDLE, "bin-windows_x86", "openocd.exe"),
    os.path.join(BUNDLE, "bin-linux_x86_64", "openocd"),
    os.path.join(BUNDLE, "bin-linux_aarch64", "openocd"),
    os.path.join(BUNDLE, "bin-macos_x86_64", "openocd"),
    os.path.join(BUNDLE, "bin-macos_arm64", "openocd"),
    os.path.join(BUNDLE, "bin", "openocd" + EXE),
)

_SYSTEM = (
    "/opt/openocd/bin/openocd",
    "/usr/local/bin/openocd",
    "/usr/bin/openocd",
    "/opt/homebrew/bin/openocd",
    "/c/AT32IDE/OpenOCD/bin/openocd.exe",
    "/d/AT32IDE/OpenOCD/bin/openocd.exe",
    "C:/AT32IDE/OpenOCD/bin/openocd.exe",
    "C:/Program Files/AT32IDE/OpenOCD/bin/openocd.exe",
    "C:/Program Files (x86)/AT32IDE/OpenOCD/bin/openocd.exe",
)


def _is_exec(path):
    """存在 + 可执行。Windows 不看执行位（没有这个概念）。"""
    if not path or not os.path.isfile(path):
        return False
    return True if IS_WINDOWS else os.access(path, os.X_OK)


_HINT = """\
OpenOCD 未找到。按顺序尝试过：
  1) 环境变量 OPENOCD
  2) 仓库内置 %s
  3) PATH 里的 openocd
  4) 常见安装位置（AT32 IDE / /opt / /usr/local）

处理方式（任选其一）：
  * 解压内置包：mingw64/bin 与 share/openocd 放到 tools/artery-openocd/ 下
    （目录结构见 flash/README.md）
  * 装一个 Artery 版 OpenOCD 并加入 PATH
  * 显式指定：OPENOCD=/path/to/openocd（Windows 上为 openocd.exe）
    或 Windows: set OPENOCD=C:\\AT32IDE\\OpenOCD\\bin\\openocd.exe
       Linux  : export OPENOCD=/opt/openocd/bin/openocd

注意：主线 OpenOCD 不支持 AT32L021 的 flash 算法，必须用 Artery 分支。""" % BUNDLE


def find_openocd(required=True):
    """返回可执行的 OpenOCD 路径；required=False 时找不到就返回 None。"""
    env = os.environ.get("OPENOCD")
    if env:
        if _is_exec(env):
            return env
        found = shutil.which(env)          # 也可以只给命令名
        if found:
            return found
        if required:
            raise RuntimeError("OPENOCD='%s' 不可用（既不是可执行文件，也不在 PATH 里）\n\n%s"
                               % (env, _HINT))
        return None

    for cand in _BUNDLED:
        if _is_exec(cand):
            return cand

    found = shutil.which("openocd")
    if found:
        return found

    for cand in _SYSTEM:
        if _is_exec(cand):
            return cand

    if required:
        raise RuntimeError(_HINT)
    return None


def scripts_available():
    """内置 scripts 目录是否可用（决定要不要给 -s）。"""
    return os.path.isdir(SCRIPTS)


def check_scripts():
    if not scripts_available():
        raise RuntimeError(
            "OpenOCD scripts 目录不存在：%s\n"
            "内置包需要包含 share/openocd/scripts，见 flash/README.md；"
            "若用系统 OpenOCD，请让 OPENOCD 指向其 bin 目录下的可执行文件。" % SCRIPTS)


def require_unified_cfg():
    if not os.path.isfile(UNIFIED_CFG):
        raise RuntimeError("OpenOCD 配置不存在：%s" % UNIFIED_CFG)
    return UNIFIED_CFG


def image_arg(path):
    """OpenOCD 的 Tcl 解析器把反斜杠当转义符，Windows 路径必须换成 /。"""
    return os.path.abspath(path).replace("\\", "/")


def require_pyserial():
    """统一的依赖缺失提示：直接抛 SystemExit，避免一串 traceback。"""
    try:
        import serial  # noqa: F401
        from serial.tools import list_ports  # noqa: F401
        return
    except ImportError:
        raise SystemExit(
            "需要 pyserial：\n"
            "  Windows: python -m pip install pyserial\n"
            "  Linux  : python3 -m pip install pyserial   （或 apt install python3-serial）")


def python_cmd():
    """当前解释器路径，供 bat/sh 包装脚本转发时使用。"""
    return sys.executable or ("python" if IS_WINDOWS else "python3")
