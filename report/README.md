# Reports

本目录存放 ODrive v3.x 的入门指南、固件分析报告和仿真计划，源码和编译输出放在一起，
便于查阅和重新编译。

| 文件 | 内容 |
|---|---|
| `odrive_beginner_guide.tex` / `.pdf` | **新手先读**：系统图、接线、启动、状态机、校准、控制环和 FOC 示意 |
| `odrive_firmware_analysis.tex` / `.pdf` | 固件架构、实时控制、保护与验证边界 |
| `odrive_simulation_plan.tex` / `.pdf` | 从数值模型到双轴硬件闭环的仿真/验证计划 |
| `figures/odrive_dual_axis_test_bench.png` | 双轴测试台架示意图 |

## 重新编译

需要 TeX Live / MacTeX，并安装 `ctex`、`fandol`、`tikz` 等宏包。三份文档都使用 XeLaTeX：

```bash
cd report
latexmk -xelatex odrive_beginner_guide.tex
latexmk -xelatex odrive_firmware_analysis.tex
latexmk -xelatex odrive_simulation_plan.tex
```

生成的 PDF 会覆盖当前目录下的同名文件。LaTeX 中间文件已在 `.gitignore` 中忽略。
