# Windows x64 回归记录

## 构建与转换

Visual Studio 2022 Build Tools 使用 MSVC 19.44、CMake 和 Ninja 构建了 C++20 Release（`/MT`）。`build/kicad2eda.exe` 为 3,917,312 字节。PE 导入表只有 Windows 的 `KERNEL32.dll` 和 `USER32.dll`。CTest 两项通过，其中单元测试覆盖五组逻辑。另验了单文件拷贝运行、中文输入路径、递归目录和同目录输出。

| 源板 | 器件 | 源焊盘网络绑定 | 走线 | 过孔 | 铜区 / 锁定铜皮 | 板框环 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| esp32-monitor-v2 | 85 | 384 | 1,473 | 302 | 7 / 100 | 2 |
| esp32-monitor-dock | 11 | 42 | 69 | 16 | 2 / 3 | 1 |

## 嘉立创 EDA 专业版 4.1.60

两块 exact / vector 板的 `.eprj3` 均在可见窗口复开并运行严格 DRC。两份 `.epro2` 分别在半离线模式导入本地测试目录，导入后的 PCB 再复开并运行同一检查。

| 格式 | V2 | Dock |
| --- | --- | --- |
| 转换器生成的 `.eprj3` | 0 错误、0 警告 | 0 错误、0 警告 |
| 转换器生成并本地导入的 `.epro2` | 0 错误、0 警告 | 0 错误、0 警告 |

证据：[V2 文件夹 DRC](test_out/deliver/esp32-monitor-v2-drc.json)、[Dock 文件夹 DRC](test_out/deliver/esp32-monitor-dock-drc.json)、[V2 归档导入 DRC](test_out/archive-import/esp32-monitor-v2-verified.json)、[Dock 归档导入 DRC](test_out/archive-import/esp32-monitor-dock-verified.json)。

两块板均用最终 EXE 再执行了 `--verify --gerber`，取得相同的 DRC 结果。客户端弹出的偏好设置用取消方式关闭。测试项目会话已关闭，检查时无 `--owner` 后台进程。 [V2 命令行 DRC](test_out/cli-smoke/esp32-monitor-v2-drc.json) · [Dock 命令行 DRC](test_out/cli-smoke/esp32-monitor-dock-drc.json)

## Gerber 逐层几何

使用 4.1.60 从转换所得文件夹工程导出制造文件。与源仓库现有的 KiCad Gerber/Excellon 作叠合。面积计算纳入正负片极性和实际孔径。下表每格是「KiCad 独有面积 / EDA 独有面积」，双方各自扣除对方几何的 10 µm 容差包络，单位 mm²。

| 图层 | V2 | Dock |
| --- | ---: | ---: |
| F.Cu | 0 / 0.000002 | 0 / 0.000003 |
| In1.Cu | 0 / 0.000002 | — |
| In2.Cu | 0 / 0.000002 | — |
| B.Cu | 0 / 0.000002 | 0 / 0.000003 |
| F.Mask | 0 / 0 | 0 / 0 |
| B.Mask | 0 / 0 | 0 / 0 |
| F.Paste | 0 / 0 | 两边均为空 |
| B.Paste | 0 / 0 | 0 / 0 |
| F.SilkS | 0.178727 / 0 | 0 / 0 |
| B.SilkS | 0.608220 / 0 | 0.075761 / 0 |

丝印包围盒的最大单边差为 V2 顶面 0.003 µm、底面 0 µm，Dock 顶面 0.005 µm、底面 0.003 µm，按对比文件的分辨率计算。表中的丝印面积残差来自包围盒之内的局部几何差异。

| 几何 | V2 | Dock |
| --- | --- | --- |
| 板框中心线最大距离 | 0.006301 µm | 0 µm |
| PTH 项数（含 4 条槽） | 322 | 24 |
| PTH 最大坐标或槽端点差 | 0.707107 µm | 0 µm |
| NPTH 项数 | 3 | 4 |
| NPTH 最大坐标差 | 0 µm | 0 µm |
| 孔径最大差 | 0 µm | 0 µm |

详细数据含原始面积差、包围盒和钻孔匹配。 [V2 Gerber](test_out/deliver/esp32-monitor-v2-gerber.zip) · [V2 逐层 JSON](test_out/deliver/esp32-monitor-v2-geometry.json) · [V2 钻孔 JSON](test_out/deliver/esp32-monitor-v2-drill-metrics.json) · [Dock Gerber](test_out/deliver/esp32-monitor-dock-gerber.zip) · [Dock 逐层 JSON](test_out/deliver/esp32-monitor-dock-geometry.json) · [Dock 钻孔 JSON](test_out/deliver/esp32-monitor-dock-drill-metrics.json)

原始 PCB 的 SHA-256 前后一致。对比使用工作区内的 KiCad Gerber 副本。

