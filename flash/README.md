# AT32L021 固件烧录说明

本目录随 CI 流水线的固件产物一起打包，包含使用 DAP-Link（CMSIS-DAP）或 ST-Link 烧录所需的全部脚本和 OpenOCD 配置。

> **关于 cfg：只用一个。** 全工程只有 `flash/at32l021.cfg` 这一份 OpenOCD 配置，芯片/Flash 驱动定义、烧录校验、从向量表可靠启动都收在这里。旧的 `flash/at32l021_run.cfg` 和 `flash/openocd/at32l021xx.cfg` 已删除，不要再找。`tools/artery-openocd/scripts/` 只提供标准 `interface/*.cfg`，不再是目标配置来源。

## 产物包内容

```
x8/
├── firmware.elf / firmware.bin / firmware.hex   固件镜像
├── FLASH.md                                     本说明
├── tools/artery-openocd/                        工程自带 OpenOCD（含 L021 Flash 驱动）
│   └── scripts/interface/*.cfg                  标准接口配置（stlink / cmsis-dap）
└── flash/
    ├── at32l021.cfg                             唯一的 OpenOCD 配置（芯片 + 烧录 + 启动）
    ├── flash.sh / flash.bat                     通用烧录脚本
    ├── flash_daplink.sh / .bat                  DAP-Link 快捷入口
    ├── flash_stlink.sh / .bat                   ST-Link 快捷入口
    ├── run_console.py                           make run：烧录 + 交互串口
    ├── debug_run.py                             一键烧录 + 抓日志自检
    └── cli_test.py                              CLI 自动测试
```

## 前置条件

1. **必须使用雅特力 fork 的 OpenOCD**（主线版本不含 AT32 L021 的 Flash 驱动，会报 `flash driver 'at32l021xx' not found`）。脚本按下面顺序取用，第一个可用的胜出：

   | 顺序 | 来源 |
   |---|---|
   | 1 | 环境变量 `OPENOCD`（路径或命令名） |
   | 2 | 工程自带 `tools/artery-openocd/bin-<平台>/openocd[.exe]` |
   | 3 | `PATH` 里的 `openocd` / `openocd-at32` |
   | 4 | 常见安装位置（AT32 IDE、`AT32IDE_DIR`、`/opt`、`/usr/local`） |
   | 5 | **自动下载**（约 12.5 MB，只下一次，解到 `tools/artery-openocd/`） |

   `tools/` 不入 git，所以新 clone 或换机器时第 2 步是空的——第 5 步会补上，不必手工解压。
   离线/内网用 `OPENOCD_NO_DOWNLOAD=1`（或 `OPENOCD_OFFLINE=1`）关掉下载，用 `OPENOCD_URL=<镜像 zip>` 换源：

   ```bash
   python flash/get_openocd.py            # 有就用，没有就下载，打印路径
   python flash/get_openocd.py --check    # 只检查（0=就绪，1=缺失）
   python flash/get_openocd.py --force    # 忽略 tools/cache 里的 zip 重新下载
   ```

   Windows 上对应的入口是 `flash\get_openocd.bat`，Makefile 里是 `make openocd`。
2. 也可以用现成的：把 `openocd.exe` 加入 PATH；或设置环境变量 `OPENOCD=C:\path\to\openocd.exe`；或设置 `AT32IDE_DIR=D:\AT32IDE`，脚本会到 `OpenOCD\bin\` 下查找。
3. SWD 接线：**PA13 = SWDIO、PA14 = SWCLK、GND 必须共地**。目标板自供电时不要接 3.3 V。
4. **烧录后启动方式**：这些脚本不再用 `reset exit`——该芯片复位后会停在 ROM bootloader、调试串口无输出。脚本改为从 Flash 向量表（`0x08000000`/`0x08000004`）加载 MSP/PC 再 `resume`，确保用户程序可靠启动。

## 烧录命令

在**固件包根目录**（与 `firmware.bin`、`flash/` 同级）执行：

### Windows（cmd）

```bat
flash\flash_daplink.bat --image firmware.bin
flash\flash_stlink.bat  --image firmware.bin
```

等价的通用写法：

```bat
flash\flash.bat daplink --image firmware.bin
flash\flash.bat stlink  --image firmware.bin
```

### Git Bash / Linux / macOS

```bash
bash flash/flash.sh daplink --image firmware.bin
bash flash/flash.sh stlink  --image firmware.bin
```

### 常用变体

| 需求 | Windows | Git Bash |
|------|---------|----------|
| 烧录 ELF（按段写入） | `flash\flash.bat daplink --image firmware.elf` | `bash flash/flash.sh daplink --image firmware.elf` |
| 只擦除 Flash | `flash\flash.bat daplink --erase` | `bash flash/flash.sh daplink --erase` |
| 只打印命令不烧录 | `set DRY_RUN=1` 后执行 | `DRY_RUN=1 bash flash/flash.sh daplink --image firmware.bin` |
| 修改 SWD 速率 | `set OPENOCD_SPEED=1000` | `OPENOCD_SPEED=1000 bash flash/flash.sh daplink --image firmware.bin` |


### 终端颜色

用 Windows 自带的 `color` 命令改**整个控制台**的配色，不依赖 ANSI 转义，
所以普通 `cmd.exe`（双击、`cmd /c`、VS Code 终端）都一样生效：

| 结果 | 执行 | 窗口变成 |
|------|------|----------|
| 成功 | `color 0A` | 黑底亮绿，并打印 `ok flash done - firmware written and verified` |
| 失败 | `color 0C` | 黑底亮红，并打印 `error: flash FAILED (OpenOCD exit code N)` |

`color` 只能整屏改色，所以过程行（`==>` 提示、OpenOCD 自己的输出）保持原配色，
只有最后一行判定明显变色。每次开跑先 `color 07` 复位，上次失败留下的红不会串到
这一次；成功/失败的颜色留在窗口上，直到你自己 `color 07` 或关窗口。

| 开关 | 效果 |
|------|------|
| （默认） | `auto`：开，`color` 在所有 Windows 控制台都可用 |
| `--color` | 强制开 |
| `--no-color` | 关：不动你当前的配色（`Flash.bat` 也认这两个开关） |
| `FLASH_COLOR=auto` / `always` / `never` | 环境变量形式，同上 |
| `NO_COLOR=1`、`TERM=dumb` | 只影响 `auto`：关 |

输出重定向到文件或 CI 日志时，`color` 只改窗口、不改文本，日志里不会有任何转义字符。

Git Bash 下的 `flash.sh` 走另一条路：`color` 是 cmd 内建命令，bash 里没有，
那边仍用 ANSI 转义（`FLASH_COLOR=never`、`NO_COLOR=1` 或非终端时自动关闭）。

> `firmware.bin` / `firmware.hex` 脚本会自动带 `0x08000000` 基地址；`firmware.elf` 按段烧写，三者选其一即可。

## make run：下载 + 交互串口终端（推荐）

在工程根目录执行，一条命令完成「编译 → 烧录 → 可靠启动 → 打开可交互调试串口」：

```bash
make run                       # ST-Link 烧录，自动选第一个可用 COM 口，115200
make run PORT=COM3             # 指定调试串口号（跳过自动检测）
make run IFACE=daplink         # 用 DAP-Link / CMSIS-DAP 探针
```

不指定 `PORT` 时，脚本会枚举电脑上的串口并**自动选第一个能打开的**（跳过被串口助手占用的），日志里会打印检测到的端口列表和最终选择结果。若枚举不到会回退扫描 COM1–COM256。

进入后即可直接敲 CLI 命令（`help`、`status`、`mute`、`unmute`、`i2c 68 3`…），板子实时回显应答；按 `Ctrl+C`（或 POSIX 下输入 `:q`）退出。

配套 target：

| 命令 | 作用 |
|------|------|
| `make run` | 编译 + 烧录 + 打开交互串口终端 |
| `make flash` | 只编译 + 烧录 + 启动，不开终端 |
| `make console` | 只打开串口终端（已烧过、上电后直接连） |

内部实现：`flash/run_console.py` 用修复后的向量表启动方式（避免卡 ROM bootloader），并用 pyserial 逐字节转发键盘输入——行编辑和回显由板载 CLI 处理，效果和标准串口终端一致。脚本也支持批量模式便于自动化：`python flash/run_console.py --port COM6 --cmd status --cmd unmute`。

> 先关闭占用调试串口的串口助手，否则 `make run`/`make console` 会打不开端口。

## 调试串口命令（CLI）

调试串口 USART1（PA9/PA10）现在是一个可扩展命令行：电脑终端（115200 8-N-1）发命令，MCU 解析执行。输入 `help` 查看全部命令。USART1 RX 也改为中断环形缓冲。

常用命令：

| 命令 | 作用 |
|------|------|
| `help` | 列出所有命令 |
| `status` | 打印时钟 / 功放状态 / DEVID / 环形缓冲状态 |
| `tx AA 55 01 01 00 02` | 把 HEX 字节原样转发到协议串口（PA2 TX） |
| `rxcmd AA 55 01 01 00 02` | 把字节注入本地 EA038 解析器（等同主机发来的帧） |
| `send 01 00` | 构造并发送一帧 EA038 应答（ID + 数据） |
| `mute` / `unmute` / `sleep` / `init` / `bypass` | 功放控制快捷命令。`unmute` 为完整恢复：若在 SLEEP 会重新初始化、若在 BYPASS 会重载 preset 恢复 DSP，最后写 PLAY |
| `amp eq bass` | EQ 设置（std/bass/treble/voice/gentle） |
| `i2c 68 03` / `i2cw 68 11 03 00` | 读 / 写 16 位 I2C 寄存器 |
| `amp eq std` / `amp eq treble` / `amp eq voice` | 本地切三种音效（不发协议帧） |
| `i2cstat` | I2C 传输/错误计数 |
| `i2cspeed` / `i2cspeed 400k` / `i2cspeed 1M` | 显示或设置 I2C SCL 速率（100 kHz～1 MHz，受 PCLK1 限制） |
| `mirror on` / `mirror off` | 开关协议串口 RX 的 HEX 镜像打印 |

扩展方式：在 `src/debug_cli.c` 的 `cli_commands[]` 里加一行，或运行时调用 `cli_register()`（最多 8 个自定义命令）。handler 签名 `int handler(char *args)`。

自动测试（烧录后由脚本发命令并打印应答）：

```bat
flash\cli_test.bat --port COM6 --script
flash\cli_test.bat --port COM6 --cmd status --cmd "i2c 68 3"
```

## 协议串口中断接收与调试镜像

USART2（PA2/PA3，EA038 协议口）已改为**中断接收**：`USART2_IRQn` 收到字节时在 ISR 中写入 64 字节环形缓冲，`proto_poll()` 从缓冲取字节喂解析器，不再轮询 UART 寄存器。

- 收到的字节会**立即在调试串口（PA9/PA10）以 HEX 镜像打印**，按 `AA 55` 帧头分行，例如：
  ```
  [EA038 RX]: AA 55 01 01 00 02
  [EA038 TX] MUTE      len=5 sum=OK : FF 55 01 01 00 03
  ```
- 关闭镜像：在 `uart.c` 中把 `u2_rx_mirror` 初始值改为 `0`，或运行时调用 `uart2_rx_mirror_enable(0)`。
- 相关接口：`uart2_rx_available()`（缓冲内字节数）、`uart2_rx_overflow()`（溢出丢弃计数）。
- 注意 ISR 中的调试打印是阻塞式写 USART1，EA038 短帧无影响；若改为高速大数据量传输，建议把打印移出 ISR。

## 一键调试（烧录 + 复位 + 抓日志 + 自检）

连上硬件后，运行 `debug_run` 脚本即可自动完成：**烧录固件 → 复位运行 → 从 PA9/PA10 调试串口抓取启动日志 → 检查 I2C2/FS2105SE 初始化并给出 PASS/FAIL 结论**。需要 Python 3 + `pyserial`（`pip install pyserial`）。

```bat
rem Windows：双击 debug_run.bat 或命令行执行
flash\debug_run.bat                        rem 自动检测调试串口，烧录+复位+抓日志
flash\debug_run.bat --port COM6            rem 指定调试串口
flash\debug_run.bat --interface daplink    rem 使用 DAP-Link（默认 ST-Link）
flash\debug_run.bat --build                rem 先编译再烧录
```

```bash
# Git Bash / Linux
bash flash/debug_run.sh --port COM6
```

常用变体：

| 需求 | 参数 |
|------|------|
| 不重新烧录，只复位并抓日志 | `--no-flash` |
| 完全不用调试器，手动按复位后抓日志 | `--capture-only` |
| 缩短/延长抓取时间（秒） | `--duration 6` |
| 指定 SWD 速率 | `--speed 1000` |
| 指定日志保存路径 | `--log-file build/debug.log` |

脚本会把捕获的日志和自检结果保存到 `build/debug_last.log`。自检覆盖：编译时间、启动横幅、时钟报告、双串口信息、I2C2 初始化各阶段、FS2105SE DEVID（默认应为 `0x2019`）。若串口提示"被占用"，先关闭其他串口监视器。

**确认固件是否为最新编译**：上电后调试串口第一行会打印编译时间戳（由编译器 `__DATE__`/`__TIME__` 生成），例如：

```
=== Firmware build: Dec 12 2026 00:19:48 ===
```

这行在任何初始化之前输出，即使后续初始化卡住也能看到，用来确认板上跑的就是刚编译的固件。它和功放 preset 自己的导出时间（`2026_12_11_22:25`）是两回事：前者是**固件编译时间**，后者是**调音参数导出时间**。`debug_run.py` 会单独把编译时间打印出来并附上固件文件的修改时间供对照。

## 打包"一键烧录包"发给别人（pack_release）

自己烧录走上面的脚本；要把固件交给同事/客户升级时用 `pack_release`，产出一个自带工具链的 zip。

```bat
flash\pack_release.bat                 rem 编译 + 打包 + 出 zip
flash\pack_release.bat --no-build      rem 直接用现有 build\ 打包
flash\pack_release.bat --both          rem 裸机 + RT-Thread 两套固件放同一个包
flash\pack_release.bat --name fw_v1.2  rem 自定义包名
flash\pack_release.bat --no-tools      rem 不打进 OpenOCD（CI 用，见下）
```

产物：`dist\AT32L021_FW_<时间>.zip`（约 1.9 MB / 24 个文件，单固件包）。

Linux / macOS / Git Bash 下等价入口是 `make release`：先走 `all` 编译，再调
`pack_release.py --no-build` 出 zip，额外参数通过 `RELEASE_ARGS` 传入，例如
`make release RELEASE_ARGS="--name fw_v1.2 --no-tools"`。

`--no-tools` 用于没有 Windows 版 `openocd.exe` 的机器（CI runner）：包内仍有一键
`Flash.bat`、固件和 `at32l021.cfg`，但不含 `tools/openocd.exe` 与 `tools/scripts/`，
改附一份 `tools/README.txt` 说明如何补齐。CI 因此能出包而不联网下载工具链
（20 个文件，约 0.15 MB）；开发机上工具链齐备时同一个脚本自动打完整包。

```
AT32L021_FW_.../
    Flash.bat            一键烧录，ST-Link / CMSIS-DAP 自动识别
    README.txt           接线、步骤、排错（给接收方看）
    MANIFEST.txt         版本、git 提交、固件大小、build 时间戳、sha256
    at32l021.cfg         唯一的 OpenOCD 目标配置
    msg/*.txt            Flash.bat 打印的中文提示
    firmware/            firmware.bin | .hex | .elf | .sha256
    tools/openocd.exe    内置 Artery OpenOCD（单文件，无需安装）
    tools/scripts/       只保留 stlink.cfg / cmsis-dap.cfg / swj-dp.tcl / mem_helper.tcl
```

包里的 `Flash.bat` 也有同一套颜色开关：成功 `color 0A` 把窗口刷绿，失败
`color 0C` 刷红，可用 `Flash.bat --color` / `--no-color` 或 `FLASH_COLOR=always|never`。
`color` 是 cmd 内建命令，双击运行、`cmd /c` 调用都能看到，不依赖 ANSI。

要点：

- **接收方零依赖**：解压后直接双击运行；不需要 Python、pyserial、串口助手或 AT32 IDE，也不占用调试串口。
- **写入即校验**：等价于 `program <image> verify`，并从 Flash 向量表加载 MSP/PC 启动；退出码 + 日志里的
  `Application resumed` 双重判定，避免"报成功但没跑起来"。
- **失败可诊断**：命中 `no device found` / `open failed` 会额外打印"没检测到探针"，并回显 `flash_log.txt` 末尾 12 行。
- **探针自动切换**：先试 ST-Link（hla_swd），失败再试 CMSIS-DAP（swd）；`--stlink` / `--daplink` 可锁定。
- **多功能包**：`--both` 时包内是 `baremetal\` 与 `rtthread\` 两份 `firmware.bin`，`Flash.bat` 启动时让用户选 1/2。
- **编码坑**：`Flash.bat` 保持纯 ASCII，中文提示放 `msg\*.txt` 用 `type` 输出。cmd 在 `chcp 65001` 下解析
  含中文的批处理行会吞掉下一行的 `echo`（本项目已复现），拆开后不再受影响。
- 打包器会检查 `firmware.bin` 是否比 `src/` 旧（提示 build 可能过期），并从镜像里提取 `__DATE__/__TIME__`
  组成 `build` 戳写进 `MANIFEST.txt`。

## 功放初始化参数（官方工具导出 preset）

FS2105SE 的上电初始化使用 Fs-Techno 官方调音工具导出的参数文件：

- 数据源：`src/fs21xx_params_std.h` / `_treble.h` / `_voice.h` / `_bypass.h`（寄存器表 26 项 + 左右声道 DSP RAM 各 308 个 32-bit 字）。
- 加载器：`src/fs2105se_preset.c` / `.h`，负责把表按正确时序写入芯片。

**后续替换调音参数**：把官方工具导出的 `.h` 丢进 `src/eq_conf/`，再运行 `python convert_eq.py`（或双击工程根目录 `convert_eq.bat`）——会自动校验结构、归一化符号名、备份旧表、写入两个工程并编译。也可以手动覆盖对应的 `src/fs21xx_params_<profile>.h`，只要导出符号仍是 `*_preset0_dev0` 这套名字；若导出用了别的预设索引，先归一化或同步改 `src/fs_preset_<profile>.c` 里的引用。

EQ 切换默认会重载这份官方 preset（因为旧的 FLAT 系数是占位假数据，会覆盖真实调音 RAM）。如需恢复旧的占位 FLAT 表机制，在编译时加 `-DFS_USE_OFFICIAL_PRESET=0`。

### I2S 时钟模式（从官方 preset 寄存器反推，供 host 侧对接）

功放是 **I2S 从机**（LRCLK/BCLK/DIN 均为输入脚，见 datasheet Pin 6/7/8），时钟由 host 提供。preset 写入的寄存器值决定了它期望的 I2S 格式，逐位解析如下：

| 寄存器 | preset 值 | 关键位 | 含义 |
|---|---|---|---|
| 0x17 I2SCTRL | 0x980B | I2SSR[15:12]=9 | 输入采样率 **48 kHz** |
|  |  | AUTO[8]=0 | **关闭自动检测**，固定按 48 kHz 解析 |
|  |  | I2SF[2:0]=3 | **Philips 标准 I2S**（MSB 先发） |
|  |  | I2SSZM[5]=0 | 非 32-bit 特殊格式 |
|  |  | I2SDOE[11]=1 | DOUT 输出使能 |
| 0x18 I2SSET | 0x110A | BCMP[4:3]=01 | I2S 位时钟 **32 bit/帧** |
|  |  | BCLKP[6]=0 | BCLK **不反相**：上升沿采样 LRCLK/DIN，下降沿发 DOUT |
|  |  | I2SODS[1]=1 | 输出数据移位使能 |
| 0x19 TDMCTRL | 0x1406 | TDMEN[15]=0 | **TDM 关闭**（普通 2 声道，非 TDM） |
| 0x5C TDMC | 0x0303 | RX0/RX1/TX0/TX1 EN=1 | 左右声道收发均使能 |
| 0x5D TDMCRXS | 0x0010 | RX0S=0, RX1S=1 | 左声道=slot0，右声道=slot1 |
| 0x5F TDMCSRC | 0x0011 | TX0/TX1SRC=1 | DOUT 源为左右声道 8xfs |

**给 host 的对接口径**：
- 采样率 **48 kHz**，格式 **标准 I2S（Philips）**，**16 bit 数据**（BCMP=32 bit/帧 ÷ 2 声道）。
- BCLK = LRCLK × 32 = 48 kHz × 32 = **1.536 MHz**（data bits 16 × 2 ch）；LRCLK 48 kHz。
- BCLK 极性正常（不反相），LRCLK 低=左声道 / 高=右声道，MSB 在 LRCLK 跳变后第 2 个 BCLK 沿送出。
- 若 host 想改用 44.1 kHz 或其它采样率，必须同步改 0x17 的 I2SSR 位（或设 AUTO=1 让它自动检测），否则会出现 sample-rate error（ANASTAT bit5 SRDL 会置 1）。

> 注：preset 里 0x17 从手册默认 0x900B 改为 0x980B（开了 DOUT），0x19 从默认 0x1486 改为 0x1406（关了 TDM slot 检查）。

### I2C 读写验证打印

上电初始化时会打印读到的芯片 ID 和写入验证结果：

```
[FS] DEVID=0x2019 OK
[FS] preset STD 2026_12_20_16:39: regs=26 ram=308/ch
[FS] registers done (26) / left CRAM done (308) / right CRAM done (308)
[FS] I2S 48000Hz/3072000Hz PLL=016C/0090/0003 I2SCTRL=980B
[I2C2] stats: WR=1269 RD=0 err=0 (ack=0 to=0) last=OK
[VERIFY] CRAM ref: 2/10 match, 0 read err (info)
[VERIFY] spot 0CE/123/124: 0/6 match (info)
[VERIFY] I2C WR=1287 RD=0 err=0
[VERIFY] result: PASS (0 fail)
```

`[FS] preset <音效名> <时间戳>` 就是当前生效的调音表版本（`STD`/`TREBLE`/`VOICE` 之一，后面是该份表 `src/fs21xx_params_*.h` 的导出时间），升级或换音效后先看这一行确认参数有没有更新。

- `CHIP ID` 行显示实际从 DEVID(0x03) 寄存器读到的值，datasheet 默认是 `0x2019`（本机实测 `0x2019`，I2C 通信正常）；若为 `0x0000`/`0xFFFF` 通常是 I2C 接线或供电问题。
- `i2cstat` 命令：随时查看累计的写/读次数、传输字节数和各类错误计数（ACK 失败 / 超时 / 参数错误）；**任何一次传输失败都会立即单独打印错误行**，不会静默。
- `i2cspeed` 命令：显示/设置 SCL 速率。默认 **350 kHz**（`CLKCTRL=00304141`，tLOW 1.44 µs，满足手册 tLOW ≥1.3 µs）；`i2cspeed 1M` 能在 48 MHz PCLK1 下跑到 1 MHz，但该档要求 tR ≤120 ns，板上 4.7 kΩ 上拉约 200 ns，属超规运行，不建议长期用。切换后建议再跑一次 `verify`，确认 `err=0`。若时钟 Profile 是 `HICK8`（PCLK1 8 MHz），最高只能到 800 kHz，命令会打印实际值。
- `verify` 命令：读回 DEVID + 统计 I2C 传输错误数，输出 PASS/FAIL。判据是 **DEVID 正确 + 写入零错误**（26 个寄存器 + 616 个 CRAM 字全部被芯片 ACK）。
- **关于 CRAM 读回**：本机实测 `DACEQRL/RH (0x44/0x45)` **恒返回系数第 0 字 `0000h/2019h`**，与 `DACEQA(0x46)` 写入的地址无关（已用 `DACEQA=00CEh`、CAM 突发位、关 DSP、`SYSCTRL=POWER_DOWN` 四种条件验证；`DACEQA` 本身回读是正确的）。因此 CRAM 采样与 `0CE/123/124` 定点比对只作 info，**不计入 PASS/FAIL**，不要用它的 MISMATCH 判断写入失败。
- `proto` 命令：输出 EA038 链路质量——`rx/ok/tx` 帧数、`sum/len/cmd/hdl` 帧错误计数、`drop ovf/ore` 丢字节计数（`ovf`=软件环形缓冲满，`ore`=USART 接收溢出）。两者为 0 即表示协议串口没有丢包；出错时控制台也会即时打印一行如 `[EA038] SUM ERR id=01 n=1`。
- 需要逐笔打印每一次寄存器读写时，把 `src/i2c.c` 顶部的 `I2C2_RW_DEBUG` 改为 1 后重新编译（默认关闭，避免加载 preset 时约 1900 次写把串口刷屏）。

## 故障排查

- **`flash driver 'at32l021xx' not found`**：换用雅特力 fork 的 OpenOCD。
- **`OpenOCD not found` / 下载失败**：先 `python flash/get_openocd.py --check` 看是"没装"还是"下载不通"。
  没装就 `python flash/get_openocd.py` 自动拉取；公司网络拦 GitHub 就设 `OPENOCD_URL=<内网镜像 zip>`，
  或直接 `set OPENOCD=C:\AT32IDE\OpenOCD\bin\openocd.exe` 跳过下载。
  Linux 上预编译版还依赖 `libusb-1.0-0`（`apt install libusb-1.0-0`），缺库时 `--version` 会执行失败。
- **`firmware image not found`**：检查当前目录是否是包根目录，以及 `--image` 的文件名是否正确（默认 `build/firmware.elf` 仅适用于完整工程目录）。
- **连接失败 / `Error connecting to target`**：检查 SWDIO/SWCLK 是否接反、GND 是否共地、目标板是否供电，可先把 `OPENOCD_SPEED` 降到 1000 kHz。
- **调试串口一片空白 / 看不到打印**：这是本芯片最常见的现象，根因是复位或断电上电后 PC 停在 ROM bootloader（`0x1ffffxxx`/`0x1fffee10`），没有跳转到用户 Flash——固件其实已经烧好、代码也没问题。解决办法（任选其一）：
  1. 双击 `flash\debug_run.bat`：烧录 + 从 Flash 向量表加载 MSP/PC 启动 + 抓日志自检，最省事。
  2. 双击 `flash\flash_at32_openocd.bat`：已修复为烧录后从向量表启动（由唯一的 `flash\at32l021.cfg` 完成），不再用会卡 bootloader 的 `program ... verify reset exit`。
  3. 已经烧过固件、只是重新上电后没打印：双击 `flash\run_app.bat`，只拉起程序、不擦写 Flash。
  4. 注意用管理员运行，且串口助手若占用着 COM 口要先关掉。
- **为什么普通 `reset run` 不行**：AT32L021 在部分板子上 `reset run` 后 PC 会停在 ROM bootloader 而不跳转到用户 Flash。正确做法是从 `0x08000000`（MSP）/ `0x08000004`（复位向量）加载后 resume。所有脚本现在都统一调用 `flash/at32l021.cfg`，由它完成这一步；自行写脚本时 `-f flash/at32l021.cfg` 即可，不要只用 `reset run`。
- **烧录后不运行**：确认 BOOT0 为 0（从 Flash 启动），并检查复位电路。

工程完整说明见源码仓库的 `README.md`。
