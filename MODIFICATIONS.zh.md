# Muffin 自定义修改方案与需求记录

> **上游仓库（upstream）**：[jstzwj/Muffin](https://github.com/jstzwj/Muffin)  
> **个人 Fork（origin）**：[TenminalKono/Muffin-kono](https://github.com/TenminalKono/Muffin-kono)  
> **本地开发目录**：`D:\software\Muffin-dev`（定制分支：`my-custom`）  
> **创建日期**：2026-12-14  
> **构建方式**：GitHub Actions 云端编译（`.github/workflows/build-windows-custom.yml`）  
> **文档用途**：记录基于 Muffin 的自定义修改提案、根因分析、改动方案、验证方式以及后续计划，便于在个人分支维护或向上游提交 Pull Request（PR）。

---

## 修改总览

| 编号 | 标题 | 类型 | 状态 | 建议处理方式 |
| :--- | :--- | :--- | :--- | :--- |
| **M-01** | 修复紧跟段落后的 `$$` 块级数学公式无法渲染的 Bug | Bug 修复 | 已实现（待云端编译验证） | 本地修复 + 建议向上游提交 PR |
| **M-02** | `==高亮==` 语法默认开启 | 配置 / 默认值 | 已实现（待云端编译验证） | 源码默认开启，用户仍可在设置页关闭 |
| **M-03** | 修复表格内含绝对值/范数公式渲染错乱并优化表格样式（对齐 Typora） | Bug 修复 / 渲染优化 | 已实现（待云端编译验证） | 通用 Bug 修复，建议提 PR |
| **M-04** | 修复鼠标滚轮翻页呈“一段一段”卡顿跳动的问题（平滑滚动） | 体验优化 | 已实现（待云端编译验证） | 通用体验优化，可考虑提 PR |
| **M-05** | 优化 LaTeX `\underbrace`（及 `\overbrace`）花括号渲染样式以对齐 Typora | 数学渲染优化 | 已实现（待云端编译验证） | 通用渲染优化，建议提 PR |
| **M-06** | 支持双击行内公式全选整段公式的 LaTeX 代码（对齐 Typora） | 编辑交互增强 | 已实现（待云端编译验证） | 通用交互增强，可考虑提 PR |
| **M-07** | 修复文档末尾标题下方空白处插入代码块/数学块时错误拆分标题的 Bug | Bug 修复 | 已实现（待云端编译验证） | 通用 Bug 修复，建议提 PR |
| **M-08** | 支持可折叠的代码块 | 新功能 | 已实现（待云端编译验证） | 通用功能，可视实现复杂度决定是否提 PR |
| **M-09** | 修复双击选中单词按 `Ctrl+B` 加粗（及同类行内格式快捷键）导致视口异常翻动的 Bug | Bug 修复 | 已实现（待云端编译验证） | 通用 Bug 修复，建议提 PR |
| **M-10** | 增强 `Ctrl+F` 查找栏：全文档浅黄色高亮所有匹配项，并支持一键展开替换栏（对齐 Typora） | 体验增强 | 已实现（待云端编译验证） | 通用体验增强，建议提 PR |

---

## M-01：修复紧跟段落后的 `$$` 块级数学公式被当作普通文本解析

### 1. 问题现象与复现条件

在 Typora 等编辑器中，正文或图片行之后**不空行**直接写块级数学公式：

```markdown
For 2nd order loop filter
$$
\Delta = \frac{V_{FS}}{L-1}\\
$$
```

在 Muffin 当前版本（开启 GFM 表格功能，即默认配置）打开时，该公式块不会被解析为 `MathBlock`，而是被吞并进前一个普通段落中，导致：
- `$$` 符号原样显示；
- LaTeX 换行符 `\\` 被 CommonMark 当作转义反斜杠渲染为单个 `\`；
- 公式中的下划线 `_..._` 被误解析为 Markdown 斜体；
- `\text{...}` 中嵌套的 `$U$` 等被拆出来当作独立行内公式。

而如果 `$$` 前面存在空行，则能正常渲染为数学公式块。

### 2. 源码根因定位

问题源于 `cmark-gfm` 的**扩展注册顺序**与 `table` 扩展的返回值约定冲突：

1. **`src/parser/CmarkGfmParser.cpp`（第 1880–1894 行，`attachExtensions`）**：  
   Muffin 先注册 `"table"`，最后才注册 `"math-relaxed"` / `"math"`。
2. **`third_party/cmark-gfm/src/blocks.c`（第 1342–1354 行，`open_new_blocks`）**：  
   当前容器仍为未闭合的 `CMARK_NODE_PARAGRAPH`（因为上一行与 `$$` 之间无空行）时，解析器遍历 `parser->syntax_extensions` 依次调用 `ext->try_opening_block`：
   ```c
   for (tmp = parser->syntax_extensions; tmp; tmp = tmp->next) {
     cmark_syntax_extension *ext = (cmark_syntax_extension *) tmp->data;
     if (ext->try_opening_block) {
       new_container = ext->try_opening_block(
           ext, indented, parser, *container, input->data, input->len);
       if (new_container) {
         *container = new_container;
         break;
       }
     }
   }
   ```
3. **`third_party/cmark-gfm/extensions/table.c`（第 512–525 行及 335–341 行）**：  
   `"table"` 扩展先被调用；当 `parent_container` 是段落且当前行（`$$`）不是表格分隔行时，`try_opening_table_header()` 返回的是**非空的 `parent_container`** 而非 `NULL`。
4. **`blocks.c:1349` 短路跳出**：  
   由于 `new_container` 非空，`if (new_container) { *container = new_container; break; }` 直接 `break` 终止了扩展循环，导致位于其后的 `math` 扩展 `try_opening_math_block()`（`third_party/cmark-gfm/extensions/math.c:145`）**根本没有机会执行**。

### 3. 修改方案对比

- **方案 A（改动最小，推荐优先评估）**：在 `src/parser/CmarkGfmParser.cpp` 的 `attachExtensions()` 中，将 `math` / `math-relaxed` 扩展注册顺序提前到 `table` 之前。
  - **优点**：仅改动应用层代码，不触碰 `third_party/cmark-gfm` 内部逻辑，后续合并上游冲突概率极低。
  - **注意点**：确认 `$$` 单独成行不会被误判为表格行（`try_opening_math_block` 仅匹配整行只有 `$$` 和空白字符的情况，与表格语法无交集）。
- **方案 B（更彻底的底层修复）**：修改 `third_party/cmark-gfm/src/blocks.c:1349`，当 `new_container == *container`（扩展未开启新块，仅返回原容器）时不 `break`，继续尝试后续扩展：
  ```c
  if (new_container && new_container != *container) {
    *container = new_container;
    break;
  }
  ```
  - **优点**：从根本上解决 `table` 扩展阻断所有后续块级扩展打断段落的问题。
  - **注意点**：需确认是否影响 `table` 扩展原有回归测试（如 `CMARK_NODE__TABLE_VISITED` 标记逻辑及所有 `ctest` 用例）。

### 4. 实施与验证记录

- **已实施**：采用底层根因修复方案，将 `third_party/cmark-gfm/extensions/table.c` 中 `try_opening_table_header()` 的 6 处失败分支返回值由 `parent_container` 改为 `NULL`（仅在成功将节点类型转为 `CMARK_NODE_TABLE` 后返回 `parent_container`），彻底消除 `table` 扩展提前中断 `blocks.c` 扩展链的问题。
- **单元测试**：已在 `tests/parser/ParserMathCodeTest.cpp` 新增 `testMathBlockAfterParagraphWithoutBlankLine()`，覆盖普通文本行与图片行紧接 `$$` 块级公式的场景（待 GitHub Actions 运行 CTest 验证）。
- **实际文档测试**：待下载云端编译产物后用 `IADC1_basic.md` 实测验证。

---

## M-02：`==高亮==` 语法默认关闭问题

### 1. 现状说明

Muffin 已完整实现 `==高亮==` 渲染与 HTML 导出，但默认关闭：
- `src/parser/MarkdownParser.h:25`：`bool enableHighlight = false;`
- `src/app/MarkdownSettings.cpp:15`：`settings.value(QStringLiteral("markdown/highlight"), false).toBool();`
- `src/app/PrefsMarkdownPage.cpp`：偏好设置页默认未勾选。

上游在 `MARKDOWN-TODO.md`（P0 第 3 项）中也已记录“评估是否默认开启高亮”。

### 2. 实施与验证记录

- **已实施**：已在源码层将 4 处默认值全部改为 `true`：
  - `src/parser/MarkdownParser.h`（`ParseOptions::enableHighlight = true`）
  - `src/app/MarkdownSettings.cpp`（`markdown/highlight` 默认值 `true`）
  - `src/app/PrefsMarkdownPage.cpp`（偏好设置复选框默认 `true`）
  - `src/projection/MarkdownHtmlSerializer.cpp`（HTML 导出读取 `markdown/highlight` 默认 `true`）
- **单元测试**：已同步更新 `tests/document/HighlightParseTest.cpp` 与 `tests/projection/MarkdownHtmlSerializerTest.cpp`（显式测试开关 `false` / `true` 两种状态）。

---

## M-03：修复表格内公式渲染错乱并优化表格样式（对齐 Typora）

### 1. 需求背景 / 问题现象
- 对比 Typora，Muffin 的表格渲染存在明显差异，且含数学公式的表格行会出现严重错乱（以 `IADC1_basic.md` 中第 192–197 行的表格为例）：
  - **第三行（数据第 2 行，原文第 195 行）完全错乱**：单元格中的 `$|E[k]|$ or $|\varepsilon[k]|$` 含有未转义的竖线 `|`，被表格解析器误当成列分隔符拆散成 `$`、`E[k]`、`or`、`\varepsilon[k]`、`$` 等错误单元格，导致整行后半部分列错位/丢失；
  - **第五行（数据第 4 行，原文第 197 行）公式未渲染**：单元格中的 `$E_{IADCN} = \dfrac{N!}{M_{OSR}^N} \cdot \Delta = \dfrac{2 \cdot N!}{M_{OSR}^N} \cdot \|E[k]\|_{\max}$` 显示为原始 LaTeX 源码而非渲染后的公式；
  - 整体表格列宽分配、单元格边距与视觉样式与 Typora 仍有差距。

### 2. 涉及模块与文件
- `third_party/cmark-gfm/extensions/table.c`（`row_from_string` / `scan_table_cell` 表格单元格按 `|` 切分逻辑）
- `third_party/cmark-gfm/extensions/math.c`（表格单元格内行内公式与 `\|` 转义交互）
- `src/parser/CmarkGfmParser.cpp`、`src/parser/CmarkNodeAdapter.cpp`
- `src/render/BlockLayoutBuilder.cpp`、`src/render/BlockLayout.cpp`（表格列宽分配、换行与主题样式）

### 3. 设计与修改方案
- **解析层（核心 Bug）**：在 `table.c` 扫描表格单元格时感知行内公式 `$...$` / `$$...$$` 边界（类似行内代码 `` `...` `` 的保护机制），避免将公式内的绝对值 `|x|` 误拆为表格列分隔符；同时排查并修复单元格内转义范数符号 `\|`（如 `\|E[k]\|_{\max}`）被反转义后破坏公式渲染的问题。
- **渲染与样式层**：对比 Typora 的表格排版策略，检查列宽计算（含行内数学公式宽度测量）、行高与单元格留白，使多列宽表格在视觉上更紧凑清晰。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：
  - `third_party/cmark-gfm/extensions/table.c`：新增行内数学边界感知（`parser_has_math_extension`、`find_inline_math_end` 含货币 `$250 | $80` 守卫、`scan_table_cell_math_aware`、`unescape_pipes(..., preserve_math_pipes)`），保护公式内 `|` 与 `\|`。
  - `src/parser/CmarkGfmParser.cpp`：修复 `escapeAwareFind` 对字面反斜杠（如 `\dfrac`、`\|`）的匹配，并让 `tableRowFieldRanges` / `annotateTableCellSourceRanges` 感知行内公式边界。
  - `src/parser/MarkdownSerializer.cpp`：更新 `escapeTableCell`，不再对已闭合 `$...$` / `$$...$$` 内部的 `|` 误转义。
  - `src/render/BlockLayoutBuilder.cpp`：重写 `tableColumnWidths` 列宽估算（`tableCellIntrinsicLineWidth` 使用 `mathRenderer_` 真实测量公式宽度，并将最小列宽下限从 `23%` 调整为按列数自适应）。
- 单元测试：已在 `tests/parser/ParserMathCodeTest.cpp` 新增 `testTableInlineMathWithPipesAndNorms()`（待云端 CTest 验证）。
- 实际文档测试：待云端编译后对照 Typora 检查 `IADC1_basic.md` 第 192–197 行表格。

---

## M-04：修复鼠标滚轮翻页呈“一段一段”卡顿跳动的问题

### 1. 需求背景 / 问题现象
- 使用鼠标滚轮上下翻阅文档时，页面明显呈“一段一段”的离散阶梯式跳动，缺乏流畅顺滑的滚动体验。

### 2. 涉及模块与文件
- `src/editor/EditorView.cpp`（`EditorView::wheelEvent`，第 1008–1024 行）
- `src/editor/EditorViewViewport.cpp`（视口滚动、滚动动画 `stopScrollAnimation` 及懒加载高度估算 `viewportEstimateTimer_`）

### 3. 设计与修改方案
- 检查 `EditorView::wheelEvent` 当前直接调用 `stopScrollAnimation()` + `QAbstractScrollArea::wheelEvent(event)` 的默认离散滚轮步进逻辑，评估引入平滑滚动插值动画（对连续滚轮刻度累加目标位移并进行缓动插值，同时保留触控板高精度 `pixelDelta` 直通）。
- 同步排查滚动过程中懒加载块高度重算（`viewportEstimateTimer_` / 锚点校正）是否加剧了分段跳动感，确保大文档滚动既平滑又不抖动。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：在 `src/editor/EditorView.h` / `EditorView.cpp` / `EditorViewViewport.cpp` 中为离散鼠标滚轮加入基于剩余位移的指数缓动平滑滚动（16ms `Qt::PreciseTimer`、`kTauMs = 42.0`、零延迟首帧步进，精确收敛到 `wheelLines * singleStep`），并与触控板 `pixelDelta`、惯性滚动、`Ctrl+滚轮` 缩放及代码块横向滚动互不干扰，与 `ScopedViewportPin` 锚点校正完全兼容。
- 单元测试：已更新 `tests/render/EditorViewLayoutTest.cpp` 的 `testEditorViewWheelNotchScrollsLinesOfText()`，校验离散滚轮首步平滑插值及最终精确收敛。
- 实际文档测试：待云端编译后在 10,000+ 字长文档中实测。

---

## M-05：优化 LaTeX `\underbrace`（及 `\overbrace`）渲染样式以对齐 Typora

### 1. 需求背景 / 问题现象
- 在包含 `\underbrace{...}_{...}`（及嵌套 `\underbrace`）的数学公式块中，Muffin 渲染出来的下花括号是一条被横向拉伸变形、弧度怪异且显模糊的曲线，非常难看；而 Typora（MathJax）渲染出的花括号两端圆角清晰、中间水平臂平直、中心尖角利落，整体美观度差距明显（见 `IADC1_basic.md` 第 330–331 行公式对比）。

### 2. 涉及模块与文件
- `src/math/MathBuilder.cpp`（`makeHorizBrace`、`makeHorizBraceSupSub`、`makeBraceGlyph`，第 1518 行起）
- `src/math/MathSvgGeometry.cpp`（可伸缩水平花括号 SVG 路径几何构造）
- `src/math/MathRenderNode.cpp` / `src/math/MathRenderer.cpp`（花括号绘制与抗锯齿/缩放逻辑）

### 3. 设计与修改方案
- 排查 `makeBraceGlyph` 与 `MathSvgGeometry` 当前绘制 `\underbrace` / `\overbrace` 的实现：确认是否因将固定 SVG 整体非等比水平拉伸导致圆角和尖角严重畸变。
- 改为标准的可伸缩三段/四段式花括号构造（固定比例的左右端点弯钩 + 固定比例的中间尖角 + 中间纯水平直线段按目标宽度伸缩），或使用 OpenType 数学字体伸缩字形组装，并调整线宽、高度、与主体公式及下标注释的间距，使视觉效果对齐 Typora / KaTeX 标准样式。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：
  - `src/math/MathSvgGeometry.h/.cpp`：扩展路径加载正则以支持 `doubleBrushStroke(...)`（`leftbracketover/under` 等），新增线程安全路径缓存 `cachedParsedPath` 与等比裁剪绘制 `paintSlicedPath(...)`。
  - `src/math/MathBuilder.cpp`：将 `makeBraceGlyph` 高度对齐 KaTeX 精确数值（`0.548em` / `0.440em` / `0.410em`）。
  - `src/math/MathRenderNode.cpp`：替换原有上下颠倒且拉伸变形的贝塞尔细线，改用 KaTeX 原生三段式（`leftbrace`/`midbrace`/`rightbrace` 与 `*under`）及两段式方括号填充矢量路径绘制。
- 单元测试：待云端 CTest 运行现有数学渲染几何测试验证。
- 实际文档测试：待云端编译后对照 Typora 检查 `IADC1_basic.md` 中单层及嵌套 `\underbrace` 公式。

---

## M-06：支持双击行内公式全选整段公式的 LaTeX 代码

### 1. 需求背景 / 问题现象
- 在 Typora 中，双击行内公式（`$...$` 或行内 `$$...$$` 中的内容）可以一次选中整段行内公式的 LaTeX 代码，便于快速复制或整段替换；而在 Muffin 中，双击仅按普通分词逻辑选中公式里的某一个局部单词/符号，无法像 Typora 一样一键全选整段行内公式内容。

### 2. 涉及模块与文件
- `src/editor/EditorView.cpp`（`EditorView::mouseDoubleClickEvent`，第 1209–1275 行）
- `src/projection/InlineProjection.cpp`（行内节点与显示偏移/源码偏移的双向映射）
- `src/document/MarkdownNode.h`（`InlineType::InlineMath` 范围信息）

### 3. 设计与修改方案
- 在 `EditorView::mouseDoubleClickEvent` 中，命中 `HitTestResult::Zone::Text` 或 `TableCell` 时，先检测当前 `hit.textOffset` / `hit.sourceOffset` 是否落在某个 `InlineType::InlineMath` 节点内部。
- 若处于行内公式内部（无论点击触发的是渲染态还是源码展开态），优先将选区直接设为该行内公式的完整 LaTeX 内容范围（不包含外层 `$` / `$$` 定界符，与 Typora 行为一致），并确保拖拽扩选与后续按键覆盖/复制行为正常。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：
  - `src/render/InlineLayout.h/.cpp`：新增 `InlineMathRange`、`inlineMathRangeAtLocalPos()` 与 `inlineMathRangeAtSourceOffset()`，同时支持渲染态 `MathAtom` 与展开态 `OpenMarker`/`Text`/`CloseMarker`，并正确转换布局/投影偏移。
  - `src/editor/EditorView.cpp`：在 `mouseDoubleClickEvent()` 中同时覆盖普通文本块与表格单元格，双击行内公式直接选中完整 LaTeX 主体并保持公式处于展开编辑态。
- 实际文档测试：待云端编译后在正文、列表、表格单元格中实测双击 `$...$` 与 `$$...$$`。

---

## M-07：修复文档末尾标题下方空白处插入代码块/数学块时错误拆分标题的 Bug

### 1. 需求背景 / 问题现象
- 在文档最末尾的二级标题（如 `IADC1_basic.md` 最后一行 `## Idle Tone Issue`）下方空白处用鼠标点击，然后按 `Ctrl+Shift+M`（插入数学块）或 `Ctrl+Shift+K`（插入代码块），编辑器没有在标题下方新起一块，而是把原标题拆裂为：上方孤立的 `##` 段落 + 中间空块 + 下方 `Idle Tone Issue` 二级标题。

### 2. 涉及模块与文件
- `src/editor/EditorView.cpp`（鼠标点击文档末尾空白区域的 `hitTest` 光标落点逻辑）
- `src/commands/ParagraphController.cpp`（`insertCodeBlockWithSplit` 第 796–835 行，以及数学块插入的同类拆分逻辑）
- `src/app/CommandDeclarations.cpp`（`Ctrl+Shift+M` / `Ctrl+Shift+K` 命令分发）

### 3. 设计与修改方案
- **两层根因联合排查与修复**：
  1. **命中测试与末尾点击**：当鼠标点击文档最后一个块下方的空白区域时，光标落点应落在最后一块的**末尾**（或自动创建/定位到末尾空行），而不是落到最后一行标题内容的偏移 `0`（即 `## ` 之后、`Idle Tone Issue` 之前）。
  2. **标题首部拆分保护**：在 `ParagraphController::insertCodeBlockWithSplit` 及对应数学块插入函数中，当光标位于标题块首部（`contentOffset == 0`）或末尾（`contentOffset == contentText.size()`）时，不应在无内容的一侧留下孤立的 `headingPrefix`（如裸 `## `），而应干净地在标题前或标题后插入新块。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：在 `src/commands/ParagraphController.cpp` 中：
  - `toggleCodeBlock()` 与 `toggleFormulaBlock()` 优先检查 `cursor.afterBlock`，命中末尾虚拟光标时直接调用 `insertBlockAfterNode()` 追加新块；
  - `resolveBlockContext()` 为 `sourceOffset < 0` 补充回退定位；
  - `insertCodeBlockWithSplit()` 与 `insertFormulaBlockWithSplit()` 对标题首部（`contentOffset == 0`）与末尾（`contentOffset == contentText.size()`）进行保护，避免产生孤立 `## `。
- 实际文档测试：待云端编译后在 `IADC1_basic.md` 末尾 `## Idle Tone Issue` 下方实测 `Ctrl+Shift+K` 与 `Ctrl+Shift+M`。

---

## M-08：支持可折叠的代码块

### 1. 需求背景 / 问题现象
- 技术笔记中常嵌入数百行的脚本代码（例如 `IADC1_basic.md` 中超过 350 行的 Python 绘图代码），浏览和编辑上下文时占据大量纵向空间，希望像部分现代编辑器一样支持对代码块进行一键折叠/展开。

### 2. 涉及模块与文件
- `src/blocks/code/CodeFenceController.h` / `src/blocks/code/CodeFenceController.cpp`
- `src/render/BlockLayoutBuilder.cpp`、`src/render/BlockLayout.cpp`
- `src/editor/EditorView.cpp`（代码块顶部工具栏/折叠按钮绘制与点击交互）
- `src/app/DocumentTab.cpp`（折叠状态的会话级维护，不污染原始 `.md` 文件内容）

### 3. 设计与修改方案
- 在代码块悬浮控件/标题栏增加折叠/展开按钮，折叠时仅显示单行摘要条（如语言标签 + 行数统计，例如 `python · 350 lines`），展开后恢复完整代码块编辑。
- 折叠状态保存在内存/视图层（按块 ID 或内容锚点映射），**不修改底层 Markdown 源码**，保持 `.md` 文件纯洁；同时支持超过指定行数时可选自动折叠，以及查找定位命中折叠代码块内部时自动展开。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：
  - `src/editor/CursorPosition.h`、`src/render/BlockLayout.h/.cpp`、`BlockLayoutGeometry.cpp`、`BlockHeightEstimator.h/.cpp`、`BlockLayoutBuilder.h/.cpp`、`DocumentLayout.h/.cpp`：为普通围栏代码块新增右上角折叠按钮（`▾`）与折叠摘要条（`▸ lang · N line(s)`），折叠态跳过语法高亮与排版以节省大代码块开销，且完全不改动 `.md` 源码。
  - `src/editor/CodeCopyButton.cpp`、`CodeLanguageEditor.cpp`、`EditorView.h/.cpp`、`EditorViewPaint.cpp`：调整复制按钮位置避免遮挡折叠按钮，视图层维护 `collapsedCodeBlocks_` 状态，支持点击展开/折叠，以及搜索/选区落入折叠块内部时自动展开。
- 实际文档测试：待云端编译后使用 `IADC1_basic.md` 中 350+ 行 Python 代码块实测。

---

## M-09：修复双击选中单词按 `Ctrl+B` 加粗（及同类快捷键）导致文档视口异常翻动的 Bug

### 1. 需求背景 / 问题现象
- 在长文档中双击选中某个单词后，按下 `Ctrl+B` 加粗，在格式生效的同时，文档视口会发生异常跳动/翻滚，无法稳稳停留在当前阅读位置；需要一并排查所有同类行内格式化快捷键（如 `Ctrl+I` 斜体、行内代码、删除线、高亮、下划线、行内公式等）是否存在相同问题。

### 2. 涉及模块与文件
- `src/commands/StylizeController.cpp`（`toggleBold`、`toggleItalic`、`toggleCode`、`toggleStrikethrough`、`toggleInlineMath`、`toggleUnderline`、`toggleStyle` 等）
- `src/app/RenderEditorBackend.cpp`、`src/app/MainWindowSignalBinder.cpp`（编辑后触发 `scrollToCursorCentered` / `scrollToCursorCenteredAnimated` / `ensureCursorVisible` 的信号链）
- `src/editor/EditorView.cpp`、`src/editor/EditorViewViewport.cpp`（局部编辑重建布局后的视口滚动位置与锚点保持逻辑）

### 3. 设计与修改方案
- 追踪 `StylizeController::toggleStyle` 触发文档变更后的完整回调链路，定位视口跳动的直接原因（重点检查：局部重排是否触发了全量滚动条重置、懒加载未构建块高度估算偏移未做视口锚点补偿、或是非打字机模式下错误触发了居中滚动/`ensureCursorVisible` 误判光标越界）。
- 统一在行内样式切换与同类的本地块内编辑路径中保持当前视觉锚点稳定：只要光标/选区原本位于当前视口内，执行 `Ctrl+B` 等格式快捷键后页面不得产生明显跳动；同步排查所有 `StylizeController` 快捷键并统一修复。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：
  - `src/commands/StylizeController.cpp`：`applyStyleDelta()` 自动补充祖先容器（`List`/`ListItem`/`BlockQuote`/`Table`/`TableRow`）的 `LocalEditNodeHint`，防止嵌套块行内格式化导致顶层 `NodeId` 重生。
  - `src/editor/EditorView.h`、`EditorViewViewport.cpp`：为 `ViewportAnchor` 增加 `sourceOffset` 与 `slotIndex` 回退，即使 `NodeId` 变化也能保持视口锚点稳定。
  - `src/editor/EditorView.cpp`：`refreshBlocksInternal()` 仅在 `BlockUpdateReason::Content` 时执行 `ensureCursorVisible()`，避免选区刷新阶段抢先滚动。
  - `src/app/DocumentTab.cpp`：`ensureRenderViewCurrent()` 在渲染模式下也保留并恢复 `ViewportPosition`，防止全量重解析引发视口跳动。
- 实际文档测试：待云端编译后在 `IADC1_basic.md` 中后段双击选词测试 `Ctrl+B` / `Ctrl+I` / 行内代码等全部行内快捷键。

---

## M-10：增强 `Ctrl+F` 查找栏（全文档高亮所有匹配项 + 一键切换替换模式，对齐 Typora）

### 1. 需求背景 / 问题现象
- 使用 `Ctrl+F` 启动查找功能并输入关键词后：
  1. **缺少全局匹配高亮**：当前只能通过点击“上一个 / 下一个”按钮选中单个当前命中项，无法在整篇文档中将所有查找到的匹配内容以浅黄色背景高亮显示（无法一眼看清所有出现位置）；
  2. **查找界面无法直接切换进入替换**：当前 `Ctrl+F` 唤出的查找栏仅显示查找行，界面上没有展开/切换至“替换”功能的入口按钮（必须另行记忆替换快捷键或从菜单进入），而 Typora 中在 `Ctrl+F` 查找栏即可直接切换展开替换栏。

### 2. 涉及模块与文件
- `src/editor/FindBarWidget.h` / `src/editor/FindBarWidget.cpp`（已有 `replaceRow_` 与 `setReplaceVisible(bool)`，需增加展开/折叠替换行的切换按钮及对应交互）
- `src/app/MainWindowFind.cpp`（`showMatch`、`performFind`、`hideFindBar`，当前仅选中 `results.selectedMatch`，未向视图下发全部匹配范围列表）
- `src/editor/DocumentSearch.h` / `src/editor/DocumentSearch.cpp`（`SearchResults` 匹配集合与大文档异步搜索/取消机制）
- `src/editor/EditorView.cpp`、`src/render/BlockLayout.cpp`、`src/render/InlineLayout.cpp`（渲染视图中绘制所有匹配项的浅黄色高亮背景，并与当前激活匹配项区分高亮色）
- `src/editor/SourceEditorWidget.cpp` / `src/editor/VirtualSourceEdit.cpp`（源码模式同步支持全匹配项浅黄色高亮）

### 3. 设计与修改方案
- **全文档匹配项浅黄色高亮**：
  - 在查找执行后，将匹配结果区间列表（或按当前视口可见块范围惰性投影/二分查找命中区间，避免超长文档一次性构建全量高亮导致卡顿）传递给 `EditorView`（以及源码视图 `SourceEditorWidget`）。
  - 在绘制层对所有匹配项绘制浅黄色背景（例如柔和的浅黄半透明底色，并兼顾深色主题配色），当前选中的匹配项使用更醒目的高亮/选区色加以区分；关闭查找栏（`hideFindBar`）或清空搜索词时立即清除高亮。
  - 注意与 `InlineProjection` 双向偏移映射配合，正确处理行内格式、代码块、表格单元格与数学块中的匹配位置。
- **`Ctrl+F` 查找栏内置替换切换入口**：
  - 复用 `FindBarWidget` 中已实现的 `replaceRow_` 和 `setReplaceVisible(bool)`，在查找栏左侧或右侧增加一个“展开/收起替换”切换按钮（含 tooltip 与 i18n 翻译），点击后在当前 `Ctrl+F` 面板内直接展开/收起替换输入行与“替换 / 全部替换”按钮，展开时自动聚焦或保留当前搜索词。

### 4. 是否向上游提交 PR
- [x] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- **已实施**：
  - `src/editor/FindBarWidget.h/.cpp`：在查找栏左侧新增 `replaceToggleButton_`（`▸`/`▾`）一键展开/收起替换行，新增 `findQueryChanged()` 信号并支持在未定位激活项时显示 `0/N` 总匹配数。
  - `src/document/SourceRangeUtil.h`、`src/editor/BlockEditContext.cpp`、`src/render/BlockLayout.h/.cpp`、`BlockLayoutGeometry.cpp`、`BlockLayoutBuilder.cpp`：新增 `BlockLayout::sourceRangeRects()`，覆盖段落、标题、列表、表格单元格、代码块、编辑态数学/HTML块与定义块。
  - `src/editor/EditorView.h/.cpp`、`EditorViewPaint.cpp`、`VirtualSourceEdit.h/.cpp`、`SourceEditorWidget.h/.cpp`：在渲染视图与源码视图均实现按可见块二分定位并绘制浅黄色全匹配高亮（当前激活项使用更深的琥珀高亮色，同时适配浅/深色主题）。
  - `src/app/MainWindow.h`、`MainWindowFind.cpp`、`MainWindowSignalBinder.cpp`：实现输入关键词实时异步全文档高亮（`refreshFindHighlights`），在关闭查找栏、清空搜索词、正则错误或文档修改时即时清除过期高亮。
- 实际文档测试：待云端编译后在 10,000+ 字长文档中用 `Ctrl+F` 实测全局高亮、流畅滚动及一键展开替换。

---

## 后续新增修改记录模板

以后每新增一个想要定制的功能或修复，可复制以下模板追加在下方：

```markdown
## M-0X：<修改标题>

### 1. 需求背景 / 问题现象
- 描述你在日常写作（如 Typora 迁移、长文档编辑、LaTeX 公式等）中遇到的具体痛点。

### 2. 涉及模块与文件
- `src/...`

### 3. 设计与修改方案
- 具体修改思路与边界情况。

### 4. 是否向上游提交 PR
- [ ] 通用 Bug 修复 / 合理增强（适合单独切分支提 PR）
- [ ] 强个人偏好定制（仅保留在个人长期分支）

### 5. 验证记录
- 单元测试：
- 实际文档测试：
```

---

## 附：Windows 本地构建速查

```powershell
# 1. 安装构建期 Python 依赖（首次）
python -m pip install --upgrade conan
python -m pip install -r requirements-build.txt

# 2. 检测 Conan 配置（首次）
conan profile detect --force

# 3. 安装依赖（锁定 conan.lock 版本）
conan install . --lockfile=conan.lock -s build_type=Release -s compiler.cppstd=20 --build=missing

# 4. 配置、编译与测试
cmake --preset conan-default
cmake --build --preset conan-release
ctest --preset conan-release --output-on-failure

# 5. 生成可运行的独立分发目录
cmake --build --preset conan-release --target dist
.\build\dist\Muffin.exe
```
