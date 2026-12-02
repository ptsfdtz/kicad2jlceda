# 第三方代码与资源

| 组件 | 版本或来源 | 许可 |
| --- | --- | --- |
| nlohmann/json | [v3.12.0](https://github.com/nlohmann/json/tree/v3.12.0) | [MIT](third_party/json/LICENSE.MIT) |
| miniz | [3.0.2](https://github.com/richgel999/miniz/tree/3.0.2) | [MIT](third_party/miniz/LICENSE) |
| Clipper2 | [2.0.1](https://github.com/AngusJohnson/Clipper2/tree/Clipper2_2.0.1) | [Boost Software License 1.0](third_party/clipper2/LICENSE) |
| KiCad Newstroke 笔画数据 | [KiCad 10.0.8](https://github.com/KiCad/kicad-source-mirror/blob/10.0.8/common/newstroke_font.cpp) | GPL-2.0-or-later，并含上游保留的 CJK 和字形许可声明 |

`resources/newstroke.inc` 保留上游完整字形表和原有许可文字。调整包括移除 KiCad 头文件依赖、将表声明为 `constexpr`、移除独立的长度变量。

`resources/pcb_defaults.inc` 含来自用户提供的最小嘉立创 EDA 文档参考的层表、规则和编辑器默认值。转换器按板的层数及设计规则调整这些记录。PCB 格式字段参考 [嘉立创 EDA 专业版 PCB 格式文档](https://prodocs.lceda.cn/en/format/pcb/index/)。
