# AT32L021 裸机工程（arm-none-eabi-gcc，无 Cube / 无 HAL）

一个最小可编译骨架：启动文件 + 链接脚本 + CMSIS 寄存器定义 + USART1/USART2/I2C2 驱动 + 完整时钟配置 + EA038 串口协议（可扩展命令表）+ FS2105SE 功放后端 + 演示程序。USART1（PA9/PA10）专用于 `printf` 调试，USART2（PA2/PA3）专用于 EA038 二进制通信，I2C2（PA0/PA1）控制 FS2105SE，PA5 控制其 PDN/SDZ。
CMSIS 头文件、启动文件和链接脚本来自 Artery 官方 `AT32L021_CMSIS_Driver` / `AT32L021_Firmware_Library`，
应用代码直接读写寄存器，不链接任何厂商 HAL/SPL 源文件。

## 目录

```
cmsis/   官方 CMSIS 内核头、AT32L021 寄存器头、启动文件（system_at32l021.c 已裁剪为无 SPL 依赖）
linker/  官方 Flash 链接脚本 x4/x6/x8
src/     main.c、clock.c/h、uart.c/h、i2c.c/h、protocol.c/h、commands.c/h、amp.c/h、fs2105se.c/h、board.h、syscalls.c
tests/   protocol_host_test.c（主机侧协议测试）
.github/ workflows/build.yml（GitHub Actions 自动编译）
build/   编译产物（elf / bin / hex，已被 .gitignore 忽略）
```

## 编译

```bash
make                      # 需要 GNU make
# 或者（本机未装 make 时）
bash build.sh             # 默认 AT32L021x8 / 64 KB Flash
bash build.sh x6          # 32 KB Flash
```

也可以直接用 Makefile 的参数切换型号：

```bash
make DEVICE=AT32L021K6T7 LD_SCRIPT=linker/AT32L021x6_FLASH.ld
```

本机已验证：`arm-none-eabi-gcc 4.9.3`，输出约 `text 12380 B / data 132 B / bss 1628 B`，
`build/firmware.bin` 约 12.7 KB（含 5 组 EQ 系数表与 DEVID 读取）。

## GitHub Actions 自动编译

`.github/workflows/build.yml` 已配置好，把本目录作为仓库推送到 GitHub 即可生效：

- **触发方式**：`push`、`pull_request`，以及 Actions 页面上的手动「Run workflow」。
- **编译矩阵**：x4 / x6 / x8 三种容量并行构建；Ubuntu runner 通过 apt 安装 `gcc-arm-none-eabi` 等工具链，调用 `bash build.sh <容量>`，无需联网下载其他依赖。
- **协议测试**：另一个 job 在主机 gcc 下编译并运行 `tests/protocol_host_test.c`，覆盖帧解析、校验错、未知命令、噪声重同步、多字节发送等用例。
- **固件产物**：三种容量各打包为一个 `firmware-x<容量>-flash.zip` 上传为 Artifacts（保留 30 天），在对应 Actions 运行页面下载。
- **产物包内容**：`firmware.elf/.bin/.hex` + `FLASH.md`（烧录说明）+ `flash/`（DAP-Link/ST-Link 烧录脚本、OpenOCD 目标配置），下载解压后即可直接烧录，无需回到源码仓库。
- **打 Tag 发布**：推送 `v1.0` 这类 tag 时，编译和测试通过后自动创建 Release，并把三种容量的 zip 产物包作为附件上传。
- 重复 push 同一分支时，旧的运行会被 `concurrency` 自动取消，只保留最新一次。

需要在 README 顶部加状态徽章时，把 `<owner>/<repo>` 换成你的仓库路径并插入这行：

`[![Build Firmware](https://github.com/muyongming/32L021X/actions/workflows/build.yml/badge.svg)](https://github.com/muyongming/32L021X/actions/workflows/build.yml)`

## Gitee Go 自动编译

`.workflow/MasterPipeline.yml` 是 Gitee Go 流水线配置。在 Gitee 仓库的「服务 → Gitee Go」开通后（个人账号有免费构建时长），推送即自动编译：

- **触发**：push 到 `main`。
- **构建**：`build@gcc` 插件基于 Ubuntu 20.04，在命令中安装 `gcc-arm-none-eabi`、newlib-nano 与 `zip`；先用主机 gcc 运行 `tests/protocol_host_test.c`，再依次编译 x4 / x6 / x8 三种容量。
- **产物包**：每个容量目录含 `firmware.elf/.bin/.hex` + `FLASH.md` + `flash/`（烧录脚本与 OpenOCD 配置），并额外生成 `at32l021-<容量>-flash.zip`，开箱即可烧录。
- **制品**：`publish@general_artifacts` 把整个 `artifacts/`（三个目录 + 三个 zip）上传到默认制品库 `at32l021-firmware`，可在 Gitee Go「发布记录」下载。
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
| `CLOCK_PROFILE_HICK8`（默认） | HICK 8 MHz | 8 MHz | 8 MHz | 8 MHz | 复位后安全配置，无需外部晶振 |
| `CLOCK_PROFILE_HICK48` | HICK×6 = 48 MHz | 48 MHz | 6 MHz | 48 MHz | 自动设置 LDO 1.2 V + Flash 1WS |
| `CLOCK_PROFILE_PLL_HICK48` | PLL(HICK/2×12) = 48 MHz | 48 MHz | 6 MHz | 48 MHz | 无需外部晶振 |
| `CLOCK_PROFILE_HEXT8` | HEXT 8 MHz | 8 MHz | 8 MHz | 8 MHz | 需板载 8 MHz 晶振 |
| `CLOCK_PROFILE_PLL_HEXT80` | PLL(HEXT×10) = 80 MHz | 80 MHz | 5 MHz | 80 MHz | 需外部晶振，LDO 1.2 V + Flash 2WS |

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
I2C2 的 `CLKCTRL` 按当前 APB1 频率生成，因此切换时钟 Profile 后不需要手改驱动参数。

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
| 0x20 | BYPASS 测试 | `AA 55 20 01 00 21` | `FF 55 20 01 00 21` |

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
- **PDN/SDZ**：PA5 推挽输出，低电平关机并复位。上电流程：PDN 拉高 → 延时 ≥10 ms →
  I2C 软复位 → 加载 EQ 系数 → `SYSCTRL=0x0300`（Play）。休眠流程：`SYSCTRL=0x0000` →
  延时 30 ms → PDN 拉低；下一次 Unmute/Init 会自动重新初始化。
- **EA038 命令映射**：Mute=`SYSCTRL=0x0200`，Unmute=`0x0300`，Init=完整初始化，
  Sleep=Power Down + PDN 低。BYPASS 在 FS2105SE 上没有模拟直通路径，这里实现为数字旁路
  （GDSPEN=0，关闭 DSP/EQ），不是真正的模拟 BYPASS。
- **EQ 系数（重要）**：数据手册没有给出 5 种 EQ 模式的预设系数。代码提供 5 组弱符号系数表，
  默认是 15 段平坦（单位 biquad）系数；要得到实际低音/高音/人声/柔和曲线，请用傅里叶的
  EQ 生成工具导出系数，在板级文件里重定义 `fs2105se_eq_bass[]` 等数组即可，驱动代码不用改。
  当前假设格式为 Q31、每段 5 个系数 `b0,b1,b2,a1,a2`。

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
- EQ 曲线：重定义 `fs2105se_eq_*[]` 弱符号数组，系数格式说明见“FS2105SE 功放后端”一节。
- 注意：`uart1_*` 现在就是真实的 USART1（PA9/PA10 调试口），不再映射到 USART2；
  `i2c1_*` 仍映射到 I2C2 驱动。

## 烧录（DAP-Link / ST-Link）

SWD 接线：PA13=SWDIO、PA14=SWCLK、GND 共地；目标板供电由板子自行提供。
DAP-Link 走 `interface/cmsis-dap.cfg`（`swd`），ST-Link 走 `interface/stlink.cfg`（`hla_swd`）。

**重要**：AT32L021 的 Flash 驱动 `at32l021xx` 只存在于雅特力 fork 的 OpenOCD 中。
标准版 OpenOCD 会报 `flash driver 'at32l021xx' not found`。可使用：

- 安装 AT32 IDE（自带 OpenOCD，含 AT32L021 支持），或
- 使用 `ArteryTek/openocd` / `amoxu/openocd(at32-dev)` 编译或下载预编译版，或
- 设置 `OPENOCD` 指向上述 `openocd.exe`。

工程已自带目标配置 `flash/openocd/at32l021xx.cfg`（基于官方配置修正了 Flash 驱动名）。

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

可选环境变量：`OPENOCD=/path/to/openocd.exe`、`OPENOCD_SPEED=1800`（kHz）、
`IMAGE=build/firmware.elf`、`AT32IDE_DIR=D:\AT32IDE`、`DRY_RUN=1`（只打印命令不烧录）。
`.bin`/`.hex` 会自动加 `0x08000000` 基地址；`.elf` 按段自动烧写。烧完会校验并复位运行。

等价的手动命令示例：

```bash
openocd -f interface/cmsis-dap.cfg -c "transport select swd" \
        -f flash/openocd/at32l021xx.cfg -c "adapter speed 1800" \
        -c "program build/firmware.elf verify reset exit"
```

也可以通过雅特力 AT-Link Utility / ISP 工具烧写 `build/firmware.hex`。
ST-LINK Utility 通常不认识 AT32，建议统一走上面的 OpenOCD 脚本。
