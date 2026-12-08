# Hardware

本目录整理 MKS ODrive V3.6 56V + SUNNYSKY X2212 + MKS FocEncoder 的硬件资料。

原始资料来自 Makerbase 厂商仓库
（<https://github.com/makerbase-mks/ODrive-MKS>）。这里保留的是便于查阅的整理副本，
厂商仓库本身不再在本地保存。

## 目录

```text
hardware/
├── board/
│   └── MKS-ODrive-V3.6-56V/     # 板卡原理图
├── datasheets/                  # 关键器件数据手册
├── vendor-firmware/             # 厂商预编译固件（恢复用）
└── tutorials/                   # 厂商教程/元件说明
```

## 板卡

| 文件 | 说明 |
|---|---|
| `board/MKS-ODrive-V3.6-56V/schematic_v3.6.pdf` | MKS ODrive V3.6 原理图 |
| `board/MKS-ODrive-V3.6-56V/MKS ODrive_S schematic_v3.6.pdf` | MKS ODrive_S 单轴版原理图 |
| `board/MKS-ODrive-V3.6-56V/schematic_v3.5.pdf` | v3.5 原理图，用于对照 |

关键参数：

- MCU：STM32F405RGT6
- 双轴、DRV8301 栅极驱动
- 输入：12–56V（本机使用 12V）
- 采样电阻：500µΩ（v3.4+）
- 编码器接口：ABI / SPI / 霍尔

## 数据手册

| 文件 | 器件 |
|---|---|
| `datasheets/drv8301.pdf` | DRV8301 三相栅极驱动 |
| `datasheets/AD8418WBRZ-RL_2020-03-12.PDF` | AD8418 电流检测放大器 |
| `datasheets/lm5109b.pdf` | LM5109B 半桥栅极驱动 |
| `datasheets/NTMFS5C628N-D.PDF` | NTMFS5C628N MOSFET |
| `datasheets/NTMFS5C628NL-D.PDF` | NTMFS5C628NL MOSFET |
| `datasheets/NTMFS5C628NLT1G_2018-01-12.PDF` | NTMFS5C628NL 规格书 |
| `datasheets/NTMFS4935N-D.PDF` | NTMFS4935N MOSFET |

## 厂商固件

`vendor-firmware/` 是 Makerbase 提供的预编译固件，仅用于恢复或对照：

```text
v3.6-24V/   ODriveFirmware_v3.6-24V.{bin,elf,hex}
v3.6-56V/   ODriveFirmware_v3.6-56V.{bin,dfu,elf,hex}
v0.5.1/     ODrive-fw-v0.5.1.zip
```

注意：

- **24V 与 56V 固件不能混烧**。
- 厂商固件版本约为 0.5.1；当前项目已升级到官方 0.5.6，配置和字段名不同。
- 刷厂商固件会覆盖 NVM 配置，刷前先备份。
- 官方 `legacy-dfu` 可能读不到 MKS 克隆板 OTP；必要时用 `dfu-util` 或 ST-Link。

## 教程

- `tutorials/01_Makerbase ODrive teaching.txt`：Makerbase 教学视频入口
- `tutorials/03_Makerbase ODrive related components.txt`：配套元件说明
- `tutorials/X2212 Motor configuration.txt`：厂商 X2212 配置示例（历史参考，参数未按本机安全限值调整）

## 相关文档

- 固件构建与烧录：仓库根目录 `AGENTS.md`
- 电机/编码器参数与实机记录：`AGENTS.md` §1、§9.1、§9.2
- 厂商上游仓库：<https://github.com/makerbase-mks/ODrive-MKS>
