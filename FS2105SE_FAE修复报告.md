# FS2105SE 功放初始化修复报告（对齐 FAE 参考驱动）

> 日期：2026-12-12
> 依据：`FS2105SE_FAE对比报告.md`（FAE 提供 `fs21xx_drv_20260910.zip`）
> 工程：`D:/AI/WorkBuddy/2026-12-02-23-41-37/at32l021-baremetal-new`
> 状态：代码已修改并编译验证通过；**硬件实测待探针连接**

---

## 一、修改总览

| # | 优先级 | 修改内容 | 文件 |
| --- | --- | --- | --- |
| 1 | 高 | 写 CRAM 前后按 FAE 序列加 **ACCKEY 解锁/上锁** + Hi-Z/POWERDOWN 模式切换 | `src/fs2105se_preset.c` |
| 2 | 高 | I2S 对接口径修正为 **3.072MHz / 32 bit slot × 2ch** | `flash/README.md`、`CHANGELOG_REPORT.md` |
| 3 | 中 | 模式切换 30ms、软复位后 10ms、进 PLAY 后 30ms | `src/fs2105se.c` |
| 4 | 中 | `preset_reload()` 结束在 POWERDOWN 后显式回 PLAY | `src/fs2105se_preset.c` |
| 5 | 中 | `verify` 的 CRAM 采样期间临时解锁 ACCKEY | `src/fs2105se_preset.c` |
| 6 | — | 文件头注释、改动报告补充阶段记录 | `src/fs2105se_preset.c`、`CHANGELOG_REPORT.md` |

**未改动的项及理由**：
- preset 数据文件（`fs21xx_params_preset0_dev0.h`）：与 FAE 逐值对比完全一致，无需替换。
- I2C 地址用法（7bit 0x68 左移）：实测 `DEVID=0x2019` 已验证通信正常。
- SDZ 脚：FAE 用 PB0，本板实际为 PA5，按硬件保持。
- DACEQA 每个字显式写地址（FAE 用一次基址 + 自增）：保留显式写法，不依赖芯片自增行为，与 FAE 序列不冲突。

---

## 二、逐项修改详情

### 1. ACCKEY 解锁（核心修复）

`src/fs2105se_preset.c` 新增宏（对齐 FAE `fs210x.h`）：

```c
#define FS_REG_ACCKEY      0x0BU
#define FS_REG_SYSCTRL     0x11U
#define FS_SYS_POWER_DOWN  0x0000U
#define FS_SYS_HIZ         0x0100U
#define FS_SYS_PLAY        0x0300U
#define FS_ACCKEY_OPEN     0x0091U
#define FS_ACCKEY_CLOSE    0x0000U
#define FS_MODE_DELAY_MS   30U
```

`fs2105se_preset_apply()` 新序列（对应 FAE `fs210x_write_ram()`）：

```
1) 写寄存器表（表末 ACCKEY=0x0000，DSP RAM 处于上锁状态）
2) SYSCTRL = Hi-Z(0x0100) + 30ms
3) ACCKEY = 0x0091        ← ★ 关键：解锁 DSP RAM 寄存器
4) 写 L 声道 CRAM（base 0x000）
5) 写 R 声道 CRAM（base 0x200）
6) DACEQA = 0
7) ACCKEY = 0x0000        ← 上锁
8) SYSCTRL = POWER_DOWN(0x0000) + 30ms
```

同时：
- 抽出 `fs_cram_write_ch()` 和 `fs_preset_wr()` 两个辅助函数，消除左右声道的重复代码。
- **失败路径也会执行第 6~8 步收尾**（上锁 + 断电 + 延时），避免异常时芯片停留在 Hi-Z 且钥匙打开的状态。
- 文件头注释同步写明该序列和"未解锁则芯片静默丢弃 DACEQA/WL/WH 写入"的原因。

> 这条是 CRAM 读回恒 0 的根因修复：之前寄存器表写完时 ACCKEY 已上锁，随后直接写 CRAM，写入很可能被芯片忽略。

### 2. `preset_reload()` 恢复 PLAY

`preset_apply()` 按 FAE `amp_init` 语义结束在 POWER_DOWN，必须由调用方显式进 PLAY。原来 `fs_set_eq()`（EQ 命令、退出 BYPASS）只调用 `preset_reload()` 后就返回，会停在断电状态。修改后：

```c
int fs2105se_preset_reload(void)
{
    int ret = fs2105se_preset_apply();
    if (ret != I2C_OK) return ret;
    ret = fs_preset_wr(FS_REG_SYSCTRL, FS_SYS_PLAY, "reload PLAY");
    board_delay_ms(FS_MODE_DELAY_MS);
    return ret;
}
```

`fs2105se_init()` 末尾本来就有 `SYSCTRL=PLAY`，不受影响。

### 3. 延时修正（`src/fs2105se.c`）

| 位置 | 修改前 | 修改后 | 依据 |
| --- | --- | --- | --- |
| 软复位 assert 后 | 1 ms | **10 ms** | FAE `FS210X_RESET_DELAY_MS` |
| `init` 进 PLAY 后 | 无 | **30 ms** | FAE `amp_on()` / `MODE_DELAY_MS` |
| `fs_set_mute` 写 SYSCTRL 后 | 无 | **30 ms** | FAE `amp_on()` / `amp_off()` |

SDZ 拉高后的 200ms 保持不变（FAE 为 10ms，本工程更保守）；`fs_sleep()` 原有的 30ms 保持不变。

### 4. verify 的 CRAM 读回临时解锁

`fs2105se_preset_verify()` 在 10 点 CRAM 采样循环前后加 `ACCKEY=0x0091` / `=0x0000`，使读回值反映真实系数（钥匙关闭时端口返回全 0）。判据不变：CRAM 读回仍只作参考，PASS/FAIL 以 DEVID + I2C 零错误为准。

**这一改动让本次修复可以直接验证**：若解锁后 `[VERIFY] CRAM ref: 10/10 match`，即证实根因判断正确。

### 5. I2S 对接口径修正

`flash/README.md` 的"给 host 的对接口径"整段改为以 FAE 驱动为准：

| 参数 | 旧（错误） | 新（FAE 确认） |
| --- | --- | --- |
| 采样率 | 48 kHz | 48 kHz |
| 格式 | Philips I2S | Philips I2S |
| 字长 | 16 bit | **32 bit slot × 2 声道**（每帧 64 BCLK） |
| BCLK | 1.536 MHz | **3.072 MHz**（48000×32×2） |
| LRCLK/FS | 48 kHz | 48 kHz |

依据：FAE `fs210x_amp_init()` 设 `bclk = 48000*32*2 = 3072000`，其 PLL 分频表对应 `A1=0x016C / A2=0x0090 / A3=0x0003`，与 preset 寄存器表 `0xa1/0xa2/0xa3` 完全一致；`0x17=0x980B` 的 I2SSR[15:12]=9 对应 FAE 采样率表 48kHz。

同时把 0x18 I2SSET 位域那行标注为"早期推断，以 FAE 口径为准"，并加了修正记录说明。`CHANGELOG_REPORT.md` 的阶段六描述也同步修正，并新增"阶段十二"记录本次修复。

---

## 三、验证结果

| 项目 | 结果 |
| --- | --- |
| `bash build.sh` | **零警告零错误** |
| `make clean && make` | **零警告零错误** |
| 固件大小 | text **27856** / data 264 / bss 5488（修复前 27548，+308 字节） |
| `flash/debug_run.py` 语法 | 通过 |
| 自检 10 项关键字 | 全部仍能在新源码中匹配（`build:`、`SCLK=`、`registers done`、`right CRAM done`、`[VERIFY] result:` 等均未破坏） |
| CFG / 启动脚本 | 未改动 |

---

## 四、待实测确认（重要）

当前 ST-Link/DAP-Link 探针未连接（`Error: BUG: current_target out of bounds`），因此**没有做真实烧录运行**。接上探针后建议：

```bash
make run          # 或 flash/debug_run.bat
```

重点观察三处：

1. **启动日志无 `[FS] ... FAIL`**：新增的 Hi-Z / ACCKEY open/close / power-down 在成功时静默，只有失败才打印。
2. **`[VERIFY] CRAM ref:` 的 match 数**：若从 0/10 变为 10/10，说明 ACCKEY 解锁确实让 CRAM 写入生效，根因判断成立。
3. **实际声音**：host 侧必须按 **48kHz / Philips I2S / 32 bit slot × 2ch / BCLK 3.072MHz** 提供 BCLK、LRCLK、DIN。若仍按旧的 1.536MHz/16bit 输出，位时钟不匹配会继续无声。

> 如果实测后 CRAM 读回仍是 0/10，说明这颗芯片的 DACEQRL/RH 端口本身就不可读，那就把重点放在 host 的 I2S 时钟对接上；代码侧 FAE 序列已完整对齐，无需再改。

---

## 五、改动文件清单

```
src/fs2105se_preset.c       主要改动：ACCKEY 序列、模式切换、reload 回 PLAY、verify 解锁、注释
src/fs2105se.c              延时修正（软复位 10ms、PLAY/mute 后 30ms）
flash/README.md             I2S 对接口径修正 + 位域标注 + 修正记录
CHANGELOG_REPORT.md         阶段六描述修正 + 新增阶段十二 + 遗留事项更新
FS2105SE_FAE修复报告.md      本报告（新增）
```
