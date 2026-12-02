# kicad2eda

独立的 KiCad PCB 到嘉立创 EDA 专业版转换器。核心使用 C++20。普通转换在本地完成，所需工程记录和 KiCad 矢量笔画字库编译进程序。运行时只需 `kicad2eda.exe` 和输入板文件。

## 构建

Windows x64 使用 Visual Studio 2022 Build Tools 的 MSVC、CMake 和 Ninja。从项目根目录运行以下命令。

```bat
build-msvc.cmd
```

脚本调用 `vcvars64.bat`，构建 Release、运行 CTest，并产出 `build\kicad2eda.exe`。Release 静态链接 MSVC CRT（`/MT`）。如 Build Tools 安装在其他位置，可设置 `KICAD2EDA_VSBT`。

在已初始化的 x64 MSVC 命令提示符中，也可以手动构建。

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
dumpbin /dependents build\kicad2eda.exe
```

## 使用

将一个或多个 `.kicad_pcb` 文件拖到 EXE 上，或在终端运行以下命令。默认把 `<board>.epro2` 写在每块板旁边。传入目录时递归搜索；指定 `-o` 时保留该目录下的相对目录结构。同名输出冲突会报告，重复转换会更新同一路径的产物。

```bat
kicad2eda board.kicad_pcb
kicad2eda "D:\Boards" -o "D:\Converted" --emit-eprj3
kicad2eda board.kicad_pcb --mode editable --silk text
kicad2eda board.kicad_pcb -o out --verify --gerber
```

| 选项 | 行为 |
| --- | --- |
| `--mode exact`（默认） | 读取源板的 `filled_polygon`，生成锁定同网实心 `FILL`。从未填充的铜区会报告提示。 |
| `--mode editable` | 写出原生 `POUR` 轮廓，携带铜区优先级、线宽、热焊参数和间距规则。制造优化（`fineness`）默认设为 0。使用 EDA 的重铺命令计算铜皮。 |
| `--silk vector`（默认） | 输出 KiCad 笔画的丝印折线，把原文写到文档层。TrueType 和反显文字采用 EDA 原生文字，并在转换时报告。 |
| `--silk text` | 输出 EDA 原生文字。 |
| `--emit-eprj3` | 同时生成 `<board>_eprj3\<board>.eprj3` 和其 `pcb\PCB1.epcb2`。移动时将整个目录一同移动。 |
| `--open` | 在新的可见嘉立创 EDA 会话中打开文件夹工程。会话保留供编辑。 |
| `--verify` | 在新的可见会话中打开工程并执行 DRC，保存 `<board>-drc.json` 并关闭该测试窗口。 |
| `--gerber` | 配合 `--verify` 保存客户端导出的 `<board>-gerber.zip`。 |
| `--eda-exe PATH` | 指定已安装的嘉立创 EDA 客户端。 |

嘉立创 EDA 两种工程格式的入口分别是打开 `.eprj3` 和导入 `.epro2`，自动验证使用文件夹工程。验证要求 Windows 桌面和带命令行桥接的客户端，实测版本为 4.1.60。4.1.60 的新测试窗口可能弹出偏好设置，关闭该提示后验证继续。程序会核对目标 PCB UUID 和器件数，只清理它自己创建的验证会话。已有客户端可继续使用。 [嘉立创 EDA 命令行文档](https://prodocs.lceda.cn/cn/api/guide/cli.html)

## 转换与自检

- S-expression 支持 KiCad 6–10 的常用 PCB 结构，包括数字网络 ID、网络名称和版本 `20260206`。同目录同名的 `.kicad_pro` 存在时，只读提取项目规则。
- 封装按实际记录和焊盘层参数去重。`PAD_NET` 按物理焊盘 ID 绑定，支持同号多焊盘。底面封装做 Y 镜像与角度变换。
- 按源数据保留长槽、盖油和钢网层。独立钢网窗保留通孔属性。自定义轮廓用 Clipper2 计算，重建相应阻焊开窗。
- 离线自检对照器件、物理焊盘网络、走线、过孔、覆铜记录与板框闭合性。开口板框和非法网络引用会中止对应板的转换。电气规则检查结果由 `--verify` 获取。
- 目前输出 PCB 工程。3D 模型、图片、表格、标注和文字框以及某些按内层单独定义的焊盘参数仍有转换范围限制；盲埋孔仅有初步映射，尚未做真机回归。自定义 KiCad 规则脚本（.kicad_dru）不转换。

## 代码结构

| 路径 | 职责 |
| --- | --- |
| `src/sexpr.*`、`src/geometry.*` | PCB 文件读取、几何和单位换算 |
| `src/font.*`、`resources/` | KiCad 笔画和板文档默认记录 |
| `src/converter.*` | 焊盘、铺铜、板框、丝印与离线核对 |
| `src/project.*` | 记录序列化、文件夹工程与 miniz 归档 |
| `src/main.cpp`、`src/eda.*` | CLI、递归转换和可选桌面验证 |
| `tests/` | C++ 单元测试与 CTest 入口 |
| `third_party/` | vendored 依赖和各自许可证 |

项目按 GPL-2.0-or-later 发布。第三方来源见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

本机两块板的 DRC 与 Gerber 实测见 [REGRESSION.md](REGRESSION.md)。
