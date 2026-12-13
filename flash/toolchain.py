#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""跨平台公共设施：定位（必要时自动下载）OpenOCD、统一路径、检查依赖。

存在的理由：早期每个脚本都各自写死

    <repo>/tools/artery-openocd/bin-windows_amd64/openocd.exe

这行在 Windows 上勉强能跑，到了 Linux/macOS 或者新 clone 下来还没放内置包时
就变成 `FileNotFoundError`。集中到一处以后，所有脚本的查找顺序完全一致：

    1. 环境变量 OPENOCD（可以是路径，也可以是命令名）
    2. 仓库内置的 tools/artery-openocd/bin-<platform>/openocd[.exe]
    3. PATH 里的 openocd / openocd-at32
    4. 常见安装位置（AT32 IDE、/opt、/usr/local、AT32IDE_DIR）
    5. 以上都没有 → 自动下载 Artery 预编译包，解到 tools/artery-openocd/

第 5 步是后加的：tools/ 被 .gitignore 排除，新 clone 或者同事机器上大概率
没有内置包，以前只能报错让人手动解压。现在 `python flash/get_openocd.py`
（以及任何真的要去烧录的脚本）会自己把包拉下来，只下一次，之后走第 2 步。

自动下载的开关与覆盖项：
    OPENOCD_NO_DOWNLOAD=1 / OPENOCD_OFFLINE=1   只查找，不下载（CI / 离线环境）
    OPENOCD_URL=<zip 地址>                      换镜像（内网、代理不可用时）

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

# Artery at32-dev 分支的跨平台预编译包：仓库里每个平台一个 bin-<platform>/ 目录，
# 外加 scripts/（OpenOCD 标准脚本）。下载后摊平到 tools/artery-openocd/ 下，
# 目录结构与早期手工解压的结果完全一致，脚本无需区分来源。
UPSTREAM = "amoxu/tool-openocd-at32"
DOWNLOAD_URLS = (
    "https://codeload.github.com/%s/zip/refs/heads/master" % UPSTREAM,
    "https://github.com/%s/archive/refs/heads/master.zip" % UPSTREAM,
)
CACHE_DIR = os.path.join(TOOLS, "cache")
CACHE_ZIP = os.path.join(CACHE_DIR, "openocd-at32-master.zip")


def platform_dir():
    """当前平台在预编译包里的目录名，例如 bin-windows_amd64 / bin-linux_x86_64。"""
    machine = ""
    try:
        import platform as _platform
        machine = (_platform.machine() or "").lower()
    except Exception:
        machine = ""

    if IS_WINDOWS:
        if sys.maxsize <= 2 ** 32 or machine in ("x86", "i386", "i686"):
            return "bin-windows_x86"
        return "bin-windows_amd64"
    if sys.platform == "darwin":
        return "bin-darwin_arm64" if machine in ("arm64", "aarch64") else "bin-darwin_x86_64"
    if machine in ("aarch64", "arm64"):
        return "bin-linux_aarch64"
    if machine.startswith("armv7") or machine.startswith("armv6"):
        return "bin-linux_armv7l"
    return "bin-linux_x86_64"


# 内置包可能以任一平台目录名解压出来；按当前平台排前面，找到哪个用哪个。
# bin-macos_* 是旧版本包的命名，留着兼容已经解压好的老目录。
_BUNDLED = tuple(
    [os.path.join(BUNDLE, platform_dir(), "openocd" + EXE)] +
    [os.path.join(BUNDLE, name, "openocd" + EXE) for name in (
        "bin-windows_amd64", "bin-windows_x86",
        "bin-linux_x86_64", "bin-linux_aarch64", "bin-linux_armv7l",
        "bin-darwin_x86_64", "bin-darwin_arm64",
        "bin-macos_x86_64", "bin-macos_arm64",
    )] +
    [os.path.join(BUNDLE, "bin", "openocd" + EXE)]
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

_HINT = """\
OpenOCD 未找到。按顺序尝试过：
  1) 环境变量 OPENOCD
  2) 仓库内置 %s
  3) PATH 里的 openocd
  4) 常见安装位置（AT32 IDE / /opt / /usr/local / AT32IDE_DIR）
  5) 自动下载（本次已跳过：离线模式或下载失败）

处理方式（任选其一）：
  * 重新跑一次不带离线开关的命令，让它自己下载：
        python flash/get_openocd.py --force
  * 没有外网：把 Artery 包解压到 %s
    （bin-<platform>/ 与 scripts/ 两个目录，结构见 flash/README.md）
  * 用现成的 Artery 版 OpenOCD：
        Windows: set OPENOCD=C:\\AT32IDE\\OpenOCD\\bin\\openocd.exe
        Linux  : export OPENOCD=/opt/openocd/bin/openocd
  * 内网镜像：set OPENOCD_URL=http://your-mirror/openocd-at32-master.zip

注意：主线 OpenOCD 不支持 AT32L021 的 flash 算法，必须用 Artery 分支。""" % (BUNDLE, BUNDLE)


def _is_exec(path):
    """存在 + 可执行。Windows 不看执行位（没有这个概念）。"""
    if not path or not os.path.isfile(path):
        return False
    return True if IS_WINDOWS else os.access(path, os.X_OK)


def _say(text, quiet=False):
    if not quiet:
        sys.stderr.write(text + "\n")
        sys.stderr.flush()


def download_allowed():
    """自动下载是否允许（CI / 离线环境用环境变量关掉）。"""
    for var in ("OPENOCD_NO_DOWNLOAD", "OPENOCD_OFFLINE"):
        if os.environ.get(var, "").strip().lower() in ("1", "true", "yes", "on"):
            return False
    return True


def find_openocd(required=True):
    """只查找、不下载：返回可执行的 OpenOCD 路径；required=False 时找不到返回 None。"""
    env = os.environ.get("OPENOCD")
    if env:
        env = os.path.expanduser(env)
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

    for name in ("openocd", "openocd-at32"):
        found = shutil.which(name)
        if found:
            return found

    ide = os.environ.get("AT32IDE_DIR")
    if ide:
        cand = os.path.join(os.path.expanduser(ide), "OpenOCD", "bin", "openocd.exe")
        if _is_exec(cand):
            return cand

    for cand in _SYSTEM:
        if _is_exec(cand):
            return cand

    if required:
        raise RuntimeError(_HINT)
    return None


# ---------------- 自动下载 ----------------

def _fetch(url, dest, quiet=False):
    """最小可用的下载器：只用标准库，自动跟随系统代理（http_proxy/https_proxy）。"""
    import urllib.request

    req = urllib.request.Request(url, headers={"User-Agent": "at32l021-openocd-fetch/1"})
    tmp = dest + ".part"
    with urllib.request.urlopen(req, timeout=60) as resp, open(tmp, "wb") as out:
        total = resp.headers.get("Content-Length")
        total = int(total) if total and total.isdigit() else 0
        got = 0
        while True:
            chunk = resp.read(64 * 1024)
            if not chunk:
                break
            out.write(chunk)
            got += len(chunk)
            if not quiet and total:
                sys.stderr.write("\r  %5.1f%%  %6.1f / %6.1f MB"
                                 % (100.0 * got / total, got / 1048576.0, total / 1048576.0))
                sys.stderr.flush()
    if not quiet:
        sys.stderr.write("\r  下载完成 %6.1f MB            \n" % (got / 1048576.0))
        sys.stderr.flush()
    os.replace(tmp, dest)


def _install_zip(zip_path, plat, quiet=False):
    """把 zip 里的 bin-<plat>/ 与 scripts/ 摊平到 tools/artery-openocd/。"""
    import zipfile

    exe_name = "openocd" + EXE
    try:
        zf = zipfile.ZipFile(zip_path)
    except Exception as exc:
        _say("  zip 无法打开（%s），已删除，下次会重新下载" % exc, quiet)
        try:
            os.remove(zip_path)
        except OSError:
            pass
        return None

    base = os.path.abspath(BUNDLE)
    count = 0
    with zf:
        names = zf.namelist()
        root = names[0].split("/", 1)[0] if names else ""
        bin_prefix = "%s/%s/" % (root, plat)
        scr_prefix = "%s/scripts/" % root
        for name in names:
            if name.endswith("/"):
                continue
            if name.startswith(bin_prefix):
                rel = name[len(bin_prefix):]
                dest_root = os.path.join(BUNDLE, plat)
            elif name.startswith(scr_prefix):
                rel = name[len(scr_prefix):]
                dest_root = SCRIPTS
            else:
                continue
            dest = os.path.join(dest_root, rel)
            if not os.path.abspath(dest).startswith(base + os.sep):    # zip slip 防护
                continue
            folder = os.path.dirname(dest)
            if folder and not os.path.isdir(folder):
                os.makedirs(folder)
            with zf.open(name) as src, open(dest, "wb") as out:
                shutil.copyfileobj(src, out)
            if not IS_WINDOWS:
                os.chmod(dest, 0o755 if rel == exe_name else 0o644)
            count += 1

    exe = os.path.join(BUNDLE, plat, exe_name)
    if not _is_exec(exe):
        _say("  解压后仍找不到 %s（包内平台目录缺失？）" % exe, quiet)
        return None
    if count < 10:      # scripts/ 有几百个文件，太少说明没取到 scripts
        _say("  只解出 %d 个文件，scripts/ 可能不完整" % count, quiet)
    return exe


def _smoke_test(exe, quiet=False):
    """跑一次 --version：能起来说明二进制/依赖没问题，失败只提示不中断。"""
    import subprocess
    try:
        p = subprocess.run([exe, "--version"], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=30)
        out = p.stdout.decode("utf-8", "replace").strip().splitlines()
    except Exception as exc:
        _say("  警告：%s --version 执行失败（%s）" % (exe, exc), quiet)
        return False
    if out:
        _say("  " + out[0].strip(), quiet)
    return bool(out)


def download_openocd(force=False, quiet=False):
    """下载并安装 Artery OpenOCD；成功返回可执行文件路径，失败返回 None。

    force=True 忽略本地缓存的 zip 重新下载（换平台、怀疑包损坏时用）。
    """
    plat = platform_dir()
    try:
        if not os.path.isdir(CACHE_DIR):
            os.makedirs(CACHE_DIR)
    except OSError as exc:
        _say("无法创建下载缓存目录 %s：%s" % (CACHE_DIR, exc), quiet)
        return None

    if force or not os.path.isfile(CACHE_ZIP):
        url_override = (os.environ.get("OPENOCD_URL") or "").strip()
        urls = (url_override,) if url_override else DOWNLOAD_URLS
        got = False
        for url in urls:
            _say("下载 Artery OpenOCD（%s）" % plat, quiet)
            _say("  " + url, quiet)
            try:
                _fetch(url, CACHE_ZIP, quiet=quiet)
                got = True
                break
            except Exception as exc:
                _say("  失败：%s" % exc, quiet)
        if not got:
            _say("自动下载失败。可设置 OPENOCD_URL 指向可访问的包，"
                 "或手动把 bin-%s/ 与 scripts/ 放到 %s" % (plat, BUNDLE), quiet)
            return None

    exe = _install_zip(CACHE_ZIP, plat, quiet=quiet)
    if not exe:
        if os.path.isfile(CACHE_ZIP) and force:
            os.remove(CACHE_ZIP)
        return None
    _say("已安装 OpenOCD：%s" % exe, quiet)
    _say("scripts：%s" % SCRIPTS, quiet)
    _smoke_test(exe, quiet=quiet)
    return exe


def ensure_openocd(required=True, download=None, force=False, quiet=False):
    """定位 OpenOCD：环境变量 → 内置包 → PATH → 常见位置 → 自动下载。

    download=None 时看环境变量决定要不要下载；False 表示只查找（CI / --check）。
    """
    oc = find_openocd(required=False)
    if oc:
        return oc

    if download is None:
        download = download_allowed()
    if download:
        oc = download_openocd(force=force, quiet=quiet)
        if oc:
            return oc
    elif not quiet:
        _say("OpenOCD 缺失，且已禁用自动下载（OPENOCD_NO_DOWNLOAD/OPENOCD_OFFLINE）", quiet)

    if required:
        raise RuntimeError(_HINT)
    return None


def scripts_available():
    """内置 scripts 目录是否可用（决定要不要给 -s）。"""
    return os.path.isdir(SCRIPTS)


def scripts_for(exe=None):
    """OpenOCD 脚本目录（`-s` 参数）：内置优先，其次相对于可执行文件。

    用 OPENOCD 指向别人装的 Artery 版时，它的 scripts 往往不在 tools/ 下，
    而是在 `bin-<platform>/../scripts` 或 `share/openocd/scripts`，按这几种
    布局找一遍。都没有就返回 None（此时不加 -s，交给 OpenOCD 自己的默认搜索路径）。
    """
    cands = [SCRIPTS]
    if exe:
        d = os.path.dirname(os.path.abspath(exe))
        cands += [
            os.path.join(d, "scripts"),
            os.path.join(d, os.pardir, "scripts"),
            os.path.join(d, os.pardir, "share", "openocd", "scripts"),
            os.path.join(d, os.pardir, os.pardir, "share", "openocd", "scripts"),
        ]
    for cand in cands:
        cand = os.path.normpath(cand)
        if os.path.isfile(os.path.join(cand, "interface", "stlink.cfg")):
            return cand
    return None


def scripts_dir(exe=None, required=True):
    """同 scripts_for()，找不到时按 required 抛错。"""
    found = scripts_for(exe)
    if found:
        return found
    if not required:
        return None
    raise RuntimeError(
        "OpenOCD 脚本目录不存在：%s\n"
        "跑一次 `python flash/get_openocd.py --force` 重新拉取（含 scripts）；"
        "若用系统/自装的 OpenOCD，请把 OPENOCD 指向其 bin 目录下、与 scripts/ 同级的可执行文件。" % SCRIPTS)


def check_scripts(exe=None):
    """兼容旧调用：确保能拿到脚本目录（找不到就抛错）。"""
    return scripts_dir(exe)


def require_unified_cfg():
    if not os.path.isfile(UNIFIED_CFG):
        raise RuntimeError("OpenOCD 配置不存在：%s" % UNIFIED_CFG)
    return UNIFIED_CFG


def image_arg(path):
    """OpenOCD 的 Tcl 解析器把反斜杠当转义符，Windows 路径必须换成 /。"""
    return os.path.abspath(path).replace("\\", "/")


def require_pyserial():
    """统一的依赖缺失提示：直接抛 SystemExit，避免一串 traceback。

    返回 serial 模块本身，调用方可以延迟到真正开串口时再导入
    （`--help` 不该因为没装 pyserial 就失败）。
    """
    try:
        import serial
        from serial.tools import list_ports  # noqa: F401
        return serial
    except ImportError:
        raise SystemExit(
            "需要 pyserial：\n"
            "  Windows: python -m pip install pyserial\n"
            "  Linux  : python3 -m pip install pyserial   （或 apt install python3-serial）")


def python_cmd():
    """当前解释器路径，供 bat/sh 包装脚本转发时使用。"""
    return sys.executable or ("python" if IS_WINDOWS else "python3")
