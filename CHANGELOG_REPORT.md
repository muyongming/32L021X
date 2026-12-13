# AT32L021 EA038 工程改动报告

> 生成日期：2026-12-12
> 工程目录：`D:/AI/WorkBuddy/2026-12-02-23-41-37/at32l021-baremetal-new`
> 当前状态：RT-Thread Nano v4.1.1 已移植，两种构建方式零警告零错误

---

## 1. 工程概况

| 项目 | 内容 |
| --- | --- |
| 目标芯片 | AT32L021C8T7（Cortex-M0+，64KB Flash / 8KB SRAM） |
| 工具链 | arm-none-eabi-gcc（裸机/Cube-less，不链接厂商 HAL/SPL） |
| 调试口 | USART1（PA9/PA10），115200，printf 与 RT-Thread console 共用 |
| 协议口 | USART2（PA2/PA3），115200，中断接收 + RX 镜像到调试口 |
| I2C | I2C2（PA0=SCL / PA1=SDA），100kHz，功放控制 |
| 功放 | FS2105SE（7 位地址 0x68，DEVID 默认 0x2019），PDN=PA5 |
| RTOS | RT-Thread Nano v4.1.1（默认启用，`USE_RTTHREAD=0` 可切裸机） |
| 仓库 | GitHub `https://github.com/muyongming/32L021X`；Gitee `https://gitee.com/muyongming/32l021x` |

最终固件：`text 27548 / data 264 / bss 5488`（合计 33300 字节，8KB SRAM 占用约 70%）。

---

## 2. 改动历程

### 阶段一：裸机工程从零搭建
- 建立 arm-none-eabi-gcc 工程，引入官方 CMSIS、startup 汇编、linker 脚本（x4/x6/x8 三档密度）。
- 寄存器直驱实现系统时钟配置（HICK8 8MHz）、USART、I2C 驱动。
- 提供 `build.sh`（无 make 环境兜底）与 `Makefile` 两条构建路径。

### 阶段二：EA038 通信协议
- 按 `EA038串口通信协议需求文档_V02.pdf` 实现状态机：
  - 请求帧 `AA 55 CMD LEN DATA SUM`，应答帧 `FF 55 ID LEN DATA SUM`。
  - 校验为 `ID+LEN+DATA` 低 8 位。
- 命令表模式（可扩展）：`PROTO_CMD_ENTRY(CMD, minLen, maxLen, handler)`。
- 覆盖命令 0x01/0x02、0x03~0x07、0x10、0x13、0x20，保留旧文档别名。
- transport 层弱函数设计，默认走 USART2，便于替换。

### 阶段三：功放驱动与 preset
- 功放换为 FS2105SE：7 位地址 0x68，16 位寄存器写 `REG,MSB,LSB`，PDN 由 PA5 控制。
- 抽象 `amp_ops_t`（mute/set_eq/sleep/bypass/init），支持替换功放后端。
- 官方工具导出头文件 `src/fs21xx_params_preset0_dev0.h` 原样引入：25 个寄存器 + 左右声道各 308 个 32-bit RAM 字。用户后续可直接替换该文件。
- `fs2105se_preset.c` 负责寄存器表 + DACEQ CRAM 下载。

### 阶段四：调试 CLI 与串口互联
- 调试串口命令表（可扩展，最多 8 个自定义命令）：
  `help/status/tx/rxcmd/send/mute/unmute/sleep/init/bypass/amp/i2c/i2cw/i2cstat/verify/mirror`。
- 支持从调试口转发 HEX 到协议口、注入协议帧、读写 I2C、控制功放。
- USART1/USART2 均改为中断环形接收；USART2 收到数据即在调试口以 `[EA038 RX]` / `[EA038 TX]` 逐帧 HEX 镜像。
- 增加编译时间打印（`__DATE__`/`__TIME__`），避免烧错固件。

### 阶段五：烧录脚本与 CI
- DAP-Link / ST-Link 烧录脚本：`flash.sh/.bat`、快捷入口、OpenOCD 配置。
- 关键修复：AT32L021 复位后部分板子停在 ROM bootloader，普通 `reset run` 无效。改为从 `0x08000000`（MSP）/ `0x08000004`（复位向量）加载后 resume。
- `make run`：下载后打开交互串口，默认自动检测第一个可用 COM 口（`run_console.py`）。
- 一键自检脚本 `debug_run.py`：烧录、复位、抓日志、逐项校验。
- CI：GitHub Actions + Gitee Go 流水线自动编译，产物含烧录脚本与说明并打包 7z。

### 阶段六：硬件验证与问题定位
- 实测 DEVID=0x2019，官方 preset 写入 `WR=1873 errors=0`，启动自检一度 16/16 PASS。
- 纠正 CRAM 读回误判：`DACEQRL/RH` 读回恒 0，不可靠，判定改为 DEVID 正确 + I2C 写零错误，CRAM 读回仅作参考。
- 定位"初始化后无声"根因：并非静音或音量配置，而是缺少 I2S 的 BCLK/LRCLK/DIN 音频输入。早期从 preset 位域反推的 I2S 口径（16 bit / BCLK 1.536MHz）后经 FAE 驱动证实有误，已修正为 **48kHz / Philips I2S / 32 bit slot × 2ch / BCLK 3.072MHz**（详见 `FS2105SE_FAE对比报告.md` 与阶段十二）。
- 修复 SWD 连接、COM 口占用、脚本找不到 bundled OpenOCD 等一系列问题。

### 阶段七：cfg 合并整理
- 原来 flash 下有两份 cfg：`flash/openocd/at32l021xx.cfg`（芯片/Flash 驱动）、`flash/at32l021_run.cfg`（启动脚本），且各脚本还内联了启动序列，职责混乱。
- 合并为唯一 `flash/at32l021.cfg`，通过 `-c` 变量控制行为：

  | 变量 | 作用 |
  | --- | --- |
  | `image_path` | 设置则烧录+校验；不设则只重启已烧固件 |
  | `erase_only=1` | 只擦除 |
  | `no_start=1` / `no_shutdown=1` | 不启动 / 保持 OpenOCD 不退出 |
  | `FLASH_DRIVER` | 覆盖驱动名（默认 bundled 验证过的 `at32f4xx`） |

- 7 个脚本（`.sh/.bat/.py`）全部改为向唯一 cfg 传变量，删除各自内联逻辑；旧的两份 cfg 已删除。
- 解析验证时抓到并修复一个 Tcl bug：`echo "[at32l021]..."` 里的方括号被 Tcl 当命令替换，改为 `echo "AT32L021:..."`。

### 阶段八：功放寄存器调试打印
- `fs2105se.c` 新增 `FS_REG_DEBUG`（默认开）：寄存器读写经包装函数逐笔打印，带寄存器名和值。
- 原来 11 处 `(void)` 静默忽略的寄存器写改为 `fs_wr_checked()`，失败必报警（不受开关影响）。
- `fs2105se_preset.c` 的 CRAM 批量写成功时汇总、失败时精确定位（通道/索引/地址/失败阶段）。

### 阶段九：代码迁移到新目录
- 从 `at32l021-baremetal` 完整拷贝到 `at32l021-baremetal-new`（含源码、tools、build、.git、CI）。
- 验证新旧源码逐文件一致、脚本无硬编码旧目录名、新目录可独立编译。原目录保留作备份。

### 阶段十：RT-Thread Nano v4.1.1 移植
- 源码：官方 v4.1.1 的 `src/`（17 个内核文件）、`include/`、`libcpu/arm/cortex-m0/` 原样拷入 `third_party/rtthread-nano/`，只用 GCC 版汇编。
- 板级适配（新增 2 个文件）：
  - `src/rtconfig.h`：8 优先级、1000Hz tick、主线程栈 512B；启用静态 2KB 堆；不开 FinSH/设备框架/软定时器。因 `rt_show_version()` 无条件调用 `rt_kprintf()`，保留 `RT_USING_CONSOLE`。
  - `src/rt_board.c`：SysTick 提供 tick、静态堆初始化、console 走 USART1。**关键修复**：`rt_show_version()` 早于 main 里 `uart1_init()` 运行，直接发字符会卡死在未初始化 USART1 的死等发送上，故在 `uart.c` 导出 `uart1_initialized` 标志，未就绪时丢弃字符。
- 启动改造：`startup_at32l021.s` 的 `bl main` → `bl entry`；`build.sh`/`Makefile` 加入 Nano 源文件、include 路径、`-e entry`；第三方源码警告在编译参数里屏蔽，不改官方代码。
- 采用 `RT_USING_USER_MAIN` 模式：现有 `main()` 原封不动成为 RTOS 主线程，全部业务代码零改动。
- 向量表已核对：SysTick/PendSV/HardFault 均正确指向 Nano 实现。
- 注：`USE_RTTHREAD=0` 切回裸机时需手动把 startup 改回 `bl main`。

### 阶段十一：打印信息精简
- 原则：保留编译时间、失败/PASS-FAIL 诊断、串口收发帧；删除与寄存器行重复的语义成功行；连续多条汇总成一条；前缀统一缩短。
- `fs2105se.c`（19→10 处）：前缀 `[FS2105SE]`→`[FS]`，寄存器行压缩为 `[FS] W SYSCTRL=0300 OK`；删除 mute/unmute/sleep/bypass/EQ/soft-reset 成功提示，失败信息保留并带错误码。
- `fs2105se_preset.c`（16→11 处）：verify 里 10 行逐点 CRAM 读回 → 1 行汇总 `CRAM ref: 0/10 match, 0 read err`。
- `i2c.c`（10→5 处）：初始化 5 行过程打印 → 1 行 `PA0=SCL PA1=SDA ready ...`；stats 去掉次要字段。
- `main.c`（11→8 处）：6 行启动横幅 → 3 行紧凑格式；编译时间行为 `build: ...`。
- `debug_cli.c`：命令回显与 help 文案缩短，用法保持可读。
- 同步更新 `flash/debug_run.py` 自检（16 项→10 项）与 `flash/README.md` 日志示例，避免误报 FAIL。
- 固件 text 从 29928 降至 27548（省约 2.4KB）。

### 阶段十二：按 FAE 参考驱动修复功放初始化（2026-12-12）
- 收到 FAE 提供 `fs21xx_drv_20260910.zip`（`fs210x.c/.h` + preset 头文件），完成逐项对比，报告见 `FS2105SE_FAE对比报告.md`。
- 结论：preset 数据（26 寄存器 + 左右各 308 RAM 字）与 FAE 完全一致，差异只在初始化流程与 I2S 口径。
- **补齐 ACCKEY 解锁**：`fs2105se_preset.c` 按 FAE `fs210x_write_ram()` 加入 Hi-Z → 30ms → `ACCKEY(0x0B)=0x0091` → 写 L/R CRAM → 恢复 DACEQA → `ACCKEY=0x0000` → POWERDOWN → 30ms 序列；失败路径也会执行上锁/断电收尾。这是 CRAM 读回恒 0 的根因修复。
- **补模式切换与延时**：控制层软复位后 1ms→10ms，进 PLAY / mute / unmute 后补 30ms 稳定延时；`preset_reload()` 结束在 POWERDOWN 后显式回到 PLAY，避免 EQ 切换后无声。
- **verify 读回临时解锁**：CRAM 采样期间打开 ACCKEY，使读回值反映真实系数。
- **修正 I2S 口径**：`flash/README.md` 的对接口径由 1.536MHz/16bit 改为 FAE 确认的 **3.072MHz / 32 bit slot × 2ch**。

### 阶段十三：探针实测 I2C 错误排查与修复（2026-12-13）
- 连上 ST-Link 后执行 `make run`（含烧录 + 向量表启动 + 自检），**烧录每次均 `Verified OK`**，但 I2C 确实报错：preset 第 3 项 `reg[2]=0x34` ACKFAIL，随后连锁 TIMEOUT、verify FAIL，并曾在打印过程中触发 `hard fault on thread: main`（PC 定位到 `uart_send_char`）。
- **根因**：① 寄存器/CRAM 连续写缺少传输间间隔（旧版靠每笔调试 printf 天然提供约 2.6ms 间隔，打印精简后只剩约 100us）；② I2C 失败后无总线级恢复，从机拉住 SCL/SDA 使后续传输永远 TIMEOUT（故障时 `STS=0x00000001`，仅 TDBE 置位）；③ `FS21XX_REG_TAB_LENGTH_*` 宏为 25 而数组实为 26 项，漏写最后一条 `ACCKEY=0`；④ main 线程 512B 栈偏小，printf 溢出易引发硬故障。
- **修复**：`i2c.c` 新增 `i2c2_bus_recover()`（切 GPIO 开漏打 9 个 SCL 脉冲 + STOP + CRM 外设复位）、`i2c2_bus_settle()`（约 1ms 间隔）、寄存器读写 3 次重试 + 失败时打印 `STS` 便于定位；`fs2105se_preset.c` 表长改用 `sizeof` 并在寄存器表写间加 1ms；`rtconfig.h` 主线程栈 512→1024、`rt_board.c` 堆 2KB→3KB。
- **构建可复现的 A/B 开关**：`startup_at32l021.s` 用 `.ifdef USE_RTTHREAD` 自动选 `bl entry` / `bl main`，Makefile / build.sh 传 `-Wa,--defsym,USE_RTTHREAD=1`，`USE_RTTHREAD=0` 不再需要手改汇编。
- **采集链路修正**：`run_console.py` 脚本模式不再与后台转发线程抢串口，新增启动日志排空；Makefile 增加 `RUN_ARGS` 透传，支持 `make run RUN_ARGS="--cmd status --cmd i2cstat --cmd verify --wait 6"` 一键自检。
- **排除 RT-Thread**：分别用 `USE_RTTHREAD=0`（纯裸机）与 `USE_RTTHREAD=1`（Nano）烧录同一块板，修复前两者均报同类 ACKFAIL/TIMEOUT；修复后两者均得到 `WR=1879 err=0`、`CRAM 10/10`、`VERIFY PASS`、`state=3`。另用旧目录 `at32l021-baremetal`（原始裸机、从未加入 RT-Thread）验证，同样在 `reg[2] 0x34` ACKFAIL 后连锁 TIMEOUT。**结论：I2C 错误与 RT-Thread 无关。**

### 阶段十四：新调音参数（normal 模式）+ 协议链路丢包诊断（2026-12-13）
- **新 preset 导入**：按 FAE 工具重新导出的 `fs21xx_params_preset0_dev0.h`（`2026_12_12_15:30`）替换旧表（`2026_12_11_22:25`，旧文件保留为 `.bak_20261211`）。寄存器表 26 项、RAM 长度 308/声道均未变，**只有 3 个系数被改**，左右声道各一份：
  | CRAM 地址 | 旧值 (hi/lo) | 新值 (hi/lo) | 说明 |
  | --- | --- | --- | --- |
  | `0x0CE` / `0x2CE` | `0040/0000` | `0078/8DB5` | biquad 首系数（原为 1.0 直通，现为实际滤波曲线）|
  | `0x123` / `0x323` | `0000/0A5F` | `0000/0B20` | 同组系数 |
  | `0x124` / `0x324` | `0000/091F` | `0000/0800` | 同组系数 |
- **normal 模式的落地方式**：这份表就是 init 后进入 PLAY 的默认配置——`fs2105se_init()` 下载寄存器表 + L/R CRAM → `fs_i2s_setup()` 重写 PLL1/2/3 与 `I2SCTRL[15:12]=48kHz` → `SYSCTRL=PLAY(0300h)`，其中 `DSPCFG(40h)=8800h`（GDSPEN=1）、`DSPCTRL(41h)=113Fh`（DSPEN/WEQEN/EQEN 全开），即 DSP 正常工作的 normal 模式；BYPASS 测试模式退出时也会 `preset_reload()` 回到同一份配置。
- **CRAM 读回结论（重要）**：读回端口在本片实测**恒返回系数第 0 字**（`0000h/2019h`），与 `DACEQA` 写入值无关——已用 `DACEQA=00CEh`、CAM 突发位、关 DSP(`DSPCTRL=0`)、`SYSCTRL=POWER_DOWN` 四种条件验证。因此 `verify` 的 CRAM 采样与新增的 `0CE/123/124` 定点比对改为**提示性（info）**，不再参与 PASS/FAIL；自检判定仍以 `DEVID=0x2019` + I2C 零错误（`WR=1269 err=0`）为准，配置是否生效看启动行 `[FS] preset 2026_12_12_15:30`。
- **协议串口丢包排查**：新增链路统计 `proto_stats_t`（`rx/ok/tx` 帧数、`sum/len/cmd/hdl` 错误、`ovf/ore` 丢字节），由 `proto` 命令输出；帧被拒时按类型各打一行精简错误（`[EA038] SUM ERR id=01 n=1`），同一轮的重复错误合并为一条并在 `n=` 累计。
- **修复一个真实丢包源**：原 `USART2_IRQHandler()` 内直接做 HEX 镜像打印，单字节最坏阻塞 USART1 约 1.1ms（13 字符帧前缀），相当于 115200 下 10 个以上字节时间，主机连续发送必然 ROERR 溢出。镜像已移到 `proto_poll()`（主循环）执行，ISR 只入队；`UART2_RX_BUF_SIZE` 128→256（约 22ms 缓冲），并新增硬件溢出计数 `uart2_rx_hw_overrun()`。
- **实测**（ST-Link + COM6，两套代码均验证）：
  ```
  [FS] preset 2026_12_12_15:30: regs=26 ram=308/ch
  [VERIFY] I2C WR=1287 RD=0 err=0 / result: PASS (0 fail)
  [EA038] SUM ERR id=01 n=1        ← 故意注入校验错误的帧
  [PROTO] rx=2 ok=1 tx=1
  [PROTO] err sum=1 len=1 cmd=0 hdl=0
  [PROTO] drop ovf=0 ore=0
  ```

### 阶段十五：I2C SCL 速率可配置（100 kHz～1 MHz）（2026-12-13）
- **可配置入口**：
  - 编译期 `src/i2c.h` 的 `I2C2_SPEED_HZ`（默认 `400000`），也支持 `-DI2C2_SPEED_HZ=1000000`；
  - 运行期新增 CLI `i2cspeed`（不带参数打印当前值），接受 `400k` / `1M` / `1000000` / `0x61A80`；
  - 驱动接口 `i2c2_set_speed(hz)` / `i2c2_get_speed()` / `i2c2_clkctrl_get()`。
- **CLKCTRL 计算**：`SCLx = round(PCLK1 / (2 * f_scl)) - (SCLD + 1)`，`SCLD` 固定 3（tHD;DAT = 4 PCLK = 83 ns，100k/400k/1M 均合规）。对 48 MHz PCLK1：100k→`0030ECEC`、400k→`00303838`、1M→`00301414`。
- **关键发现（PCLK1 限制）**：I2C2 在本片上**没有独立时钟源**（`CRM->piclks_bit` 只有 `i2c1sel`），只能用 PCLK1；SCL 半周期最少 5 个 PCLK1 周期，所以 1 MHz 要求 PCLK1 ≥ 10 MHz。原默认 `CLOCK_PROFILE_HICK8` 下 PCLK1 = 8 MHz，实测最高只能到 **800 kHz**。
- **时钟调整**：`main.c` 默认 profile 改为 `CLOCK_PROFILE_PLL_HICK48`（HICK/2 ×12 = 48 MHz，无需晶振）；`CLOCK_PROFILE_HICK48` / `PLL_HICK48` 的 APB1 分频由 `/8` 改为 `/1`，即 SCLK = HCLK = APB1 = 48 MHz。UART 波特率、`board_delay_ms()` 均按实际时钟自适应，无需改参数。
- **延时缩放**：`i2c2_bus_settle()`（原固定 2000 次 ≈ 1 ms @8 MHz）与 `i2c2_bit_delay()`（原 20 次 ≈ 10 µs）改为按 `system_core_clock` 计算循环数，48 MHz 下分别为 12000 / 120，**保持同样的时间间隔**，避免提速后因间隔变短重现 NACK。
- **请求值夹取与真实回报**：目标速率夹到 100 kHz～1 MHz，并受 8 位 SCLL/SCLH 下限约束；`i2c2_get_speed()` 返回**分频器实际产生的速率**，所以 8 MHz PCLK1 下请求 1 MHz 会显示 `800kHz`，不会虚报。
- **构建修复**：Makefile 增加 `-MMD -MP` + `-include $(OBJS:.o=.d)`（两套目录），改 `i2c.h` 等头文件后会自动重编依赖它的 .o；此前只改 .h 不会重编，直接导致"改了默认值却仍按 1 MHz 跑"的假象。
- **自检脚本同步**：`flash/debug_run.py` 的启动标记更新为当前精简日志（`build: ` / `CLKCTRL=` / `[FS] preset 20` / `SYSCTRL=0300 OK` 等 11 项），并修掉 `datetime` 局部 import 导致的 `module 'datetime' has no attribute 'now'`。
- **实测**（ST-Link + COM6，裸机与 RT-Thread 两套固件）：
  ```
  [CLI] i2c2 400kHz CLKCTRL=00383838    ← 默认
  [CLI] R 68:03=2019
  [CLI] i2c2 1000kHz CLKCTRL=00301414   ← i2cspeed 1M
  [CLI] R 68:03=2019
  [FS] preset 2026_12_12_15:30: regs=26 ram=308/ch
  [VERIFY] I2C WR=1306 RD=0 err=0 / result: PASS (0 fail)
  ```
  1 MHz 下 1269 次寄存器/系数写入 + 全量 verify 依然 `err=0`；`debug_run.py` 自检 11/11 PASS。

### 阶段十六：三种音效拆成三套独立参数表（2026-12-13）
- **问题**：主机用 `0x03 EQ_STD` / `0x05 EQ_TREBLE` / `0x06 EQ_VOICE` 切三种音效（SuperCom 实测日志已确认命令与回包），但固件只有一份 FS-Techno 导出，`fs_set_eq()` 对任何模式都调用同一个 `preset_reload()`，所以三种音效听感完全相同，且每次切换都要 3.9 s。
- **参数表拆分**：原 `fs21xx_params_preset0_dev0.h` 复制成三份，各自独立编译：
  `src/fs21xx_params_std.h` / `fs21xx_params_treble.h` / `fs21xx_params_voice.h`。
  原文件保留为参考副本并加「不再参与编译」注释。三份目前内容相同，**逐份用工具覆盖即可得到不同音效，C 代码无需改动**。
- **新增选择层**：
  - `src/fs_preset_set.h/.c`：`fs_preset_set_t` 描述符 + `fs_preset_for_eq()`（0x05→TREBLE、0x06→VOICE，0x03/0x04/0x07→STD）+ `fs_preset_same()`（逐字比较两份表）。
  - `src/fs_preset_std.c` / `_treble.c` / `_voice.c`：每份表一个编译单元。因为导出头里的数组是 `const static` 且符号名都叫 `reg_params_tab_preset0_dev0`，只能一表一 TU，否则重名冲突。
  - 导出头的结构声明被 `FS21XX_PARAMS_GLOBAL_DEF` 宏包住（宏里还带 `FS21XX_RAM_TAB_LENGTH_*`），所以描述文件必须先包含导出头、再包含 `fs_preset_set.h`。
- **加载器改为运行时选择**：`fs2105se_preset.c` 由编译期别名（`FS_PRESET_REG_TAB` 等）改为 `static const fs_preset_set_t *cur`，寄存器表/CRAM/地址/基址/长度全部取自 `cur`，硬件时序完全不变。
- **免重复下载**：`fs2105se_preset_apply_eq()` 先 `fs_preset_same(cur, 目标)`，相同则直接返回（三份表暂时一致 → 切换 0 次写入），不同则走完整重载。`cur_loaded` 标记防止"从没成功加载过"时误判。
- **可观测性**：启动行改 `[FS] preset STD 2026_12_12_15:30: ...`（带音效名）；跳过时打印 `[FS] EQ VOICE same as STD, no reload`；`status` 增加 `eq=TREBLE` 字段；CLI 支持 `amp eq std|treble|voice` 本地切换。
- **实测**（ST-Link + COM6，两套固件）：
  ```
  [FS] preset STD 2026_12_12_15:30: regs=26 ram=308/ch
  [FS] EQ VOICE same as STD, no reload      ← 0x06 立即回包，不再等 3.9 s
  [EA038 TX] EQ_VOICE  OK: FF 55 06 01 00 07
  [FS] EQ TREBLE same as STD, no reload     ← 0x05
  [CLI] clk 48000000/48000000/48000000 state=8 devid=2019 i2c=400kHz eq=TREBLE
  ```
  **差异路径也验证过**：临时改 VOICE 表 1 个字后烧录，`0x06` 触发完整重载（`registers done(26)` + L/R `CRAM done(308)`、`[FS] preset VOICE ...`），切回 `0x03` 又重载 STD，`verify` `WR=3846 RD=0 err=0`、PASS；改动已还原（三份表 MD5 一致）。
- **资源**：三套表全在 Flash（`const`），裸机 text 23424→29072、bss 不变；RT-Thread text 30492→36140、bss 6688。两套固件零警告。
- **自检/文档**：`flash/debug_run.py` 的 preset 标记改为 `[FS] preset `（原 `preset 20` 已不匹配新格式），11/11 PASS；README、flash/README、本报告同步。

### 阶段十七：三份音效表落位 + 一键转换脚本（2026-12-13）
- **文件落地**：三份 FS-Techno 导出按文件名后缀落位，两个工程一致（MD5：STD `b1bae63a`、TREBLE `33a5cf0d`、VOICE `8d47fa70`）：

  | 音效 | 参数文件 | 导出时间 | 结构 |
  | --- | --- | --- | --- |
  | STD | `src/fs21xx_params_std.h` | `2026_12_12_15:30` | 26 regs / 308+308 words |
  | TREBLE | `src/fs21xx_params_treble.h` | `2026_12_11_22:25` | 同上 |
  | VOICE | `src/fs21xx_params_voice.h` | `2026_12_13_11:37` | 同上 |

  三份都含 `ACCKEY(0x0B)=0x0091`，符号名仍是 `reg_params_tab_preset0_dev0` / `ram_params_tab_*_preset0_dev0`，C 代码无需改动。
- **注意（上次的对应关系是错位的）**：上一轮手动替换时把 `2026_12_13_11:37` 那份放进了 STD、把 `2026_12_12` 那份放进了 TREBLE，与导出的文件名后缀不一致；本轮已按 `src/eq_conf/` 里的文件名更正（今天这份是 VOICE）。启动行现在分别打印 `STD 2026_12_12_15:30` / `TREBLE 2026_12_11_22:25` / `VOICE 2026_12_13_11:37`。
- **顺带修复**：上一轮替换时 `src/fs_preset_std.c` / `_treble.c` / `_voice.c` 三个描述符 TU 被误删（Makefile 仍引用 → 编译中断），已恢复；早期遗留的 `src/fs_preset_std.h` / `_treble.h` / `_voice.h`（与 `fs21xx_params_*.h` 内容相同的重复导出头、无任何引用）移入 `src/bak/dup_headers_20261213/`。
- **数据核对**（逐字比对，32 位合成后比较，含左右声道）：
  | 对比 | 寄存器表 | RAM 差异 | 结论 |
  | --- | --- | --- | --- |
  | STD vs TREBLE | 0 / 26 | 3 / 308（仅 `0x0CE`、`0x123`、`0x124` 元数据字） | EQ 段相同，听感一致 |
  | STD vs VOICE | 0 / 26 | 31 / 308（`0x007`、`0x00A`~`0x042` 共 30 个 EQ 参数 + `0x0CE`） | 独立曲线 |
  即 TREBLE 仍是原始默认曲线，三种音效目前只有两种听感，TREBLE 重调后再覆盖即可。
- **一键转换脚本**（新增，两工程各一份）：
  - `convert_eq.py` + `convert_eq.bat`（双击运行）：扫描 `src/eq_conf/*.h` → 按文件名关键词（std/treble/voice）或交互/`mapping.txt` 识别音效 → 校验（26 寄存器、ACCKEY、RAM 字数与长度宏一致、DEV_ADD、时间戳宏）→ 符号名归一化（把 `presetN_devM` 统一成描述符认识的固定名，工具换了 preset/dev 索引也不用改 C）→ 旧表备份到 `src/bak/eq_<时间>/` → 写入本工程与同级另一个工程 → 检查三表是否仍有重复曲线 → 自动 `make`。
  - 只放一份就只更新一种音效，其余保持不动；`--dry-run` / `--list` / `--no-build` / `--no-backup` / `--map 文件名=STD` 可选。
  - 两工程互相同步：任一目录双击都会写两边；本工程 `src/eq_conf` 为空时自动借用另一工程的目录。
- **实测**：脚本落盘后两套固件零警告编译（裸机 text 29108；RT-Thread text 36176 / data 272 / bss 6688），裸机已重烧并 `Verified OK`。CLI 切换验证过完整重载路径（`amp eq std|treble|voice` 各自打印本表时间戳，`WR=1269 RD=0 err=0`）。

---

### 阶段十八：EQ 切换改成「只写差异 + 数据口免等待」（2026-12-13）
> 阶段十九实测：本板上「数据口免等待」会 NACK（err=63、state→0），`FS_CRAM_STREAM_FAST` 已改为默认 0；
> 保留下来的收益是「只写差异」+ 可调间隔，实测 165~322 ms。
- **耗时构成**：一次切换原本 = 26 个控制寄存器（每个前 1 ms 停顿）+ 616 个 CRAM 字（每字 2 次 I2C 传输，每次后 `i2c2_bus_settle()` ≈ 1 ms）+ Hi-Z/掉电各 30 ms + PLL/I2S 5 次写，共 1269 次传输 ≈ 3.9 s。真正在传数据的时间不到 0.2 s，其余全是固定间隔和整片重写。
- **只写差异**：新增 `chip_set` 记住"芯片里当前是哪份表"。切到另一份表时逐字比较，只把连续差异段推下去：
  每段 `DACEQA = base + 起始索引` 一次，然后按 `DACEQWL/DACEQWH` 流式写入该段（芯片自动递增地址），未变的字完全不写。
  三份表的差异：STD↔TREBLE 3 字/声道、STD↔VOICE 31 字/声道 → 实际只写 6~62 个字，而不是 616 个。
  控制寄存器表三份导出完全相同，patch 路径直接跳过（日志 `registers unchanged (26), skipped`）。
- **数据口免等待（已作废，默认关闭）**：新增 `i2c2_reg_write16_fast()`（`i2c2_reg_write16_impl(..., settle=0)`），本意只跳过 `DACEQWL/DACEQWH` 的停顿。实测该间隔是芯片自身的写消化时间，去掉后约 300 字即 NACK/超时并卡死总线，故 `FS_CRAM_STREAM_FAST` 默认 0。
- **安全边界**：以下情况强制走全量下载（`fs2105se_preset_forget()` 清 `chip_set`）——I2C 软复位后、`Sleep`（PDN 拉低）后、任一写失败后；任何失败都不更新 `chip_set`，下一次仍是全量。`FS_PATCH_ENABLE 0` 可整体关掉。
- **可观测性**：切换后打印 `[FS] patch OK: 62 word(s), 32 run(s) L+R, 201 I2C write(s)` 或 `[FS] full load OK: 308 word(s)/ch, 1269 I2C write(s)`，直接看到本次写了多少。
- **新增基准脚本** `flash/eq_bench.py`：`python flash/eq_bench.py --port COM6 --rounds 3 [--full]`，逐次打印 `std->treble  xxx ms  patch 6/32`，并给出平均/最快/最慢和 `i2cstat`。
- **资源**：裸机 text 29108→30044，RT-Thread text 36176→37112（bss +8），两套零警告，均已烧录 `Verified OK`。

### 阶段十九：EQ 差异切换实测与间隔定标（2026-12-13）
- **先证伪「免间隔」**：把 `FS_CRAM_STREAM_FAST` 设为 1 重烧，首次 `std->treble` 只写了 307 次就中断，`i2cstat` 报 `WR=375 err=63 (ack=26 to=37) last=TIMEOUT`，`amp state` 掉到 0，后续切换全部失败 —— 说明那 ~1 ms 不是 MCU 开销，而是 FS2105SE 自身的写消化/恢复时间。该开关默认恢复为 0，并在源码注释里写明实测现象。
- **间隔可调**：新增 `I2C2_SETTLE_DIV`（HCLK 除数），4000 ≈ 3 ms（原值）、12000 ≈ 1 ms（默认）、24000 ≈ 0.5 ms。实测 1 ms 与 0.5 ms 在 400 kHz 下均 `err=0`，取 1 ms 作默认（对实测干净的 0.5 ms 留一倍余量）。
- **实测数据**（ST-Link 烧录裸机固件，COM6 由 `flash/eq_bench.py` 驱动，3 轮 8 次切换）：
  | 切换 | 差异字/段 | I2C 写次数 | 端到端 |
  | --- | --- | --- | --- |
  | STD ↔ TREBLE | 6 / 4 | 25（原 1269） | 165 ms |
  | TREBLE → VOICE | 66 / 36 | 177 | 322 ms |
  | VOICE → STD | 62 / 34 | 167 | 311 ms |
  末态 `i2cstat: WR=2236 RD=0 err=0 (ack=0 to=0) last=OK`，`status` 显示 `eq=VOICE`、`state=9`。
- **耗时构成**：约 90 ms 为模式切换固定等待（Hi-Z / 掉电 / PLAY 各 `FS_MODE_DELAY_MS`=30 ms），其余为「写次数 ×（1 ms 间隔 + 约 0.09 ms 线上时间）」。继续压缩只能动 30 ms 模式等待或间隔，风险大、收益小。
- **脚本修正**：`eq_bench.py` 的日志正则跟上新文案（`patch OK: N word(s), N run(s) L+R, N I2C write(s)`），并把写次数一起打印；首轮常偏大是因为命令在开机全量下载尚未结束时发出，属正常现象。
- **资源**：裸机 text 30044→30036（`I2C2_SETTLE_DIV` 换算省掉几条指令），RT-Thread text 37112→37104；两套零警告，裸机已烧录 `Verified OK`。
- **全量路径顺带变快**：`sleep` → `unmute`（PDN 拉低后强制全量）实测 1287 次写 / **2357 ms**，`err=0`、`[VERIFY] PASS`；比原来 1269 次写 / 约 3.9 s 快 1.7 倍，原因就是间隔由 3 ms 降到 1 ms。`amp init` 同为 1269 次写 / 2304 ms。
### 阶段二十：模式切换固定延时压缩（2026-12-13）
- **依据**：数据手册 V1.2 只给出 tOFF（shut down from enable）= 10 ms、tON（startup from shutdown）= 36 ms，以及「断开电源前至少等 30 ms」；本板不断电、只切模式，因此 Hi-Z / 掉电入口 30 ms 属于 FAE 的保守取值。
- **改动**：`FS_MODE_DELAY_MS` 拆成 `FS_HIZ_DELAY_MS` / `FS_PD_DELAY_MS` / `FS_PLAY_DELAY_MS`，默认 10 / 10 / 10 ms（原各 30 ms），三处都独立可调。
- **实测**（裸机固件，`eq_bench.py`，400 kHz，`err=0`）：
  | 切换 | 延时 30/30/30 | 延时 10/10/10 | I2C 写次数 |
  | --- | --- | --- | --- |
  | STD ↔ TREBLE | 165 ms | **97 ms** | 25 |
  | TREBLE → VOICE | 322 ms | **256 ms** | 177 |
  | VOICE → STD | 311 ms | **245 ms** | 167 |
  | 目标表相同（skip） | — | **13 ms** | 0 |
  | 开机 / 唤醒全量 | 约 3.9 s | **1.38 s**（1269 写）/ 唤醒 1287 写 | — |
- **压测**：6 轮 17 次切换全成功，`i2cstat: WR=3356 RD=0 err=0`；`sleep → unmute` 全量 `[VERIFY] PASS`；`amp init` 全量 1269 次写 / 1382 ms、DEVID=0x2019。
- **验证顺便定位一个烧录坑**：本板 CH340 的 DTR/RTS 接 NRST，端口关闭时会把 CPU 按在复位态，ST-Link 随后一直报 `init mode failed (unable to connect to the target)`。解决办法是先以 `dtr=False/rts=False` 打开串口并保持，再烧录；该逻辑已写进 `flash/eq_bench.py` 的 `flash()`。
- **资源**：裸机 text 30036、RT-Thread text 37104 / bss 6696，两套零警告，裸机已烧录 `Verified OK`。
- **待人工确认**：本芯片 CRAM 读回恒返回第 0 字，差异写入的正确性无法用回读校验，只能靠听感确认（切三次音效各听一遍）。

### 阶段二十一：BYPASS 改为第四套「默认音效」参数表（2026-12-13）
- **需求**：BYPASS 不再是「关 DSP」的测试模式，而是默认 EQ 参数（直通曲线）；用户后续会把该曲线导出到 `src/eq_conf/`，先以 STD 复制一份占位。
- **新增**：
  - `src/fs21xx_params_bypass.h`：STD 导出的逐字拷贝（表数据完全一致，仅文件头加了「临时占位」说明）。
  - `src/fs_preset_bypass.c`：`fs_preset_bypass` 描述符（name=`BYPASS`，26 regs / 308+308 words），单独一个 TU，符号名与其他三份相同不冲突。
  - `amp_eq_t` 增加 `AMP_EQ_BYPASS`；`fs_preset_for_eq()` 映射到 `fs_preset_bypass`。
- **语义变更**：`fs_bypass(1)` 由「DSPCFG=BYPASS + DSPCTRL=0 + PLAY」改为 `fs_set_eq(AMP_EQ_BYPASS)`，即正常加载默认曲线并 PLAY，`amp_state` 仍记 `AMP_STATE_BYPASS`(5)。这样 `0x20` / `amp eq bypass` 与其它音效走同一条「差异加载 + 跳过相同表」路径，也修掉了「BYPASS 中切 EQ 状态变了但听感不变」的旧问题。`fs_bypass(0)`（`unmute` 触发）仍写回 `DSPCFG` 默认值并退回 STD。
- **工具链**：`convert_eq.py` 的 `PROFILES` / `FILE_OF` / `KEYWORDS` 扩到四份，`bypass` / `default` / `flat` 归 BYPASS（`std` / `standard` / `normal` 仍归 STD），交互菜单加 `[4]BYPASS`；两套 `Makefile` 增加 `src/fs_preset_bypass.c`；`src/eq_conf/README.txt` 同步四表命名。
- **实测**（裸机固件，COM6，`err=0`）：
  | 操作 | 日志 | 耗时 / 回包 |
  | --- | --- | --- |
  | `amp eq bypass`（当前 STD） | `[FS] EQ BYPASS same as STD, no reload` | 约 15 ms，`state=5`、`status` 显示 `eq=BYPASS` |
  | `amp eq treble` → `amp eq bypass` | `patch OK: 6 word(s), 4 run(s) L+R, 25 I2C write(s)` | 约 100 ms |
  | `rxcmd AA 55 20 01 00 21`（协议 0x20） | 同上 patch 6/25，`[EA038 TX] BYPASS ... OK: FF 55 20 01 00 21` | 校验和 `0x21` 正确 |
  | BYPASS 中 `unmute` | `[FS] EQ STD same as BYPASS, no reload`，`SYSCTRL=0300` | 约 50 ms，`state=3`、`eq=STD` |
- **脚本验证**：用临时目录造了一份时间戳改为 `2026_12_13_13:00` 的 `fs21xx_params_bypass.h`，`--dry-run` 正确识别为 BYPASS、校验通过且不写文件。
- **资源**：裸机 text 30036→**32592**（data 148 / bss 2308，已占满 32 KB(x6) 的 99.5%，再加表需换 `x8`/64 KB 链接脚本）；RT-Thread text 37104→**39664**（data 272 / bss 6696）；两套零警告，均烧录 `Verified OK`，`debug_run.py` 11/11 PASS。
- **仍待处理**：BYPASS 目前与 STD 数据相同（听感一致），把默认曲线导出后丢进 `src/eq_conf/` 双击 `convert_eq.bat` 即生效。

---

### 阶段二十二：上电一键回归脚本 + 全量验证（2026-12-13）
- **新增脚本**：`flash/verify_all.py`（两工程同一份，md5 一致）。上电后一条命令跑完 20 项判定，不需要烧录、不需要手动复位：
  ```bash
  python flash/verify_all.py --port COM6        # 加 -v 打印每条命令的原始回包
  ```
  覆盖六组：① 归零到 STD 基线（`eq=STD`、`devid=2019`）；② STD→TREBLE 差异补丁（`patch OK` + `state=8`）；
  ③ BYPASS 进入（`state=5`/`eq=BYPASS`）→ 重复同表 `no reload` → `unmute` 退回 STD；
  ④ `amp sleep`（`state=4`）→ `amp init` 全量重载（`full load OK: 308 word(s)/ch, 1269 I2C write(s)`）→ 回 `state=3`；
  ⑤ `rxcmd AA 55 20 01 00 21` 注入 0x20 帧，校验 `[EA038 TX] BYPASS len=1 sum=21 OK: FF 55 20 01 00 21`；
  ⑥ 连发 6 条 EQ 命令不等回包，最终 `i2cstat err=0`、`proto err sum/len/cmd/hdl=0`、`drop ovf=0 ore=0`。
- **本次实测（13:42–13:46，COM6）**：
  | 项目 | 裸机 | RT-Thread |
  | --- | --- | --- |
  | 全量编译（-Wall -Wextra） | 零警告，text 32592 / data 148 / bss 2308 | 零警告，text 39664 / data 272 / bss 6696 |
  | `debug_run.py` 启动自检 | 11/11 PASS（`[VERIFY] result: PASS`） | 11/11 PASS |
  | `verify_all.py` 功能回归 | **20/20 PASS** | **20/20 PASS** |
  | `eq_bench.py` 切片耗时（2 轮 7 次） | 99 / 254 / 245 / 16 ms，平均 173 ms，`err=0` | 同源代码，功能路径一致 |
- **判定修正**：0x20 的命令名在 `cmd_name()` 里是 `BYPASS`（不是 `EQ_BYPASS`），且 `rxcmd` 注入不走 USART2 的 RX 镜像，因此首轮该项误报；改为按 TX 回的 `[EA038 TX]` + 命令名 + `len=1` 判定，复跑 20/20 全过。脚本已同步进两个工程。
- **一致性**：`convert_eq.py/.bat`、`fs2105se_preset.c`、`fs_preset_{std,treble,voice,bypass}.c`、`fs_preset_set.c`、`flash/` 下脚本两工程 md5 全部相同；`src/fs21xx_params_preset0_dev0.h`（不参与编译的参考副本）已同步为同一份。
- **文档**：两套 `README.md` 在「基准脚本」行后补了一键回归说明。

---

### 阶段二十三：切换改用 DACCTRL(30h) 数字静音 + 音量渐变，功率级不再上下电（2026-12-13 14:20）
- **定位**：13:56 的 SuperCom 日志显示，主机 `UNMUTE` 后 31 ms 就下发 EQ 命令，而加载流程把功率级
  PLAY → Hi-Z → 掉电 → PLAY 完整走了一趟（tOFF 10 ms + tON 36 ms）。输出级刚上电、偏置未稳就被再切断，
  这就是“切换中间一声 pop”。
- **手册依据**（Table 23，DACCTRL 30h，默认 `222Ch`）：
  bit13/9/5 = `WFADE/RFADE/LFADE`（默认全开，DAC 在两次音量值之间自己斜坡）；
  bit12/8/4 = `WMUTE/RMUTE/WMUTE`（默认关，DAC 本身的三路数字静音）。
- **改动**：
  1. 新增 `fs2105se_dac_mute(on)`：读 0x30 → 保留保留位、强制打开三路 FADE → 同时置/清三路 MUTE → 回写；
     影子标志只在写成功后跟随，`fs2105se_preset_forget()` 里清零（复位后芯片回到 `222Ch`）。
  2. `fs2105se_preset_apply()`：音量渐变到 -95.8 dB → **DAC 静音（功率级留在 PLAY）** →
     跳过 Hi-Z 与掉电 → 解锁 ACCKEY 后直接写寄存器表 / 差量 CRAM → 只等 4 ms → 回地址 + 锁 ACCKEY。
     加载失败会立即解除 DAC 静音，避免“状态正常但没声音”。
  3. `fs2105se_preset_reload()`：DAC 仍静音时不再走 PD → Hi-Z → MUTE → PLAY，直接解除静音 + 音量渐入。
  4. 开关：`FS_DAC_MUTE_ENABLE`（默认 1）/ `FS_DAC_MUTE_MS`（默认 4 ms）；置 0 即回退到
     `SYSCTRL=0200` MUTE + 功率级循环，方便 A/B。
- **踩坑**：第一版先把读值 `& ~MUTE_MASK` 再与 `next` 比较，解除静音那步被当成“无需写”跳过，
  DACCTRL 停在 `333C`（DAC 一直静音）。改成与原始读值比较后正常，日志可见 `333C -> 222C`。
- **实测（裸机 COM6，14:2x）**：
  | 项目 | 结果 |
  | --- | --- |
  | 编译 | 两工程零警告（裸机 text 33656 / data 156 / bss 2316；RT text 40728 / data 280 / bss 6696） |
  | 烧录 + 启动自检 | `Verified OK`，11/11 PASS |
  | `verify_all.py` | **20/20 PASS** |
  | std→treble | 185 ms（48 写，6 字 4 段），原 211 ms |
  | treble→voice | 345 ms（200 写），原 368 ms |
  | voice→bypass | 335 ms（190 写），原 356 ms |
  | 同表跳过 | 15 ms，`err=0` |
- **未验证（需听感确认）**：DAC 静音 + 不重启 DSP 的路径下，EQ 是否仍然真的生效、pop 是否消失。
  若听感没有变化，说明 DSP 只在 Hi-Z/重载时吃新系数，需回到 Hi-Z 路径或单独触发一次 DSP 重载。

---

### 阶段二十四：延迟解除静音，EQ 命令优先吃这批 UNMUTE（2026-12-13 14:35）
- **需求**：主机 `UNMUTE` 后约 31 ms 就发 EQ 命令，先出声再被加载切断，仍可能听到一小段“亮一下再没”。
  要求解除静音晚一点，且这批命令里带 EQ 时先修完 EQ 再解除 mute。
- **实现**：
  1. `fs_set_mute(0)` 从 MUTE 出来时不再直接写 `SYSCTRL=0300`，改为 `fs2105se_unmute_defer()`：
     capture 主机音量 + 臂倒计时（`FS_UNMUTE_HOLD_MS` 80 ms / `FS_POLL_MS` 20 ms = 4 拍），
     立刻把 state 置 `PLAYING` 回包（主机侧语义不变）。
  2. `amp_ops_t` 增加可选 `poll`，`amp.c` 提供 `amp_poll()`；两个工程 `main.c` 主循环里调用，
     `fs2105se_unmute_poll()` 每拍递减，归零时 `unmute_flush()`：`SYSCTRL=PLAY` → 等 `FS_PLAY_DELAY_MS`
     → 音量渐入 → `state=PLAYING`。
  3. EQ 命令到达时由加载接管：`fs2105se_preset_reload()` 先 `unmute_take()`，若这笔 UNMUTE 还没执行，
     就在差量写完之后才写 `SYSCTRL=PLAY`，再解除 DAC 静音、渐入——即“修完 EQ 再解除 mute”。
     同表 `no reload` 分支也会 `unmute_flush()`，不会把这次 unmute 吞掉。
  4. `mute` / `sleep` / `init` / `bypass` 入口都 `unmute_cancel()`；加载失败也会 `unmute_flush()` 兜底，
     避免主机以为已出声而实际静音。
- **实测（裸机 COM6）**：
  | 场景 | 日志顺序 |
  | --- | --- |
  | `mute → unmute` | `unmute deferred: 4 x 20 ms` → `unmute -> PLAY (deferred)` |
  | `mute → unmute + eq voice` | `unmute deferred` → `preset VOICE` → `DACCTRL 222C->333C` → `patch OK` → **`EQ done -> PLAY (deferred unmute)`** → `DACCTRL 333C->222C` → `fade-in` |
  | `mute → unmute + eq std`（同表） | `unmute deferred` → `EQ STD same as STD, no reload` → `fade-in` → `unmute -> PLAY (deferred)` |
  | 回读 | `0x11=0300`、`0x30=222C`、`0x39=FF80`，`err=0` |
- **回归**：`verify_all.py` **20/20 PASS**；`eq_bench.py` 2 轮 7 次平均 241 ms、`err=0`（延迟解除静音只在
  MUTE→PLAY 路径生效，不影响 EQ 互切耗时）。
- **体积**：裸机 text 34112 / data 156 / bss 2316；RT text 41184 / data 280 / bss 6696，两工程零警告。
- **注意**：`amp_poll()` 依赖主循环 ~20 ms 的节奏；若换平台主循环周期变化，需同步改 `FS_POLL_MS`。

---

### 阶段二十五：一键打包"烧录包"发给别人升级固件（2026-12-13 14:50）

- **需求**：把固件做成别人能直接双击烧录的包，接收方没有工程、没有 Python 也能升级。
- **实现**：新增 `flash/pack_release.py` + `pack_release.bat`（双击即用）。
  1. 先 `make`（无 make 时回落 `bash build.sh x8`），再组装并压缩到 `dist/AT32L021_FW_<时间>.zip`。
  2. 包内自带 `tools/openocd.exe`（Artery OpenOCD，确认是单文件、无 DLL 依赖）与 **精简到 4 个文件** 的
     `scripts/`（`interface/stlink.cfg`、`interface/cmsis-dap.cfg`、`target/swj-dp.tcl`、`mem_helper.tcl`；
     目标定义在本工程统一的 `at32l021.cfg` 里，不需要其它 target/、transport/ 脚本，省掉 2.4 MB）。
  3. `firmware/` 放 `.bin/.hex/.elf` 与 `firmware.sha256`；`MANIFEST.txt` 记录 git 提交（含 dirty 标记）、
     大小、从镜像里提取的 `__DATE__ + __TIME__` 编译戳、sha256。
  4. `--both` 把裸机与 RT-Thread 两份固件并排打进一个包，`Flash.bat` 启动时让接收方选 1/2。
- **接收方 `Flash.bat`**：纯 ASCII 批处理，ST-Link(hla_swd) → CMSIS-DAP(swd) 自动重试，`program ... verify`
  写入并校验，再从 Flash 向量表加载 MSP/PC 启动；成功以 `Application resumed` + 退出码双判定，
  失败命中 `no device found/open failed` 时提示没检测到探针并回显日志末尾。不需要 pyserial，不占用调试串口。
- **踩到的坑**：中文写在 `.bat` 里时，`chcp 65001` 下 cmd 会把**下一行的 `echo` 吞掉**
  （`echo   --stlink ...` 被当成命令 `--stlink` 执行，最小用例 100% 复现）。改为 bat 全 ASCII、
  中文提示放 `msg/*.txt` 用 `type` 输出后正常，输出仍是规范中文。
- **实测（发布包，COM6 / ST-Link V2J29S7）**：
  | 场景 | 结果 |
  | --- | --- |
  | 单固件包 `Flash.bat --stlink` | 4.3 s，`Verified OK` → `Application resumed`，rc=0 |
  | 无 DAP-Link 时 `--daplink` | rc=1，打印“没检测到探针”+ 日志末尾 |
  | 删掉 `tools/openocd.exe` | rc=2，“压缩包内容不完整” |
  | `--both` 包选 2（RT-Thread） | 正常烧录 41464 B，rc=0 |
  | SWD 侧确认 | `ctrl1=0x202C`（UEN/TEN）、`sts` 的 `tdbe/tdc=1`：USART1 已使能且发完，主循环 GPIO 在翻转 |
- **同步**：`flash/pack_release.py`、`flash/pack_release.bat` 两工程 md5 一致；两工程 `.gitignore` 增加 `dist/`；
  两套 `README.md` 的「一键脚本」后补「打包成一键烧录包」，`flash/README.md` 补完整说明。

---

## 3. 当前工程结构

```
at32l021-baremetal-new/
├── cmsis/          官方 CMSIS + startup（bl entry）+ system
├── linker/         AT32L021x4/x6/x8_FLASH.ld
├── src/            业务代码 + rt_board.c + rtconfig.h
│                   fs21xx_params_{std,treble,voice,bypass}.h（四套音效参数，由脚本生成）
│                   fs_preset_set.* / fs_preset_{std,treble,voice,bypass}.c（音效选择）
│                   eq_conf/  原始 FS-Techno 导出 + 放置说明（转换脚本的输入目录）
├── third_party/
│   └── rtthread-nano/   RT-Thread Nano v4.1.1 内核源码（原样）
├── flash/          烧录/自检/控制台/基准/回归脚本 + 唯一 at32l021.cfg
│                   debug_run.py 启动自检 · verify_all.py 20 项功能回归 · eq_bench.py 切换耗时
├── tools/          bundled Artery OpenOCD（含 L021 Flash 驱动）
├── tests/          主机侧协议测试
├── .github/ / .workflow/   CI 配置
├── build.sh / Makefile    两种构建入口
├── convert_eq.py / .bat   音效参数表一键转换（src/eq_conf -> src/fs21xx_params_*.h）
└── CHANGELOG_REPORT.md    本报告
```

---

## 4. 关键设计决策

1. **RTOS 接入方式**：`RT_USING_USER_MAIN`，保留现有 `main()` 为 RTOS 主线程，业务代码零改动，风险最小。
2. **不启用 FinSH**：已有 debug CLI，避免重复且省 Flash/RAM。
3. **堆与栈**：9KB SRAM，静态 3KB 堆（main 线程栈 1KB 从中分配）+ 关闭软定时器；512B 栈实测会被 newlib-nano printf 撑爆，已加大。
4. **唯一 cfg**：所有烧录脚本统一引用 `flash/at32l021.cfg`，杜绝"用哪个配置"的混乱。
5. **可靠启动**：绝不只用 `reset run`，必须从 Flash 向量表加载 MSP/PC。
6. **打印分层**：底层 I2C 逐笔开关 `I2C2_RW_DEBUG` 默认关；控制层 `FS_REG_DEBUG` 默认开但只读少量控制寄存器，不会刷屏（preset 约 1873 次批量写走底层不逐笔打印）。

---

## 5. 验证结果

| 项目 | 结果 |
| --- | --- |
| `bash build.sh` | 通过，零警告零错误 |
| `make` | 通过，零警告零错误 |
| 固件大小 | text 30492 / data 268 / bss 6692（RT-Thread）；裸机 text 23424 / data 144 / bss 2304 |
| 入口与向量表 | `entry`/`SysTick_Handler`/`PendSV_Handler`/`rt_hw_board_init` 地址正确，向量表指向 Nano 实现 |
| 自检关键字 | 11 项全部能在当前源码/启动日志中匹配（`debug_run.py` 实跑 11/11 PASS） |
| `debug_run.py` 语法 | 通过 |
| flash cfg Tcl 解析 | 通过（含 program / erase 分支） |
| 硬件实测（2026-12-13，ST-Link + COM6） | 烧录 `Verified OK`；两套固件 DEVID=0x2019、preset `WR=1269 err=0`、`VERIFY PASS`、`state=3`（PLAYING） |
| I2C 速率实测 | 48 MHz PCLK1 下 100 kHz / 400 kHz / 1 MHz 均 `DEVID=0x2019`、`err=0`；1 MHz 下全量 1269 次写入 + verify 仍 PASS |
| A/B 对比 | `USE_RTTHREAD=0` / `=1` 及旧目录原始裸机：修复前均报同类 ACKFAIL/TIMEOUT，修复后两个新构建均零错误，排除 RTOS 因素 |

**仍待确认**：host 侧 I2S 时钟需按 3.072MHz / 32 bit slot × 2ch 提供，否则初始化完成后仍无声；另外旧目录 `at32l021-baremetal` 未包含阶段十三的修复，用它烧录仍会报 I2C 错误。

---

## 6. 使用指南

```bash
# 编译（默认带 RT-Thread Nano）
bash build.sh          # 或 make

# 编译纯裸机（startup 入口由 USE_RTTHREAD 自动切换）
USE_RTTHREAD=0 bash build.sh
make USE_RTTHREAD=0

# 烧录 + 打开交互串口（自动选第一个 COM 口）
make run
# 指定端口
make run PORT=COM6
# 脚本模式一键自检（烧录 + 排空启动日志 + 执行 CLI 命令）
make run RUN_ARGS="--cmd status --cmd i2cstat --cmd verify --wait 6"

# 只烧录
make flash

# 只开控制台
make console

# 一键自检（烧录 + 复位 + 抓日志 + 校验）
flash/debug_run.bat

# 只拉起已烧固件
flash/run_app.bat
```

调试口命令速查：`help` / `status` / `proto` / `amp` / `mute` / `unmute` / `sleep` / `init` / `bypass` / `i2c` / `i2cw` / `i2cstat` / `i2cspeed` / `verify` / `tx` / `rxcmd` / `send` / `mirror`。

I2C 速率（FS2105SE 支持到 1 MHz）：

```bash
# 默认 400 kHz；改成 1 MHz 只需一行命令，立即生效
i2cspeed            # 查看当前速率 + CLKCTRL
i2cspeed 1M         # 或 1000000 / 0x61A80
i2cspeed 100k
verify              # 切换后重启一遍自检，确认 err=0

# 编译期固定（例如量产统一 1 MHz）
make CFLAGS+=-DI2C2_SPEED_HZ=1000000
```

`proto` 输出示例：

```
[PROTO] rx=120 ok=118 tx=118
[PROTO] err sum=2 len=0 cmd=0 hdl=0
[PROTO] drop ovf=0 ore=0
```

`ovf`/`ore` 为 0 即表示协议串口没有丢字节；`sum` 增长说明线路干扰或波特率/线序问题，`len` 增长说明帧长字段异常。

---

### 阶段二十六：Init 命令先真拉一次 PDN，再完整重下参数（2026-12-13 15:40）

- **需求**：串口收到初始化命令时，重新拉一下 PDN 脚，再初始化一遍功放寄存器。
- **实现**：`amp_ops.init` → `fs2105se_reinit()`：PDN 低 `FS_PDN_OFF_MS`（20 ms，手册 tOFF ≥10 ms）
  → 高 `FS_PDN_ON_MS`（20 ms，SDZ 高后 ≥10 ms 才能访问 I2C）→ 与冷启动共用
  `fs_chip_configure()`：DEVID → I2C 软复位 → 全量 26 寄存器 + L/R 616 字 → verify → PLAY。
  `fs_pdn_init()` 拆成只做 GPIO 配置的 `fs_pdn_gpio_init()`，冷启动的 500 ms / 200 ms 留在
  `fs2105se_init()` 内部，两套路径时序互不影响。
- **音量不丢**：PDN 会把 `0x39/0x3A/0x3B` 清回 0 dB，因此拉低前先 `fs2105se_volume_capture()`
  （已 armed 时直接返回，保留最初目标），下载时这三个寄存器被 `fs_vol_reg_guarded()` 跳过，
  回 PLAY 前用新增的 `fs2105se_volume_fade_seed()` 写入第一档渐入值，PLAY 后再渐入回原值，
  避免「先 0 dB 再掉下来」。
- **实测**（裸机 COM6，逻辑分析仪无关）：`amp init` → `PDN low 20 ms -> high 20 ms`
  → `full load OK 1289 写` → `reinit OK, state=3`，`err=0`；`verify_all.py` 20/20 PASS。
- **代价**：init 命令多 40 ms；播放中发 init 会有约 40~60 ms 断音（PDN 关机再起，属必然）。

---

### 阶段二十七：上电自愈重试（fs2105se_init 首启失败自动 PDN 重来）（2026-12-13 15:45）

- **现象**：冷上电后功放不出声，`status` 显示 `state=UNKNOWN`；串口助手日志里启动输出重复出现
  两三次、并停在 `build:` / `[I2C2]` 之后就静止。
- **根因**：板上 CH340 的 DTR/RTS 接到 NRST，串口助手打开端口时把 MCU 按在复位里，
  启动被打断（PDN 还没拉高 → 功放关机 → 无声）；另外功放电源比 MCU 起得晚时，
  首批 I2C 访问会 NACK，原实现只打印 FAIL 就继续，整机停在未初始化状态。
- **实现**：`fs2105se_init()` 改为「失败即重来」——首轮 `fs_chip_configure()` 返回非 OK
  （DEVID 读失败 / preset 下载失败 / verify 报 I2C 错误）时，PDN 低 `FS_INIT_RETRY_OFF_MS`
  （默认 50 ms）→ 高 `FS_INIT_RETRY_ON_MS`（50 ms）→ 重新完整下载，最多 `FS_INIT_RETRY`
  （默认 3）次。正常一次通过时零额外开销。
- **日志**：`[FS] init OK, state=3`；重试过 `[FS] init OK (after retry), state=3`；
  全失败 `[FS] init FAILED after 3 retries, state=0`。
- **实测**（裸机 COM6）：
  - 正常启动 11/11 PASS，新增 `[FS] init OK, state=3`，无重试行；
  - 注入「首轮强制失败」钩子后：`[FS] init failed (ACKFAIL), retry 1/3: PDN low 50 ms -> high 50 ms`
    → `[FS] init OK (after retry), state=3`（重试分支已实机验证，钩子已删除）；
  - `amp init`（reinit 路径）仍正常：`PDN low 20 -> high 20` → 1289 写 → `reinit OK, state=3`；
  - `verify_all.py` **20/20 PASS**，`err=0`。
- **体积**：裸机 text 34620 / data 156 / bss 2316（+308 B）；RT text 41668 / data 280 / bss 6696。
- **仍建议硬件侧处理**：CH340 的 DTR/RTS 不要常接 NRST（或串 1 kΩ + 电容做脉冲），
  否则用串口助手打开端口就会复位板子；`flash/` 脚本已统一 `dtr=False; rts=False`。

---

### 阶段二十八：按手册复核 PDN→I2C 时序，修 4 处（2026-12-13 16:10）

对照 `fs2105.pdf` V1.2 逐条核算（8.2 Power Up/Down、Table 8 I²C Timing、Table 5 tON/tOFF）：

| 时序点 | 手册要求 | 改前 | 改后 |
| --- | --- | --- | --- |
| SDZ 高 → 首次 I²C（冷启动） | ≥ 10 ms | 200 ms | 200 ms（不变，余量 20×） |
| SDZ 高 → 首次 I²C（reinit） | ≥ 10 ms，tON 典型 36 ms | **20 ms** | **40 ms** |
| 断电前 ramp 等待 | ≥ 30 ms（数字音量 ramp 完） | **无，直接拉 SDZ** | **`SYSCTRL=HiZ` + 30 ms** |
| SDZ 低电平 | ≥ tOFF 典型 10 ms | 20 ms | 30 ms |
| 首轮失败重试 | — | 低/高 50/50 ms | 不变 |
| I²C 低电平 tLOW | 400 kHz 模式 ≥ 1.3 µs | **1.25 µs（400 kHz）**；**0.5 µs 零余量（1 MHz）** | **1.44 µs（347.8 kHz）** |

- **reinit 的 pop 根因**：`fs_sleep()` 一直是 `SYSCTRL=PD → 30 ms → PDN 低`，但 `amp init` 走的是
  「从任意状态直接拉 SDZ」。若当时在放音，等于把 Class-D 硬切断，手册 8.2 明确要求先等 30 ms。
  现在先写 `SYSCTRL=0x0100(HiZ)` → 30 ms → 再拉 PDN；芯片本来就在睡眠（`was_down`）时跳过，
  因为 SDZ 已低、I2C 不可用，硬发只会打印一条无意义的 FAIL。
- **I²C 速率**：48 MHz PCLK1 下半个 SCL 周期 = `SCLx + SCLD + 1` 个 PCLK1。400 kHz 请求得
  `SCLx=56` → 60 拍 = 1.25 µs，比手册 tLOW 1.3 µs 少 50 ns；1 MHz 请求得 24 拍 = 500 ns
  正好等于下限（零余量），且该档 tR 要求 ≤ 120 ns，板上 4.7 kΩ 上拉 × 50 pF 约 200 ns 超规。
  统一改 `I2C2_SPEED_HZ=350000`（`SCLx=65`，`CLKCTRL=0x00304141`，实测 347.8 kHz，tLOW 1.44 µs）。
  两个工程此前速率不一致（裸机 1 MHz / RT 400 kHz），现已一致。
- **未改的两处**：`PWRCTRL` 软复位后的 10 ms（手册未规定，与 FAE 参考驱动一致，
  若要更稳可轮询 `CHIPINI(0x0E)` 的 INIFINISH/INIOK）；`board_delay_ms()` 仍是忙等空循环
  （反汇编约 10 周期/轮 × 4800 轮 ≈ 1 ms，受 Flash 等待和中断影响 ±20%，目前不作为精确计时依据）。
- **实测**（裸机 COM6，OpenOCD 烧录 `Verified OK`）：
  - `verify_all.py` **20/20 PASS**，`[CLI] ... i2c=347kHz`，`err=0`；
  - `amp init` 在 PLAY 状态触发：`[FS] reinit: PDN low 30 ms -> high 40 ms` → `DEVID=0x2019 OK`
    → `full load OK: 308 word(s)/ch, 1289 I2C write(s)` → `reinit OK, state=3`，无 soft-off FAIL；
  - `eq_bench.py` 7/7，平均 **251 ms**（400 kHz 时 239 ms，+5%），`err=0`。
- **体积**：裸机 text 34660 / data 156 / bss 2316（+40 B）；RT text 41708 / data 280 / bss 6696（+40 B）。

---

## 7. 遗留事项与风险

- **无声问题**：本工程只负责功放初始化与协议控制，I2S 音频源（BCLK/LRCLK/DIN）需 host 侧提供，且必须按 3.072MHz / 32 bit slot 对接；另外阶段十二已修复 ACCKEY 未解锁导致的 CRAM 写入无效。两项需实测确认。
- **CRAM 读回**：本片读回端口恒返回系数第 0 字（与 `DACEQA` 无关，四种条件实测），因此 verify 的采样/定点比对仅作 info，不参与 PASS/FAIL；配置是否生效以启动行 `[FS] preset <音效名> <时间戳>` + 零 I2C 错误 + 实测听感/仪器为准。
- **未提交改动**：当前新目录所有改动均为未提交状态（`git status` 大量 M），需要时执行 `git add -A && git commit`。
- **裸机切换**：已做成自动化开关（`.ifdef USE_RTTHREAD` + `--defsym`），无需手改 startup。
- **I2C 间隔**：`i2c2_bus_settle()` 约 1 ms，循环数按 `system_core_clock` 自动缩放（8 MHz→2000，48 MHz→12000），换主频不用改；换板若再现 ACKFAIL，优先调大该值或降低 I2C 速率。
- **I2C 速率**：默认 350 kHz（阶段二十八按手册 tLOW ≥1.3 µs 核算后下调）。PCLK1 必须 ≥ 10 MHz 才能上到 1 MHz；当前默认 `CLOCK_PROFILE_PLL_HICK48`（APB1 = 48 MHz）满足，但 1 MHz 档的 tR ≤120 ns 与板上 4.7 kΩ 上拉不匹配，不建议用。若改回 `HICK8`，`i2cspeed` 会如实显示 800 kHz 上限。
- **四种音效曲线进度**：VOICE 已是独立曲线（`2026_12_13_11:37`）；STD（`2026_12_12_15:30`，normal 模式那版）与 TREBLE（`2026_12_11_22:25`，原始默认）的 EQ 段完全相同，听感一致；BYPASS 目前是 STD 的拷贝占位（`fs21xx_params_bypass.h`），默认曲线导出后放进 `src/eq_conf/` 双击 `convert_eq.bat` 即生效，无需改代码。
- **BYPASS 语义**：已从「关 DSP 数字旁路」改为「加载默认 EQ 表」，`unmute` 会退回 STD；若产品仍需真正的 DSP 关闭状态，需要另外加一个命令，不能复用 `0x20`。
- **主频变更影响**：默认从 8 MHz 提到 48 MHz，功耗上升，且 LDO 1.2 V + Flash 1WS 成为必需（`ldo_1v2_enable()` / `flash_wait_set()` 已在 profile 内处理）；若产品对功耗敏感，可回 `HICK8` 并接受 800 kHz 的 I2C 上限。
