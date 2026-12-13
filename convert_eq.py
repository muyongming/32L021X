#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
FS-Techno 导出头 -> 工程编译用参数表（一键转换）
================================================
把 FS-Techno 导出的 `fs21xx_params_*.h` 丢进 `src/eq_conf/`，运行本脚本：

  1. 扫描 `src/eq_conf/*.h`，识别每个文件属于哪种音效（STD / TREBLE / VOICE / BYPASS）；
  2. 结构校验（26 个寄存器、ACCKEY、RAM 字数、DEV_ADD、时间戳宏）；
  3. 把符号名归一化成描述符文件固定引用的名字，写到各工程的
     `src/fs21xx_params_<profile>.h`（只覆盖本次提供的音效，其余不动）；
  4. 打印与旧表的差异（多少 RAM 字变了），并检查各表是否还存在“两张一样”的问题；
  5. 自动 `make` 编译两个工程（`--no-build` 可跳过）。

常用命令：
  convert_eq.bat                              # 双击：自动识别 + 落盘 + 编译
  python convert_eq.py --list                 # 只看 src/eq_conf 里有什么
  python convert_eq.py --dry-run              # 只校验和对比，不写文件
  python convert_eq.py --map preset0_dev2.h=STD --map preset0_dev3.h=TREBLE
  python convert_eq.py --targets .            # 只同步当前工程
  python convert_eq.py --no-build --no-backup

识别规则（文件名不分大小写，命中即用）：
  std / standard / normal            -> STD
  treble / high / bright             -> TREBLE
  voice / vocal / speech             -> VOICE
  bypass / default / flat / normal0  -> BYPASS（默认/直通曲线）
识别不到时会逐项询问（回答 s 可跳过），选择会记到 `src/eq_conf/mapping.txt`，
下次同名文件直接复用。也可以手动编辑该文件：
  fs21xx_params_preset0_dev2.h = STD
"""

import argparse
import datetime
import os
import re
import shutil
import subprocess
import sys

PROFILES = ("STD", "TREBLE", "VOICE", "BYPASS")
FILE_OF = {"STD": "std", "TREBLE": "treble", "VOICE": "voice", "BYPASS": "bypass"}
# 顺序有意义：先匹配到的先用，所以 "default"/"flat" 归到 BYPASS，
# 而 "std"/"normal" 仍归 STD。
KEYWORDS = (
    ("BYPASS", ("bypass", "default", "flat")),
    ("STD", ("std", "standard", "normal")),
    ("TREBLE", ("treble", "high", "bright")),
    ("VOICE", ("voice", "vocal", "speech")),
)

# 导出文件里每声道尾部这 3 个字是导出时间/校验类元数据，不参与 EQ，也不影响听感
EQ_META_WORDS = (0x0CE, 0x123, 0x124)

EXPECT_REGS = 26
EXPECT_RAM = 308
EXPECT_DEV_ADDR = 0x68
ACCKEY_REG, ACCKEY_VAL = 0x0B, 0x0091

ARRAY_HEAD_RE = re.compile(
    r"const\s+static\s+struct\s+(reg_params|ram_params)\s+(\w+)\s*\[\s*\]\s*=\s*\{")
ITEM_RE = re.compile(r"\{\s*(0x[0-9A-Fa-f]+|\d+)\s*,\s*(0x[0-9A-Fa-f]+|\d+)\s*\}")
TIME_RE = re.compile(r'#define\s+(\w*PRESET\w*_TIME)\s+"([^"]*)"')
DEVADD_RE = re.compile(r"#define\s+(\w*DEV_ADD\w*)\s+(0x[0-9A-Fa-f]+|\d+)")
RAMLEN_RE = re.compile(r"#define\s+FS21XX_RAM_TAB_LENGTH_[LR]CH\s+(0x[0-9A-Fa-f]+|\d+)")
REGLEN_RE = re.compile(r"#define\s+FS21XX_REG_TAB_LENGTH_\w+\s+(0x[0-9A-Fa-f]+|\d+)")

# 归一化：不管工具导出用的是 presetN/devM，落盘后一律是描述符认识的固定名字
RENAMES = (
    (r"\bFS21XX_PRESET_\w*_TIME\b", "FS21XX_PRESET_PRESET0_DEV0_TIME"),
    (r"\bFS21XX_DEV_ADD_\w+\b", "FS21XX_DEV_ADD_PRESET0_DEV0"),
    (r"\bFS21XX_REG_TAB_LENGTH_\w+\b", "FS21XX_REG_TAB_LENGTH_PRESET0_DEV0"),
    (r"\bram_params_tab_l_ch_\w+\b", "ram_params_tab_l_ch_preset0_dev0"),
    (r"\bram_params_tab_r_ch_\w+\b", "ram_params_tab_r_ch_preset0_dev0"),
    (r"\breg_params_tab_\w+\b", "reg_params_tab_preset0_dev0"),
    (r"__FS21XX_PARAMS_\w*?_H__", "__FS21XX_PARAMS_PRESET0_DEV0_H__"),
)

REPO = os.path.dirname(os.path.abspath(__file__))
# 同一个仓库的两个工程（裸机 / RT-Thread），脚本各放一份，互相保持同步
PEERS = [p for p in (os.path.join(os.path.dirname(REPO), n) for n in
                     ("at32l021-baremetal", "at32l021-baremetal-new"))
         if os.path.isdir(os.path.join(p, "src"))
         and os.path.normcase(p) != os.path.normcase(REPO)]
SIBLING = PEERS[0] if PEERS else os.path.join(os.path.dirname(REPO), "at32l021-baremetal-new")


# ---------------------------------------------------------------- 基础工具
def say(msg=""):
    print(msg)


def rule(msg):
    print("\n=== %s %s" % (msg, "=" * max(0, 58 - len(msg))))


def to_int(tok):
    return int(tok, 16) if tok.lower().startswith("0x") else int(tok)


def read_text(path):
    with open(path, "r", encoding="utf-8", errors="replace", newline="") as f:
        return f.read()


def write_text(path, text):
    """覆盖写；目标可能是 FS-Techno 导出的只读文件，先解除只读。"""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if os.path.exists(path):
        try:
            os.chmod(path, 0o666)
        except OSError:
            pass
    with open(path, "w", encoding="utf-8", errors="replace", newline="") as f:
        f.write(text)


def array_body(text, brace):
    depth = 0
    for i in range(brace, len(text)):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return text[brace + 1:i]
    raise ValueError("数组没有闭合（文件可能被截断）")


# ---------------------------------------------------------------- 解析 / 归一化
def parse_export(text):
    """解析导出头，返回 regs / ram_l / ram_r / 宏 / 数组名。"""
    out = {"regs": None, "ram_l": None, "ram_r": None,
           "names": {}, "time": None, "dev_addr": None,
           "ram_len": None, "reg_len": None}
    for m in ARRAY_HEAD_RE.finditer(text):
        kind, name = m.group(1), m.group(2)
        items = [(to_int(a), to_int(b))
                 for a, b in ITEM_RE.findall(array_body(text, m.end() - 1))]
        if kind == "reg_params":
            out["regs"], out["names"]["regs"] = items, name
        elif "_l_ch" in name:
            out["ram_l"], out["names"]["ram_l"] = items, name
        elif "_r_ch" in name:
            out["ram_r"], out["names"]["ram_r"] = items, name
        else:
            raise ValueError("无法判断声道：数组 %s（名字里没有 _l_ch / _r_ch）" % name)
    m = TIME_RE.search(text)
    if m:
        out["time"] = m.group(2)
    m = DEVADD_RE.search(text)
    if m:
        out["dev_addr"] = to_int(m.group(2))
    m = RAMLEN_RE.search(text)
    if m:
        out["ram_len"] = to_int(m.group(1))
    m = REGLEN_RE.search(text)
    if m:
        out["reg_len"] = to_int(m.group(1))
    return out


def normalize(text):
    for pat, new in RENAMES:
        text = re.sub(pat, new, text)
    return text


def validate(info):
    errs, warns = [], []
    for key, label in (("regs", "寄存器表 reg_params_tab_*"),
                       ("ram_l", "左声道 ram_params_tab_l_ch_*"),
                       ("ram_r", "右声道 ram_params_tab_r_ch_*")):
        if not info[key]:
            errs.append("找不到 %s" % label)
    if errs:
        return errs, warns

    regs, ram_l, ram_r = info["regs"], info["ram_l"], info["ram_r"]
    if len(regs) != EXPECT_REGS:
        errs.append("寄存器表 %d 项（应为 %d，通常少了 ACCKEY 0x0B）" % (len(regs), EXPECT_REGS))
    if (ACCKEY_REG, ACCKEY_VAL) not in regs:
        errs.append("寄存器表里没有 ACCKEY {0x0B, 0x0091}，CRAM 会写不进去")
    if len(ram_l) != len(ram_r):
        errs.append("左右声道字数不一致：L=%d R=%d" % (len(ram_l), len(ram_r)))
    if len(ram_l) != EXPECT_RAM:
        warns.append("每声道 %d 字（工程历来是 %d 字，固件按实际长度写，可用但请确认导出设置）"
                     % (len(ram_l), EXPECT_RAM))
    if info["ram_len"] is not None and info["ram_len"] != len(ram_l):
        errs.append("宏 FS21XX_RAM_TAB_LENGTH_*CH=%d 与实际 %d 字不符"
                    % (info["ram_len"], len(ram_l)))
    # 工具导出的 REG_TAB_LENGTH 历来是 0x19（25，不含 ACCKEY 那一项），两种都算对
    if info["reg_len"] is not None and info["reg_len"] not in (len(regs), len(regs) - 1):
        warns.append("宏 FS21XX_REG_TAB_LENGTH_*=0x%04X 与实际 %d 项不符"
                     % (info["reg_len"], len(regs)))
    if info["dev_addr"] not in (None, EXPECT_DEV_ADDR):
        warns.append("DEV_ADD=0x%02X（FS2105SE 一般为 0x68）" % info["dev_addr"])
    if not info["time"]:
        errs.append("没有导出时间宏 FS21XX_PRESET_*_TIME")
    return errs, warns


# ---------------------------------------------------------------- 旧表比较
def diff_summary(new, old):
    """返回 (寄存器差异项数, RAM 差异字数, 差异索引列表)。old 可能为 None。"""
    if not old or not old.get("regs"):
        return None
    reg_diff = sum(1 for a, b in zip(new["regs"], old["regs"]) if a != b)
    reg_diff += abs(len(new["regs"]) - len(old["regs"]))
    idx = [i for i, (a, b) in enumerate(zip(new["ram_l"], old["ram_l"])) if a != b]
    idx += [len(new["ram_l"]) + i
            for i, (a, b) in enumerate(zip(new["ram_r"], old["ram_r"])) if a != b]
    return reg_diff, len(idx), idx


def eq_same(ta, tb):
    """两份表“听感相同”判定：寄存器表 + 每声道除 3 个元数据字外的 RAM。"""
    if not ta or not tb or ta.get("regs") != tb.get("regs"):
        return False
    if not ta.get("ram_l") or len(ta["ram_l"]) != len(tb["ram_l"]):
        return False
    for chan in ("ram_l", "ram_r"):
        for i, (a, b) in enumerate(zip(ta[chan], tb[chan])):
            if i in EQ_META_WORDS:
                continue
            if a != b:
                return False
    return True


# ---------------------------------------------------------------- 映射
def guess_profile(name):
    stem = os.path.splitext(name)[0].lower()
    for profile, words in KEYWORDS:
        for w in words:
            if w in stem:
                return profile
    return None


def load_mapping(path):
    m = {}
    if not os.path.isfile(path):
        return m
    for line in read_text(path).splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        k, v = line.split("=", 1)
        v = v.strip().upper()
        if v in PROFILES:
            m[k.strip().lower()] = v
    return m


def save_mapping(path, mapping):
    lines = ["# FS-Techno 导出文件 -> 音效（STD / TREBLE / VOICE / BYPASS）",
             "# 由 convert_eq.py 自动维护，可手动编辑；# 开头为注释。"]
    for k in sorted(mapping):
        lines.append("%s = %s" % (k, mapping[k]))
    write_text(path, "\n".join(lines) + "\n")


def resolve_mapping(files, args):
    """返回 {文件名: profile}，未识别且非交互时报错。"""
    mapping = load_mapping(args.mapping)
    for item in args.map or []:
        if "=" not in item:
            raise SystemExit("--map 格式应为 文件名=STD|TREBLE|VOICE|BYPASS，收到：%s" % item)
        k, v = item.split("=", 1)
        v = v.strip().upper()
        if v not in PROFILES:
            raise SystemExit("--map 里的音效只能是 STD / TREBLE / VOICE / BYPASS：%s" % item)
        key = os.path.basename(k.strip()).lower()
        mapping[key] = v
    result, taken = {}, {}
    for path in files:
        name = os.path.basename(path)
        profile = args.force.get(name.lower()) if args.force else None
        profile = profile or mapping.get(name.lower()) or guess_profile(name)
        if not profile:
            if not sys.stdin or not sys.stdin.isatty():
                raise SystemExit(
                    "无法判断 %s 属于哪种音效。请用 --map %s=STD 指定，"
                    "或在 src/eq_conf/mapping.txt 里写一行。" % (name, name))
            say("  %s 识别不到音效（导出文件名里没有 std/treble/voice/bypass 关键词）" % name)
            while True:
                ans = input("    属于哪种？[1]STD  [2]TREBLE  [3]VOICE  [4]BYPASS  [s]跳过 : ").strip().lower()
                if ans in ("s", ""):
                    profile = None
                    break
                if ans in ("1", "std"):
                    profile = "STD"
                elif ans in ("2", "treble"):
                    profile = "TREBLE"
                elif ans in ("3", "voice"):
                    profile = "VOICE"
                elif ans in ("4", "bypass"):
                    profile = "BYPASS"
                else:
                    say("    输入 1/2/3/4 或 s")
                    continue
                mapping[name.lower()] = profile
                break
        if not profile:
            say("  跳过 %s" % name)
            continue
        if profile in taken:
            raise SystemExit("冲突：%s 和 %s 都要写到 %s，请只保留一个（或先移走一个）"
                             % (taken[profile], name, profile))
        taken[profile] = name
        result[path] = profile
    if mapping:
        save_mapping(args.mapping, mapping)
    return result


# ---------------------------------------------------------------- 工程/编译
def discover_targets(args):
    if args.targets:
        out = []
        for t in args.targets:
            p = os.path.abspath(t)
            if p not in out:
                out.append(p)
        return out
    return [REPO] + list(PEERS)


def build(proj):
    # make 优先（增量、依赖完整）；没有 make 的机器退回 build.sh（Windows 上装
    # 的是 Git Bash 但没装 make，或者 Linux 最小镜像里没有 make，都会走这条）。
    make = shutil.which("make")
    bash = shutil.which("bash")
    if make:
        cmd = [make]                      # runs in cwd=proj below
    elif bash:
        cmd = [bash, "build.sh", "x8"]    # build.sh cds to its own repo root
    else:
        return "make 与 bash 都不在 PATH，跳过编译"
    p = subprocess.run(cmd, cwd=proj, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True,
                       encoding="utf-8", errors="replace")
    if p.returncode != 0:
        tail = "\n".join(p.stdout.strip().splitlines()[-12:])
        return "编译失败（exit %d）\n%s" % (p.returncode, tail)
    size = ""
    for line in p.stdout.splitlines():
        if re.match(r"\s*\d+\s+\d+\s+\d+\s+\d+\s+[0-9a-fA-F]+\s+\S+$", line):
            size = "text=%s data=%s bss=%s" % tuple(line.split()[:3])
    for line in p.stdout.splitlines():
        if "warning:" in line:
            return "编译通过但出现警告：%s" % line.strip()
    return "编译通过  %s" % size


# ---------------------------------------------------------------- 主流程
def main():
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

    ap = argparse.ArgumentParser(
        description="把 FS-Techno 导出头转换成工程编译用的参数表（STD/TREBLE/VOICE/BYPASS）",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src-dir", default=os.path.join(REPO, "src", "eq_conf"),
                    help="原始导出头目录（默认 src/eq_conf）")
    ap.add_argument("--targets", nargs="+", default=None,
                    help="要同步的工程目录，默认本工程 + 同级 at32l021-baremetal-new")
    ap.add_argument("--map", action="append",
                    help="指定映射，如 --map preset0_dev2.h=STD（可多次）")
    ap.add_argument("--mapping", default=None, help="mapping.txt 路径")
    ap.add_argument("--list", action="store_true", help="只列出目录内容与现有各表状态")
    ap.add_argument("--dry-run", action="store_true", help="只校验/对比，不写文件、不编译")
    ap.add_argument("--no-build", action="store_true", help="不自动编译")
    ap.add_argument("--no-backup", action="store_true", help="覆盖前不备份旧表")
    args = ap.parse_args()

    mapping_given = bool(args.mapping)
    args.mapping = args.mapping or os.path.join(args.src_dir, "mapping.txt")
    args.force = None
    src_dir = os.path.abspath(args.src_dir)
    targets = discover_targets(args)
    main_target = targets[0]

    rule("扫描 %s" % src_dir)
    if not os.path.isdir(src_dir):
        os.makedirs(src_dir, exist_ok=True)
    files = sorted(os.path.join(src_dir, f) for f in os.listdir(src_dir)
                   if f.lower().endswith(".h"))
    # 两个工程各放了一份脚本，但原始导出只维护一份：本工程目录空就借用同级的
    if not files:
        for peer in PEERS:
            alt = os.path.join(peer, "src", "eq_conf")
            if not os.path.isdir(alt):
                continue
            alt_files = sorted(os.path.join(alt, f) for f in os.listdir(alt)
                               if f.lower().endswith(".h"))
            if alt_files:
                say("  （本工程 src/eq_conf 为空，改用 %s）" % alt)
                src_dir, files = alt, alt_files
                if not mapping_given:
                    args.mapping = os.path.join(alt, "mapping.txt")
                break
    if not files:
        say("  目录是空的。把 FS-Techno 导出的 fs21xx_params_*.h 放进来再运行。")
        say("  （导出路径：工具菜单 Export -> Preset 0 / Dev 0，文件名保持默认即可）")
        return 0 if args.list else 1

    for path in files:
        info = parse_export(read_text(path))
        say("  %-34s 导出 %-18s %s regs / %s words  -> %s"
            % (os.path.basename(path), info["time"] or "?",
               len(info["regs"] or []), len(info["ram_l"] or []),
               guess_profile(os.path.basename(path)) or "需指定"))

    if args.list:
        rule("工程现状")
        for t in targets:
            say("  %s" % t)
            for profile in PROFILES:
                p = os.path.join(t, "src", "fs21xx_params_%s.h" % FILE_OF[profile])
                if os.path.isfile(p):
                    info = parse_export(read_text(p))
                    say("    %-6s %-32s 导出 %s" % (profile, os.path.relpath(p, t),
                                                   info["time"] or "?"))
                else:
                    say("    %-6s （缺失）" % profile)
        return 0

    rule("识别音效")
    jobs = resolve_mapping(files, args)
    if not jobs:
        say("  没有可转换的文件。")
        return 1
    for path, profile in sorted(jobs.items(), key=lambda kv: kv[1]):
        say("  %-34s -> %s" % (os.path.basename(path), profile))

    rule("校验与差异")
    prepared, failed = {}, 0
    for path, profile in jobs.items():
        name = os.path.basename(path)
        try:
            info = parse_export(read_text(path))
        except ValueError as exc:
            say("  [FAIL] %s：%s" % (name, exc))
            failed += 1
            continue
        errs, warns = validate(info)
        for w in warns:
            say("  [WARN] %s：%s" % (name, w))
        if errs:
            for e in errs:
                say("  [FAIL] %s：%s" % (name, e))
            failed += 1
            continue
        old_path = os.path.join(main_target, "src", "fs21xx_params_%s.h" % FILE_OF[profile])
        old = parse_export(read_text(old_path)) if os.path.isfile(old_path) else None
        d = diff_summary(info, old)
        if d is None:
            say("  [ OK ] %-6s %s -> 新增（旧表不存在）" % (profile, name))
        elif d[1] == 0 and d[0] == 0:
            say("  [ OK ] %-6s %s -> 与现有表完全相同（内容没变）" % (profile, name))
        else:
            say("  [ OK ] %-6s %s -> 寄存器 %d 项变化，RAM %d/%d 字变化"
                % (profile, name, d[0], d[1], len(info["ram_l"]) + len(info["ram_r"])))
        say("         导出时间 %s，ACCKEY 0x0091 在位，%d regs / %d+%d words"
            % (info["time"], len(info["regs"]), len(info["ram_l"]), len(info["ram_r"])))
        prepared[profile] = (path, normalize(read_text(path)), info)

    if failed:
        say("\n有 %d 个文件没通过校验，未写入任何文件。" % failed)
        return 1
    if args.dry_run:
        say("\n--dry-run：校验通过，未写文件（去掉该参数即落盘）。")
        return 0

    rule("写入")
    stamp = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
    for t in targets:
        for profile in PROFILES:
            if profile not in prepared:
                continue
            src_name, text, _ = prepared[profile]
            dst = os.path.join(t, "src", "fs21xx_params_%s.h" % FILE_OF[profile])
            if (not args.no_backup) and os.path.isfile(dst):
                bak = os.path.join(t, "src", "bak", "eq_%s" % stamp,
                                   os.path.basename(dst))
                os.makedirs(os.path.dirname(bak), exist_ok=True)
                shutil.copy2(dst, bak)
            write_text(dst, text)
            say("  %-16s %-32s <- %s"
                % (os.path.basename(t), os.path.relpath(dst, t), src_name))

    rule("各表一致性")
    tables = {}
    for profile in PROFILES:
        p = os.path.join(main_target, "src", "fs21xx_params_%s.h" % FILE_OF[profile])
        if os.path.isfile(p):
            tables[profile] = parse_export(read_text(p))
    warn_same = []
    for i, a in enumerate(PROFILES):
        for b in PROFILES[i + 1:]:
            if a in tables and b in tables and eq_same(tables[a], tables[b]):
                warn_same.append((a, b))
    for profile in PROFILES:
        if profile in tables:
            say("  %-6s 导出 %s  %d regs / %d words"
                % (profile, tables[profile]["time"], len(tables[profile]["regs"]),
                   len(tables[profile]["ram_l"])))
        else:
            say("  %-6s （缺失，固件编译会失败）" % profile)
    for a, b in warn_same:
        say("  !! %s 与 %s 的 EQ 段完全相同（只有 0x0CE/0x123/0x124 元数据字不同），"
            "切换听感不会有差别" % (a, b))

    if not args.no_build:
        rule("编译")
        rc = 0
        names = {"at32l021-baremetal": "裸机", "at32l021-baremetal-new": "RT-Thread"}
        for t in targets:
            if not os.path.isfile(os.path.join(t, "Makefile")):
                say("  %s：没有 Makefile，跳过" % t)
                continue
            res = build(t)
            say("  %-18s %s" % (names.get(os.path.basename(t), os.path.basename(t)), res))
            if res.startswith("编译失败"):
                rc = 1
        if rc:
            return rc

    rule("完成")
    if warn_same:
        say("  注意：仍有两份表曲线相同（见上），三种音效不会真正不同。")
    say("  启动行会打印所选表的导出时间，可直接核对是否生效。")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print("\n已取消。")
        sys.exit(130)
