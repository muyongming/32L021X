把 FS-Techno 导出的头文件放这里，然后双击工程根目录的 convert_eq.bat
=====================================================================

1) 导出
   FS-Techno 菜单：Export -> Preset 0 / Dev 0，得到 fs21xx_params_preset0_devX.h
   （导出成 Preset 1/2/3 等别的索引也行，脚本会统一归一化成 preset0_dev0 的符号名）
   文件名保持工具默认即可（带 preset/dev 索引没关系，脚本会统一符号名）。

2) 放进来
   把需要更新的那一份（或几份）直接复制到本目录，不要建子目录。
   · 只放 STD，就只更新 STD，另外几种音效保持原样；
   · 四份一起放，就四份一起更新（文件名不能相同）。
   · 默认/直通曲线导出后，文件名带 bypass / default / flat 即可识别成 BYPASS。

3) 双击 convert_eq.bat
   脚本会：结构校验 -> 符号名归一化 -> 备份旧表 -> 写入两个工程的
   src/fs21xx_params_std.h / _treble.h / _voice.h / _bypass.h -> 检查各表是否还有重复曲线
   -> 自动编译（裸机 + RT-Thread）并打印 text/data/bss 与警告。

4) 认不出音效时
   文件名里没有 std / treble / voice / bypass 关键词时，脚本会逐项询问（s 跳过），
   选择会记进本目录的 mapping.txt，下次同名文件自动复用。
   也可以手动编辑 mapping.txt，一行一个：

       fs21xx_params_preset0_dev2.h = STD
       fs21xx_params_preset0_dev3.h = TREBLE
       fs21xx_params_preset0_dev4.h = VOICE
       fs21xx_params_preset0_dev5.h = BYPASS

   或者命令行指定：
       python convert_eq.py --map fs21xx_params_preset0_dev2.h=STD

5) 只看看不写
   python convert_eq.py --list        列出本目录文件 + 两个工程现有各表的导出时间
   python convert_eq.py --dry-run     只校验、只对比差异，不写文件不编译
   python convert_eq.py --no-build    落盘但不编译
   python convert_eq.py --no-backup   覆盖前不备份（备份在 src/bak/eq_<时间>/）

说明：转换只改三处——符号名（含 preset/dev 索引的数组名、时间戳/地址/长度宏、
头文件 guard）、文件位置、文件权限（只读会被解除，方便下次直接覆盖）。
数据本身逐字保留，不做任何重排或计算。
