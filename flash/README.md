# AT32L021 固件烧录说明

本目录随 CI 流水线的固件产物一起打包，包含使用 DAP-Link（CMSIS-DAP）或 ST-Link 烧录所需的全部脚本和 OpenOCD 目标配置。

## 产物包内容

```
x8/
├── firmware.elf / firmware.bin / firmware.hex   固件镜像
├── FLASH.md                                     本说明
└── flash/
    ├── flash.sh / flash.bat                     通用烧录脚本
    ├── flash_daplink.sh / .bat                  DAP-Link 快捷入口
    ├── flash_stlink.sh / .bat                   ST-Link 快捷入口
    └── openocd/at32l021xx.cfg                   AT32L021 Flash 目标配置
```

## 前置条件

1. **必须使用雅特力 fork 的 OpenOCD**（AT32 IDE 自带，或 `ArteryTek/openocd` / `amoxu/openocd` 的 at32-dev 分支）。主线 OpenOCD 不含 `at32l021xx` Flash 驱动，会报 `flash driver 'at32l021xx' not found`。
2. 把 `openocd.exe` 加入 PATH；或设置环境变量 `OPENOCD=C:\path\to\openocd.exe`；或设置 `AT32IDE_DIR=D:\AT32IDE`，脚本会到 `OpenOCD\bin\` 下查找。
3. SWD 接线：**PA13 = SWDIO、PA14 = SWCLK、GND 必须共地**。目标板自供电时不要接 3.3 V。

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

> `firmware.bin` / `firmware.hex` 脚本会自动带 `0x08000000` 基地址；`firmware.elf` 按段烧写，三者选其一即可。

## 故障排查

- **`flash driver 'at32l021xx' not found`**：换用雅特力 fork 的 OpenOCD。
- **`firmware image not found`**：检查当前目录是否是包根目录，以及 `--image` 的文件名是否正确（默认 `build/firmware.elf` 仅适用于完整工程目录）。
- **连接失败 / `Error connecting to target`**：检查 SWDIO/SWCLK 是否接反、GND 是否共地、目标板是否供电，可先把 `OPENOCD_SPEED` 降到 1000 kHz。
- **烧录后不运行**：确认 BOOT0 为 0（从 Flash 启动），并检查复位电路。

工程完整说明见源码仓库的 `README.md`。
