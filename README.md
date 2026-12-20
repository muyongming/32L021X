# AT32L021 裸机工程（arm-none-eabi-gcc，无 Cube / 无 HAL）

一个最小可编译骨架：启动文件 + 链接脚本 + CMSIS 寄存器定义 + USART1/USART2/I2C2 驱动 + 完整时钟配置 + EA038 串口协议（可扩展命令表）+ FS2105SE 功放后端 + 演示程序。USART1（PA9/PA10）专用于 `printf` 调试，USART2（PA2/PA3）专用于 EA038 二进制通信，I2C2（PA0/PA1）控制 FS2105SE，PA5 控制其 PDN/SDZ。
CMSIS 头文件、启动文件和链接脚本来自 Artery 官方 `AT32L021_CMSIS_Driver` / `AT32L021_Firmware_Library`，
应用代码直接读写寄存器，不链接任何厂商 HAL/SPL 源文件。

## RT-Thread Nano v4.1.1（默认启用）

工程已移植 **RT-Thread Nano v4.1.1**（2025-09-02 发布的最新 Nano 版，官方源码原样放在 `third_party/rtthread-nano/`）。
采用 `RT_USING_USER_MAIN` 方式：**现有 `main()` 原样变成 RTOS 的主线程**，所有 UART/I2C/协议/功放/CLI 代码无需改动即可在 RTOS 下运行。

- 板级适配：`src/rt_board.c`（SysTick 提供 tick、2KB 静态堆 `SMALL_MEM_AS_HEAP`、`rt_hw_console_output` 经 USART1 输出，未初始化时丢弃字符避免启动卡死）、`src/rtconfig.h`。
- 启动：Cortex-M0+ 上下文切换用 Nano 官方 `libcpu/arm/cortex-m0/context_gcc.S`（强符号覆盖 startup 里 PendSV/HardFault 的 weak 别名）；`cmsis/startup_at32l021.s` 由 `bl main` 改为 `bl entry`，链接加 `-e entry`。
- 配置取舍（8KB SRAM）：优先级 8 级、tick 1000Hz、主线程栈 512B、idle 栈 128B、堆 2KB；未启用 FinSH / 设备框架（调试仍用现有 CLI + printf）。当前固件占用：text 29928 / data 264 / bss 5488，栈余量约 5KB。
- 切回裸机：`USE_RTTHREAD=0 bash build.sh`（或 `make USE_RTTHREAD=0`），并把 `cmsis/startup_at32l021.s` 里的 `bl entry` 改回 `bl main`。

## 目录

```
cmsis/   官方 CMSIS 内核头、AT32L021 寄存器头、启动文件（system_at32l021.c 已裁剪为无 SPL 依赖）
linker/  官方 Flash 链接脚本 x4/x6/x8
src/     main.c、clock.c/h、uart.c/h、i2c.c/h、protocol.c/h、commands.c/h、amp.c/h、fs2105se.c/h、board.h、syscalls.c、rt_board.c、rtconfig.h（RT-Thread 板级适配）
third_party/rtthread-nano/  RT-Thread Nano v4.1.1 官方源码（src / include / libcpu arm/cortex-m0）
tests/   protocol_host_test.c（主机侧协议测试）
ci/      linux.sh（CI 唯一入口：check / hosttest / build / package，两家流水线共用）
.github/ workflows/build.yml（GitHub Actions 自动编译）
.workflow/ MasterPipeline.yml（Gitee Go 自动编译）
build/   编译产物（elf / bin / hex，已被 .gitignore 忽略）
```

## 编译

Windows / Linux / macOS 用同一套命令（`Makefile` 的 recipe 是 POSIX sh 语法，
Windows 下由 Git Bash 或 MSYS2 提供 sh；`build.sh` 本身就是 bash 脚本）：

```bash
make                      # 需要 GNU make
# 或者（本机未装 make 时）
bash build.sh             # 默认 AT32L021x8 / 64 KB Flash
bash build.sh x6          # 32 KB Flash

USE_RTTHREAD=0 bash build.sh    # 只编裸机镜像（不带 RT-Thread）
make USE_RTTHREAD=0             # 同上，走 Makefile
```

工具链只要求 `arm-none-eabi-gcc` 在 `PATH` 里；也可以用 `CROSS_COMPILE` 指过去：

```bash
CROSS_COMPILE=/opt/gcc-arm-none-eabi/bin/arm-none-eabi- bash build.sh
make TOOLCHAIN=/opt/gcc-arm-none-eabi/bin/arm-none-eabi-
```

找不到工具链时 `build.sh` 会打印对应平台的安装命令后退出，不会只丢一条
`command not found`。

### 各平台差异（只有这几处）

| 项目 | Windows | Linux / macOS |
| --- | --- | --- |
| shell | Git Bash / MSYS2（`make` 需要 POSIX sh） | 自带 |
| Python | `python`（`PYTHON` 默认值） | `python3`（`PYTHON` 默认值） |
| OpenOCD | `OPENOCD` 环境变量，否则自动下载 `bin-windows_amd64/` | `OPENOCD` 环境变量，否则自动下载 `bin-linux_*` / `bin-darwin_*` |
| 串口名 | `COM6` | `/dev/ttyUSB0` / `/dev/ttyACM0` |
| 换行符 | `.bat` 为 CRLF，其余 LF | 全部 LF |

`PYTHON` 按平台自动选，装的位置不标准就覆盖它（`make run PYTHON=/usr/bin/python3.11`）。
串口两个平台都直接传给 `--port`；Linux 上不写 `--port` 也会自动探测
`/dev/ttyUSB*` / `/dev/ttyACM*`。

换行符由 `.gitattributes` 固定：`*.sh` / `*.py` / `Makefile` / `*.yml` 强制 LF，
`*.bat` 强制 CRLF，其余（含厂商 CMSIS 头）原样保存。

### 自检

```bash
make check        # = 编译 + 协议主机测试（与 CI 门禁一致）
make hosttest     # 只跑 tests/protocol_host_test.c，用主机 gcc/clang
make release      # 编译 + 打一键烧录包 dist/AT32L021_FW_<时间>.zip
```

也可以直接用 Makefile 的参数切换型号：

```bash
make DEVICE=AT32L021K6T7 LD_SCRIPT=linker/AT32L021x6_FLASH.ld
```

本机已验证（`arm-none-eabi-gcc 4.9.3`、RT-Thread Nano 默认开启）：
`make` 输出 `text 42648 B / data 280 B / bss 6696 B`，`bash build.sh x8`
输出 `text 42656 B`（两条路径的对象链接顺序不同，差 8 字节对齐），零警告。
**x6（32 KB）放不下**，上板请用 `x8`。

## GitHub Actions 自动编译

`.github/workflows/build.yml` 已配置好，把本目录作为仓库推送到 GitHub 即可生效：

- **触发方式**：`push`、`pull_request`，以及 Actions 页面上的手动「Run workflow」。
- **编译矩阵**：只构建 `x8`（64 KB）。四套系数表齐全后固件 `text+rodata` 约 35.7 KB，`x6`（32 KB）会溢 3.0 KB、`x4`（16 KB）完全放不下，放进矩阵只会永远红；Ubuntu runner 通过 apt 安装 `gcc-arm-none-eabi` 等工具链。
- **单一入口**：所有 job 都只调 `ci/linux.sh`（`check` / `hosttest` / `package`），Gitee Go 侧调同一个文件——两边各写一套命令正是之前 CI 连红的根因（`build.sh` 手写源文件列表漏文件、host test 缺 UART 桩）。
- **协议测试**：`ci/linux.sh hosttest` 在主机 gcc 下编译并运行 `tests/protocol_host_test.c`（带 `-Werror`），覆盖帧解析、校验错、未知命令、噪声重同步、多字节发送等用例。
- **固件产物**：两个 zip 一起上传为 Artifacts（保留 30 天）——`at32l021-x8-flash.zip` 是 `firmware.elf/.bin/.hex` + 烧录脚本，`AT32L021_FW_x8.zip` 是 `flash/pack_release.py` 出的一键烧录包（双击 `Flash.bat` 即可升级）。在对应 Actions 运行页面下载。
- **产物包内容**：`firmware.elf/.bin/.hex` + `FLASH.md`（烧录说明）+ `flash/`（DAP-Link/ST-Link 烧录脚本、OpenOCD 目标配置），下载解压后即可直接烧录，无需回到源码仓库。
- **打 Tag 发布**：推送 `v1.0` 这类 tag 时，编译和测试通过后自动创建 Release，并把 zip 产物包作为附件上传。
- 重复 push 同一分支时，旧的运行会被 `concurrency` 自动取消，只保留最新一次。

需要在 README 顶部加状态徽章时，把 `<owner>/<repo>` 换成你的仓库路径并插入这行：

`[![Build Firmware](https://github.com/muyongming/32L021X/actions/workflows/build.yml/badge.svg)](https://github.com/muyongming/32L021X/actions/workflows/build.yml)`

## Gitee Go 自动编译

`.workflow/MasterPipeline.yml` 是 Gitee Go 流水线配置。在 Gitee 仓库的「服务 → Gitee Go」开通后（个人账号有免费构建时长），推送即自动编译：

- **触发**：push 到 `main` 或 `rt-thread`——同一个仓库用两个分支装两个工程，两份配置都写了这两个分支，免得平台按默认分支读配置时漏掉另一个。
- **构建**：`build@gcc` 插件基于 Ubuntu 20.04，在命令中安装 `gcc-arm-none-eabi`、newlib-nano、`make`、`zip`，然后执行 `bash ci/linux.sh all x8`——与 GitHub Actions 完全相同的检查：LF 换行/可执行位/`bash -n`/`py_compile`/`--help`/OpenOCD 缺失时干净报错/`build.sh` 缺工具链报错，再跑主机协议测试，最后用 `build.sh` 与 `make` 各编一遍并打包。
- **不联网**：`OPENOCD_NO_DOWNLOAD=1`，CI 只验证「没有 OpenOCD 时给出可操作提示」，不会去下载工具；`--help` 也不再要求装 pyserial（依赖延迟到真正开串口时才检查）。
- **注意**：Gitee Go 每个 step 是独立容器，`apt` 装的工具链不会留到下一个 step，所以安装与编译必须在同一个 step 内完成。
- **产物包**：`artifacts/x8/` 含 `firmware.elf/.bin/.hex` + `FLASH.md` + `flash/`（烧录脚本与 OpenOCD 配置），`at32l021-x8-flash.zip` 是它的压缩版；`AT32L021_FW_x8.zip` 由 `flash/pack_release.py` 生成，是给同事升级用的开箱即烧包（`Flash.bat` + `firmware/` + `at32l021.cfg` + `MANIFEST.txt`）。
- **CI 里的包不带 OpenOCD**：`tools/artery-openocd` 不进 git，CI 也不联网下载，所以流水线用 `pack_release.py --no-tools` 出包（20 文件，约 0.15 MB），包内 `tools/README.txt` 说明如何补齐；开发机上工具链齐备时同一个脚本会打出完整包（24 文件，约 1.9 MB，含 `openocd.exe`）。
- **制品**：`publish@general_artifacts` 把整个 `artifacts/` 上传到默认制品库 `at32l021_rtthread_firmware`，可在 Gitee Go「发布记录」下载。制品名只用小写字母、数字和下划线：带连字符时平台生成下载地址会出错（实测 `my-app` 取到的是 `app`），表现为日志里 `uploaded successfully!` 紧跟 `get artifact download url fail!`；两个工程也不能同名，因为两个分支共用同一个仓库的默认制品库。
- **若制品库本身不可用**：报同一个错说明是平台侧问题，删掉 `publish_firmware` 这一步即可（编译与测试不受影响）——固件 zip 仍以构建产物暂存 7 天，可从流水线运行详情页下载，GitHub Actions 侧另有保留 30 天的长期产物。
- 两份 CI 配置并存互不干扰：GitHub 不执行 `.workflow/`，Gitee 也不执行 `.github/`。

## 默认引脚与功能

| 功能 | 引脚 | 说明 |
|------|------|------|
| LED 闪烁 | PA4 | 原来的 PA1 已让给 I2C2_SDA；板载 LED 不同就改 `main.c` 的 `LED_PIN` |
| USART1_TX（调试） | PA9 (mux1) | 115200 8-N-1，接调试 USB-TTL 的 RX；`printf` 输出到这里 |
| USART1_RX（调试） | PA10 (mux1) | 接调试 USB-TTL 的 TX；`scanf`/`_read` 从这里读 |
| USART2_TX（通信） | PA2 (mux1) | 115200 8-N-1，接协议主机 RX，仅走 EA038 二进制帧 |
| USART2_RX（通信） | PA3 (mux1) | 接协议主机 TX |
| I2C2_SCL | PA0 (mux3) | 接 FS2105SE SCL，需外部 4.7 kΩ 上拉到 VDD |
| I2C2_SDA | PA1 (mux3) | 接 FS2105SE SDA，需外部 4.7 kΩ 上拉到 VDD |
| FS2105SE_PDN | PA5 (GPIO 输出) | 接 FS2105SE SDZ，1=运行，0=关机并复位 |
| FS2105SE I2C 地址 | 7 位 0x68 | ADS 接 4.7 kΩ 上拉到 DVDD（默认） |

> 注意：按官方 IOMUX 表，PA9/PA10 是 **USART1**（APB2），PA2/PA3 是 **USART2**（APB1），
> PA0/PA1 是 **I2C2**（APB1）。两条串口相互独立，调试文本不会混进协议帧。
> 原来 PA1 上的 I2C EEPROM 演示已让给 FS2105SE；`DEMO_I2C_EEPROM` 默认关闭。

上电后调试串口（PA9/PA10）会打印当前 SCLK/HCLK/APB1/APB2 频率与各外设时钟；
通信串口（PA2/PA3）只处理 EA038 帧。把 `main.c` 的 `EA038_DEBUG` 改为 0 可关闭调试输出。

## 时钟配置

`src/clock.c` 提供寄存器版时钟配置，`main.c` 顶部用 `CLOCK_PROFILE_SELECT` 选择：

| Profile | SCLK | AHB | APB1 | APB2 | 备注 |
|---------|------|-----|------|------|------|
| `CLOCK_PROFILE_HICK8` | HICK 8 MHz | 8 MHz | 8 MHz | 8 MHz | 复位后安全配置，无需外部晶振；I2C 最高 800 kHz |
| `CLOCK_PROFILE_HICK48` | HICK×6 = 48 MHz | 48 MHz | 48 MHz | 48 MHz | 自动设置 LDO 1.2 V + Flash 1WS |
| `CLOCK_PROFILE_PLL_HICK48`（默认） | PLL(HICK/2×12) = 48 MHz | 48 MHz | 48 MHz | 48 MHz | 无需外部晶振，I2C 可达 1 MHz |
| `CLOCK_PROFILE_HEXT8` | HEXT 8 MHz | 8 MHz | 8 MHz | 8 MHz | 需板载 8 MHz 晶振 |
| `CLOCK_PROFILE_PLL_HEXT80` | PLL(HEXT×10) = 80 MHz | 80 MHz | 5 MHz | 80 MHz | 需外部晶振，LDO 1.2 V + Flash 2WS |

> **为什么默认是 PLL_HICK48**：I2C2 没有独立时钟源，只能用 PCLK1。SCL 半周期最小 5 个
> PCLK1 周期，所以 1 MHz SCL 要求 PCLK1 ≥ 10 MHz；8 MHz 下最多 800 kHz。48 MHz 时钟下
> APB1 不分频，100 kHz～1 MHz 全部可达。

也可单独调用：

- `clock_config_hick8()` / `clock_config_hick48()` / `clock_config_pll_hick48()` /
  `clock_config_hext8()` / `clock_config_pll_hext80()`
- `clock_ahb_apb_set(CRM_AHB_DIV_1, CRM_APB1_DIV_2, CRM_APB2_DIV_1)` 等分频设置
- `clock_adc_div_set(...)`
- `clock_usart_source_set(...)`：同时设置 USART1/2 的时钟源（PCLK / SCLK / HICK48 / LEXT）；
  `clock_usart1_source_set(...)` / `clock_usart2_source_set(...)` 可分别设置
- `clock_i2c1_source_set(...)`：I2C1 时钟源；**I2C2 固定用 PCLK1**，无选择位
- `clock_clkout_set(CRM_CLKOUT_SCLK, CRM_CLKOUT_DIV_4)`：CLKOUT 输出
- `clock_update()`：从 CRM 重新计算 `system_sclk_clock` / `system_core_clock`（HCLK）/
  `system_apb1_clock` / `system_apb2_clock` / `system_adc_clock`

两个串口的波特率分别按实际 USART1/2 时钟计算（`clock_usart1_freq()` / `clock_usart2_freq()`），
I2C2 的 `CLKCTRL` 按当前 APB1 频率和目标 SCL 速率生成，因此切换时钟 Profile 后不需要手改驱动参数。

## I2C 速率配置

FS2105SE 支持 Fast-mode Plus，手册标称 SCL 最快 **1 MHz**，但**默认跑 350 kHz**——
按手册 Table 8 核算过时序，48 MHz PCLK1 + 4.7 kΩ 上拉并不能满足 400 kHz / 1 MHz 两档：

| 请求 | 实际分频 | 实际 SCL | tLOW | 手册要求 | 结论 |
| --- | --- | --- | --- | --- | --- |
| 1 MHz | `SCLx=20` | 1.0 MHz | 500 ns | tLOW ≥ 0.5 µs、tR ≤ 120 ns | tLOW 零余量；4.7 kΩ/50 pF 的 tR ≈ 200 ns **超规** |
| 400 kHz | `SCLx=56` | 400 kHz | 1.25 µs | tLOW ≥ 1.3 µs | **差 50 ns，不合规** |
| **350 kHz（默认）** | `SCLx=65` | **347.8 kHz** | **1.44 µs** | tLOW ≥ 1.3 µs | 合规，含 HICK48 ±1% 余量 |

速率在两处可配：

| 方式 | 用法 |
| --- | --- |
| 编译期 | `src/i2c.h` 的 `I2C2_SPEED_HZ`（默认 `350000`），或 `-DI2C2_SPEED_HZ=400000` |
| 运行期 | 调试口 `i2cspeed 350k` / `i2cspeed 400k` / `i2cspeed 1000000` / `i2cspeed 0x61A80`；不带参数则打印当前值 |

`i2cspeed` 输出实际生效值，请求超出 PCLK1 能力时会被夹取：

```
[CLI] i2c2 347kHz CLKCTRL=00304141     # 48 MHz PCLK1: SCLx=65
[CLI] i2c2 400kHz CLKCTRL=00383838     # 48 MHz PCLK1: SCLx=56
[CLI] i2c2 1000kHz CLKCTRL=00301414    # 48 MHz PCLK1: SCLx=20
[CLI] i2c2 100kHz CLKCTRL=0030ECEC      # 48 MHz PCLK1: SCLx=236
```

- 公式：`SCLx = round(PCLK1 / (2 x f_scl)) - (SCLD + 1)`，`SCLD` 固定 3；半个 SCL 周期 =
  `SCLx + SCLD + 1` 个 PCLK1，低电平就是这半个周期，所以 **400 kHz 档在 48 MHz 下必然只有 1.25 µs**；
- 范围夹取到 `I2C2_SPEED_MIN_HZ`(100 kHz) ～ `I2C2_SPEED_MAX_HZ`(1 MHz)，并受 SCLL/SCLH 8 位上限约束；
- 切换时会短暂关闭 I2C2 再写 `CLKCTRL`，只能在两次传输之间调用（CLI 命令天然满足）；
- 每次寄存器写之间的总线间隔（`i2c2_bus_settle()` ≈ 1 ms）按 HCLK 自动缩放，与 SCL 速率无关，
  这是 FS2105SE 消化控制字所需，不要因为提速就删掉。

实测（48 MHz PCLK1，ST-Link + COM6）：350 kHz 下 `DEVID=0x2019`、1289 次系数写入 `err=0`、
`[VERIFY] result: PASS`，`eq_bench.py` 平均 251 ms（400 kHz 时为 239 ms）。1 MHz 虽然也能跑通
`err=0`，但那是 4.7 kΩ 上拉在短线容下侥幸过关，**不建议**。

## EA038 串口协议（USART2）

协议来源：`D:\_embed\AT32L02\EA038串口通信协议需求文档_V02.pdf`。

帧格式（校验和 = `(ID + LEN + DATA[0..LEN-1]) & 0xFF`）：

```
HOST -> MCU : AA 55 | CMD_ID | LEN | DATA[LEN] | CHECK_SUM
MCU -> HOST : FF 55 |  STATUS_ID | LEN | DATA[LEN] | CHECK_SUM
```

已实现的 V0.2 命令（以文档 3.x 章节为准；2.2 节的 V0.1 枚举仍写着已删除的电影/音乐/新闻模式）：

| CMD | 功能 | 请求 | 应答 |
|-----|------|------|------|
| 0x01 | 静音 | `AA 55 01 01 00 02` | `FF 55 01 01 00 02` |
| 0x02 | 解除静音 | `AA 55 02 01 00 03` | `FF 55 02 01 00 03` |
| 0x03 | EQ Standard | `AA 55 03 01 00 04` | `FF 55 03 01 00 04` |
| 0x04 | EQ Bass Boost | `AA 55 04 01 00 05` | `FF 55 04 01 00 05` |
| 0x05 | EQ Treble Boost | `AA 55 05 01 00 06` | `FF 55 05 01 00 06` |
| 0x06 | EQ Voice | `AA 55 06 01 00 07` | `FF 55 06 01 00 07` |
| 0x07 | EQ Gentle | `AA 55 07 01 00 08` | `FF 55 07 01 00 08` |
| 0x10 | Sleep | `AA 55 10 01 00 11` | `FF 55 10 01 00 11` |
| 0x13 | 初始化功放 | `AA 55 13 01 00 14` | `FF 55 13 01 00 14` |
| 0x20 | BYPASS 默认音效 | `AA 55 20 01 00 21` | `FF 55 20 01 00 21` |

响应 ID 与命令 ID 一致；数据域固定 1 字节 `0x00`。未知命令、校验错、长度错不会应答，可通过
`proto_set_error_callback()` 注册错误回调做诊断。

### 扩展方式

- **加命令**：在 `src/protocol.h` 的 `ea038_cmd_id_t` 加 ID；在 `src/commands.h` 声明 handler；
  在 `src/commands.c` 的 `proto_commands[]` 里加一行 `PROTO_CMD_ENTRY(id, min, max, handler)`。
  handler 签名是 `proto_status_t handler(const proto_request_t*, proto_response_t*)`，填好
  `rsp->id / rsp->len / rsp->data` 返回 `PROTO_OK` 即自动发应答。
- **改帧格式/校验**：帧头、最大数据长度集中在 `src/protocol.h`；校验和集中在 `src/protocol.c`
  的 `checksum()`，解析状态机也在同一文件。
- **接/换功放**：`src/amp.h` 定义了 `amp_ops_t`（mute / set_eq / sleep / bypass / init）。
  当前 `src/fs2105se.c` 已实现 FS2105SE 后端并在 `main()` 中安装；换其他功放只需另写一组 ops
  并调用 `amp_ops_install()`，协议层无需改动。`amp.c` 保留无硬件默认后端供主机测试使用。
- **换传输通道**：协议发送统一走 `proto_transport_send()`（默认写 USART2），可覆盖此函数。
  接收既可 `proto_poll()` 轮询，也可在 UART RX 中断里直接 `proto_feed(byte)`。

## FS2105SE 功放后端

实现位于 `src/fs2105se.c/.h`，通过 `amp_ops_install()` 接入 `amp_ops_t`，协议层无需改动。

- **I2C 地址**：默认 7 位 `0x68`（ADS 脚 4.7 kΩ 上拉到 DVDD）。15 kΩ→0x69，47 kΩ→0x6A，120 kΩ→0x6B；
  改 `FS2105SE_ADDR7` 即可。
- **寄存器访问**：FS2105SE 每个寄存器是 16 位，写入顺序为 `REG, MSB, LSB`。
  `i2c2_reg_write16()` / `i2c2_reg_read16()` 已按此格式封装；读操作使用重复 START（Sr），
  符合手册的单寄存器读取时序。初始化时会读 `DEVID`（0x03，默认 0x2019）并通过调试串口打印。
- **PDN/SDZ**：PA5 推挽输出，低电平关机并复位。冷启动：PDN 低 500 ms（等电源建立）→ 拉高 →
  200 ms → I2C 软复位 → 全量下载参数表 → `SYSCTRL=0x0300`（Play）。休眠：`SYSCTRL=0x0000` →
  延时 30 ms → PDN 拉低；下一次 Unmute/Init 会自动重新初始化。
  对应手册 8.2：SDZ 拉高后 **≥10 ms** 才能访问 I2C（tON 典型 36 ms），断电前 **≥30 ms**
  让数字音量 ramp 走完（否则 Class-D 被硬切断就是一声 pop），SDZ 低电平需覆盖 tOFF 典型 10 ms。
- **Init 命令**（`amp init` / 协议 `CMD_AMP_INIT`）：先真拉一次 PDN——**先 `SYSCTRL=HiZ(0x0100)` →
  等 30 ms**（手册 Power Down 的 ramp 要求，和 `amp sleep` 同一套），再低 `FS_PDN_OFF_MS`
  （默认 **30 ms**，覆盖 tOFF 10 ms）→ 高 `FS_PDN_ON_MS`（默认 **40 ms**，覆盖 tON 36 ms，
  也满足 SDZ 高后 ≥10 ms 再访问 I2C）——然后完整跑一遍 DEVID 读取 → 软复位 → 全量下载
  26 个寄存器 + L/R 系数 RAM → 校验 → PLAY。
  因为功率级和内部状态都被 PDN 复位，这条路径不依赖芯片之前处于什么状态：半写坏的 CRAM、
  错乱的时钟、卡住的 DSP 都能拉回默认。PDN 会把音量寄存器（0x39/0x3A/0x3B）清回 0 dB，
  所以拉低前先读住主机音量，下载时跳过这三个寄存器，回 PLAY 前写入第一档渐入值、PLAY 后
  再渐入回原值，避免「先 0 dB 再掉下来」。若芯片本来就在睡眠（SDZ 已低、I2C 不可用），
  跳过 HiZ 那一步以免打印无意义的 FAIL。日志：`[FS] reinit: PDN low 30 ms -> high 40 ms`
  … `[FS] reinit OK, state=3`（3 = PLAYING）。
- **上电自愈**：冷启动第一次下载不成功时（功放电源比 MCU 起得晚、首个寄存器 NACK），
  `fs2105se_init()` 不再直接放弃，而是通过 PDN 重新上电再试，最多 `FS_INIT_RETRY`（默认 3）次，
  每次 PDN 低/高各 `FS_INIT_RETRY_OFF_MS` / `FS_INIT_RETRY_ON_MS`（默认 50/50 ms）。
  正常一次通过时零额外开销；重试过打印 `[FS] init OK (after retry)`，全失败才打印
  `[FS] init FAILED after 3 retries, state=0`。
- **串口工具注意**：板上的 CH340 把 DTR/RTS 接到了 NRST，串口助手**打开端口时会拉低复位**，
  表现为启动日志重复出现几段、甚至停在 `build:` 之后就没了（此时功放 PDN 还没拉高，所以没声音）。
  `flash/` 下所有脚本都已 `dtr=False; rts=False`；手动用串口助手时请取消 DTR/RTS 勾选，
  或干脆把这两根线从 NRST 上断开。
- **EA038 命令映射**：Mute=`SYSCTRL=0x0200`，Unmute=`0x0300`，Init=完整初始化，
  Sleep=Power Down + PDN 低。BYPASS 已改为「默认音效」：加载 `fs_preset_bypass` 那份默认 EQ
  参数表并进入 PLAY（这颗芯片没有模拟直通通路；早先「GDSPEN=0 关 DSP」的数字旁路已废弃——
  那样切 EQ 后听感不会变，容易被误判成没生效）。
- **EQ / 音效（重要）**：产品用四种音效，各占一份 FS-Techno 导出表，互不影响：

  | 主机命令 | 音效 | 参数文件 | 描述符 |
  | --- | --- | --- | --- |
  | `0x03` EQ Standard | STD | `src/fs21xx_params_std.h` | `src/fs_preset_std.c` |
  | `0x05` EQ Treble | TREBLE | `src/fs21xx_params_treble.h` | `src/fs_preset_treble.c` |
  | `0x06` EQ Voice | VOICE | `src/fs21xx_params_voice.h` | `src/fs_preset_voice.c` |
  | `0x20` BYPASS | BYPASS | `src/fs21xx_params_bypass.h` | `src/fs_preset_bypass.c` |

  `0x04` Bass / `0x07` Gentle 协议里有定义但产品不用，按 STD 处理。
  `BYPASS` / `amp eq bypass` 加载默认（直通）曲线；`unmute` 会从 BYPASS 退回 STD。
  换音效只需用工具导出 `Preset 0 / Dev 0` 覆盖对应那一个 `.h`，C 代码不用动（导出保持默认
  符号名 `reg_params_tab_preset0_dev0` / `ram_params_tab_*_preset0_dev0`）。
  更省事的做法：把导出的 `.h` 丢进 `src/eq_conf/`，双击工程根目录的 `convert_eq.bat`
  （或 `python convert_eq.py`）——结构校验、符号名归一化、旧表备份、写入两个工程、编译一次完成，
  用法见 `src/eq_conf/README.txt`。
  四份表的导出时间（启动行会打印对应音效的时间戳）：STD `2026_12_20_16:39`、
  TREBLE `2026_12_20_16:40`、VOICE `2026_12_20_16:39`、BYPASS `2026_12_12_15:30`
  （BYPASS 目前仍是 STD 的旧拷贝占位，把默认曲线导出后覆盖即生效）。三份新表寄存器表相同，
  RAM 系数 STD↔TREBLE 各声道差 3 字、STD↔VOICE 差 15 字、TREBLE↔VOICE 差 18 字。
  切换时若目标表与芯片现有数据完全相同，会跳过整片重载（日志 `[FS] EQ VOICE same as STD, no reload`）；
  数据不同时只写差异：逐字比较后按连续差异段推送（每段一次 `DACEQA` + 数据口连续写），
  控制寄存器表三份导出相同则整段跳过，日志形如 `[FS] patch OK: 62 word(s), 34 run(s) L+R, 167 I2C write(s)`。
  实测（350 kHz，`eq_bench.py`，`err=0`，平均 251 ms；下表是 2026_12_12 那版参数的
  基准，新表差异字数变了耗时会有小幅差别）：STD ↔ TREBLE 48 次写 / 184 ms，
  TREBLE → VOICE 200 次写 / 347 ms，VOICE → BYPASS 190 次写 / 339 ms，目标表与当前相同 18 ms
  （原全量 1269 次写 / 约 3.9 s）。
  耗时大头是两头各一次数字音量渐变（8 步 × 2 ms），寄存器 / CRAM 写本身只有几十毫秒，
  且切换期间功率级不再上下电（见下一条）。
  模式延时拆成独立宏：`FS_HIZ_DELAY_MS` / `FS_PD_DELAY_MS` / `FS_PLAY_DELAY_MS`（默认 10/10/10 ms；
  数据手册 tOFF=10 ms、tON=36 ms，PLAY 取 10 ms 只影响回包时刻，声音仍按 tON 起振）。
  仅 `FS_DAC_MUTE_ENABLE=0`（回退到 SYSCTRL MUTE + 功率级循环）时才会用到这三个延时。
  首次上电、I2C 软复位、Sleep 唤醒后仍走全量（解锁 → 26 寄存器 → L/R 616 字 → PLL/I2S → PLAY，约 1269 次写）。
  相关开关：`FS_PATCH_ENABLE`（0 关闭差异写入）、`I2C2_SETTLE_DIV`（4000 ≈ 3 ms 最保守、24000 ≈ 0.5 ms 实测也通过）、
  `FS_PATCH_MERGE_WORDS`（合并短间隔差异段，默认 0）。
  `FS_CRAM_STREAM_FAST` 默认 0：置 1 会跳过数据口间隔，实测 400 kHz 下约 300 字后 NACK/超时并卡住总线（err=63），不可用。
  基准脚本：`python flash/eq_bench.py --port COM6 --rounds 3`。
  一键回归（上电即可跑，20 项判定）：`python flash/verify_all.py --port COM6`
  —— 基线 STD / 差异补丁落地 / BYPASS 进入·同表跳过·unmute 退出 / sleep 唤醒全量重载 /
  0x20 协议帧回包 / 连发 6 条不等待，收尾核对 `err=0`、`ovf=0`。
- **切换不切功率级（`DACCTRL` 30h）**：`DACCTRL`（30h，默认 `222Ch`）自带三路数字渐变的开关
  `LFADE / RFADE / WFADE`（bit5/9/13，默认全开）和三路 DAC 数字静音 `LMUTE / RMUTE / WMUTE`
  （bit4/8/12，默认关）。换 EQ 的顺序：音量渐变到 -95.8 dB → 置三路 MUTE 静音 DAC
  （功率级留在 PLAY）→ 校验 ACCKEY 后写寄存器表 / 差量 CRAM → 解除 DAC 静音 → 音量渐入。
  全程 class-D 功率级不进出 Hi-Z / 掉电，也就没有重新偏置——老版本“切换中间一声 pop”正是
  Hi-Z → 掉电 → PLAY 那趟（tOFF 10 ms + tON 36 ms）造成的。
  相关宏：`FS_DAC_MUTE_ENABLE`（置 0 回退到 `SYSCTRL=0200` MUTE + 功率级循环，便于 A/B）、
  `FS_DAC_MUTE_MS`（默认 4 ms）、`FS_VOL_FADE_ENABLE / FS_VOL_FADE_STEPS / FS_VOL_FADE_MS`
  （音量渐变，默认 8 步 × 2 ms）。
  日志：`[FS] DACCTRL 222C -> 333C (fade1 mute1)` … `[FS] DACCTRL 333C -> 222C (fade1 mute0)`。
- **延迟解除静音**：主机 `UNMUTE` 之后约 31 ms 就下发 EQ 命令（参考遥控实测）。现在 `unmute`
  不立刻写 `SYSCTRL=0300`：只 capture 主机音量并臂一个 `FS_UNMUTE_HOLD_MS` 倒计时
  （默认 80 ms，主循环 20 ms 一拍），命令仍立即回 `state=3`；倒计时由主循环 `amp_poll()` 走完后再
  `PLAY` + 音量渐入。
  若这 80 ms 内来了 EQ 命令，加载过程直接接管这次解除静音：淡出 → DAC 静音 → 写系数 →
  **再** `PLAY` → 解除 DAC 静音 → 渐入，也就是“修完 EQ 再出声”。`mute` / `sleep` / `init` / `bypass`
  会取消未完成的倒计时。日志：`[FS] unmute deferred: 4 x 20 ms` →（有 EQ）`[FS] EQ done -> PLAY (deferred unmute)`，
  或（无 EQ）`[FS] unmute -> PLAY (deferred)`。
  `amp_poll()` 必须在主循环里调用（两个工程的 `main.c` 已加），换平台时保持 ~20 ms 节奏即可。

主机侧测试源码在 `tests/protocol_host_test.c`（含校验错、未知命令、噪声重同步、多字节发送等用例）：

```bash
gcc -std=c11 -Wall -Wextra -Isrc tests/protocol_host_test.c \
    src/protocol.c src/commands.c src/amp.c -o build/protocol_host_test
./build/protocol_host_test
```

> 当前构建环境没有主机 C 编译器/ARM 模拟器，测试程序未在本机运行；源码已通过交叉编译语法检查，
> 文档中所有命令的校验和已逐条核对。

## 关键实现细节

- 复位后 `SystemInit()` 保持 HICK 8 MHz；`main()` 里再调用 `clock_config()` 应用所选 profile。
- 串口波特率：`baudr.div = round(USARTx_CLK / baud)`，该系列不是 16 倍过采样。
- I2C：`CTRL2` 设置地址（7 位地址左移 1 位）、方向、字节数、自动 STOP，然后 `GENSTART`；
  写等待 `TDIS`、读等待 `RDBF`，结束等待 `STOPF` 并清标志。`i2c2_write_read()` 在发完寄存器地址后
  用 `I2C_GEN_START_READ` 产生重复 START，而不是 STOP+START。`CLKCTRL` 按当前 PCLK1 频率推算约 100 kHz；
  时序要求严格时可用 Artery 的 I2C Timing Configuration 工具重算，并定义 `I2C2_CLKCTRL_OVERRIDE`。
- 中断：全部 IRQ 默认指向 `Default_Handler`（死循环），当前驱动只用轮询，不依赖中断。

## 换芯片 / 换引脚

- 容量不同：改 `DEVICE` 与 `LD_SCRIPT`（x4=16 KB、x6=32 KB、x8=64 KB），RAM 为 9 KB。
- 串口换引脚：查 `cmsis/at32l021_gpio.h` 顶部的 IOMUX 表，改 `uart.c` 里的 port/pin/mux。
- I2C 换引脚：改 `i2c.c` 中 PA0/PA1 的 mux 配置；注意 SCL/SDA 必须开漏 + 外部上拉。
- PDN 换引脚：改 `fs2105se.h` 的 `FS2105SE_PDN_PORT` / `FS2105SE_PDN_PIN`。
- EQ 曲线：覆盖 `src/fs21xx_params_std.h` / `_treble.h` / `_voice.h`（用工具导出，各自独立），见“FS2105SE 功放后端”一节。
- 注意：`uart1_*` 现在就是真实的 USART1（PA9/PA10 调试口），不再映射到 USART2；
  `i2c1_*` 仍映射到 I2C2 驱动。

## 烧录（DAP-Link / ST-Link）

SWD 接线：PA13=SWDIO、PA14=SWCLK、GND 共地；目标板供电由板子自行提供。
DAP-Link 走 `interface/cmsis-dap.cfg`（`swd`），ST-Link 走 `interface/stlink.cfg`（`hla_swd`）。

**重要**：AT32L021 的 Flash 驱动只存在于雅特力 fork 的 OpenOCD 中。
标准版 OpenOCD 会报 `flash driver 'at32l021xx' not found`（本工程默认用
`at32f4xx` 驱动，同样只在该 fork 里）。脚本查找 OpenOCD 的顺序是：

| 顺序 | 来源 | 说明 |
|---|---|---|
| 1 | 环境变量 `OPENOCD` | 最高优先级，可以是绝对路径或命令名 |
| 2 | `tools/artery-openocd/bin-<platform>/` | 仓库内置（已被 `.gitignore` 排除，不会进 git） |
| 3 | `PATH` 里的 `openocd` / `openocd-at32` | 系统安装 |
| 4 | 常见安装位置 | AT32 IDE、`/opt`、`/usr/local`、`AT32IDE_DIR` |
| 5 | **自动下载** | 以上都没有时，拉一次预编译包（约 12.5 MB）解到 `tools/artery-openocd/` |

所以新 clone 下来不需要手工找包：第一次烧录（或 `make openocd`）会自动补齐。
想用现成的 Artery OpenOCD 就设 `OPENOCD`，脚本绝不会覆盖你的选择。

```bat
rem Windows
set OPENOCD=D:\AT32IDE\OpenOCD\bin\openocd.exe
flash\flash_stlink.bat
```
```bash
# Git Bash / Linux / macOS
export OPENOCD=/opt/openocd/bin/openocd
bash flash/flash.sh stlink
```

下载相关开关：

| 变量 / 命令 | 作用 |
|---|---|
| `OPENOCD_NO_DOWNLOAD=1`（或 `OPENOCD_OFFLINE=1`） | 只查找、不下载（CI、离线内网用） |
| `OPENOCD_URL=<zip 地址>` | 换镜像/内网源，默认取 `codeload.github.com/amoxu/tool-openocd-at32` |
| `make openocd` | 立刻把 OpenOCD 准备好（有就用，没有就下载） |
| `python flash/get_openocd.py --check` | 只检查是否就绪，返回码 0/1 |
| `python flash/get_openocd.py --force` | 忽略缓存重新下载（缓存 zip 在 `tools/cache/`） |

> Linux 上下载的预编译版可能需要 `libusb-1.0-0`（`apt install libusb-1.0-0`）；ST-Link 还需要 udev 规则。Windows/macOS 版本是单文件，无需依赖。

工程只有一份 OpenOCD 配置 `flash/at32l021.cfg`：芯片/DAP/Flash 驱动、烧录校验、从 Flash 向量表可靠启动（加载 MSP/PC 后 resume）都在里面。所有烧录脚本统一 `-f flash/at32l021.cfg`，不再区分"目标配置"和"启动配置"两份文件；`tools/artery-openocd/scripts/` 仅提供标准 `interface/*.cfg`。

### 一键脚本

Windows 命令行（双击或 `flash\flash_daplink.bat` / `flash\flash_stlink.bat`）：

```bat
cd flash
flash_daplink.bat
flash_stlink.bat
flash_daplink.bat --erase
flash_stlink.bat --image build\firmware.bin
```

Git Bash / Linux / macOS：

```bash
bash flash/flash.sh daplink
bash flash/flash.sh stlink
bash flash/flash_daplink.sh --erase
IMAGE=build/firmware.bin bash flash/flash.sh stlink
```

可选环境变量：`OPENOCD=/path/to/openocd.exe`（优先使用，不设则自动定位/下载）、
`OPENOCD_NO_DOWNLOAD=1`（禁止下载）、`OPENOCD_URL=<镜像>`、`OPENOCD_SPEED=1800`（kHz）、
`IMAGE=build/firmware.elf`、`AT32IDE_DIR=D:\AT32IDE`、`DRY_RUN=1`（只打印命令不烧录）。
`.bin`/`.hex` 会自动加 `0x08000000` 基地址；`.elf` 按段自动烧写。烧完会校验并复位运行。

### 打包成"一键烧录包"发给别人

```bat
flash\pack_release.bat              :: 编译 + 打包 + 出 zip
flash\pack_release.bat --both       :: 裸机与 RT-Thread 固件放同一个包，烧录时选 1/2
flash\pack_release.bat --no-build   :: 直接用现有 build\ 打包
```

产物是 `dist\AT32L021_FW_<时间>.zip`（约 1.9 MB，24 个文件）。解压后双击 `Flash.bat` 就能升级，
接收方不需要 Python、串口助手或 AT32 IDE：

```
AT32L021_FW_.../  Flash.bat  README.txt  MANIFEST.txt  at32l021.cfg
                  firmware/firmware.bin|.hex|.elf|.sha256
                  tools/openocd.exe + tools/scripts（只留 4 个必需文件）
                  msg/*.txt（中文提示）
```

- 探针 ST-Link / CMSIS-DAP 自动识别：先试 ST-Link，失败自动换 DAP-Link（`--stlink`/`--daplink` 可锁定）。
- 写入即校验（OpenOCD `program ... verify`），并从 Flash 向量表启动；失败会打印日志末尾和排查清单。
- `MANIFEST.txt` 记录 git 提交、固件大小、`build` 时间戳和 sha256，便于确认发出去的是哪一版。
- `Flash.bat` 故意保持纯 ASCII，中文提示放在 `msg\*.txt` 用 `type` 输出：cmd 在 `chcp 65001`
  下解析含中文的批处理行会吞掉下一行的 `echo`（已实测复现），拆开就不会踩这个坑。
- 可选参数：`--name fw_v1.2`、`--no-elf`（更小）、`--keep`（保留解压目录）、`--out <目录>`。

等价的手动命令示例（统一走那一份 cfg，变量在 `-f` 之前用 `-c` 设置）：

```bash
openocd -s tools/artery-openocd/scripts \
        -f interface/cmsis-dap.cfg -c "transport select swd" \
        -c "adapter speed 1800" \
        -c "set image_path build/firmware.elf" \
        -f flash/at32l021.cfg
```

不想烧录、只把已烧好的程序从向量表拉起来：`-f flash/at32l021.cfg`（不设 `image_path`）。
`at32l021.cfg` 还接受 `erase_only=1`、`no_start=1`、`no_shutdown=1`、`FLASH_DRIVER=<name>` 等变量。

也可以通过雅特力 AT-Link Utility / ISP 工具烧写 `build/firmware.hex`。
ST-LINK Utility 通常不认识 AT32，建议统一走上面的 OpenOCD 脚本。
