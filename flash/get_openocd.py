#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""准备 OpenOCD：环境变量优先，没有就自动下载 Artery 预编译包。

    python flash/get_openocd.py             # 有就用，没有就下载，打印路径
    python flash/get_openocd.py --check     # 只检查，不下载（离线/CI 用）
    python flash/get_openocd.py --force     # 忽略缓存，重新下载
    OC="$(python flash/get_openocd.py 2>/dev/null)"     # 只取路径，日志走 stderr

路径打印在 stdout，进度和说明打印在 stderr，方便脚本里直接
`OC="$(...)"` 取用。

退出码：0 就绪；1 未找到且无法下载。
"""

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import toolchain  # noqa: E402  (与本文件同目录)


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="定位或下载 Artery OpenOCD（AT32L021 flash 驱动只在这个分支里）")
    ap.add_argument("--check", action="store_true",
                    help="只检查现有安装，不下载")
    ap.add_argument("--force", action="store_true",
                    help="忽略缓存 zip，重新下载")
    ap.add_argument("--quiet", action="store_true",
                    help="不打印进度，只输出路径")
    ap.add_argument("--print-path", action="store_true",
                    help="只输出路径（等价于 2>/dev/null）")
    args = ap.parse_args(argv)

    quiet = args.quiet or args.print_path
    oc = toolchain.ensure_openocd(required=False,
                                  download=False if args.check else None,
                                  force=args.force,
                                  quiet=quiet)

    if not oc:
        if not quiet:
            sys.stderr.write(
                "OpenOCD 未就绪：%s\n"
                "  * 联网重跑：python flash/get_openocd.py\n"
                "  * 有现成的：set OPENOCD=... / export OPENOCD=...\n"
                "  * 内网镜像：set OPENOCD_URL=http://mirror/openocd-at32-master.zip\n"
                % toolchain.BUNDLE)
        return 1

    if not quiet:
        # 说明一下这个路径是哪来的，排错时有用
        if os.environ.get("OPENOCD"):
            origin = "环境变量 OPENOCD"
        elif os.path.normpath(oc).startswith(os.path.normpath(toolchain.BUNDLE)):
            origin = "仓库内置（tools/artery-openocd）"
        else:
            origin = "系统安装"
        sys.stderr.write("OpenOCD: %s  [%s]\n" % (oc, origin))
        if not toolchain.scripts_available():
            sys.stderr.write("警告：%s 不存在，-s 参数将不可用\n" % toolchain.SCRIPTS)

    print(oc)
    return 0


if __name__ == "__main__":
    sys.exit(main())
