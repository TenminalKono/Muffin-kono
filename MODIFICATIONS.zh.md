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
| **M-01** | 修复紧跟段落后的 `$$` 块级数学公式无法渲染的 Bug | Bug 修复 | 待实施 | 本地修复 + 建议向上游提交 PR |
| **M-02** | `==高亮==` 语法默认开启评估 | 配置 / 默认值 | 待决定 | 可先在设置页开启；如需源码默认开启再改 |
| **M-03** | *（预留：后续个人定制需求）* | 功能 / 体验 | 规划中 | 视通用性决定是否仅保留在个人分支 |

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

### 4. 验证计划

1. 在 `tests/parser/ParserMathCodeTest.cpp` 中新增单元测试：
   - 普通文本段落紧接 `$$` 多行公式块（无空行），验证解析为 `BlockType::MathBlock`；
   - 图片段落（`![alt](img.png)`）紧接 `$$` 多行公式块（无空行），验证解析为 `BlockType::MathBlock`；
   - 列表项内段落紧接 `$$` 公式块，验证解析正确；
   - 同时开启 `enableTable = true` 与 `enableMath = true`，验证 GFM 表格解析与上述公式块均不回归。
2. 运行全量测试与实文档验证：
   ```powershell
   cmake --build --preset conan-release
   ctest --preset conan-release --output-on-failure
   cmake --build --preset conan-release --target dist
   ```
3. 使用 `.\build\dist\Muffin.exe` 打开长文档（如 `IADC1_basic.md`）确认所有公式块、表格、图片与高亮渲染正常。

---

## M-02：`==高亮==` 语法默认关闭问题

### 1. 现状说明

Muffin 已完整实现 `==高亮==` 渲染与 HTML 导出，但默认关闭：
- `src/parser/MarkdownParser.h:25`：`bool enableHighlight = false;`
- `src/app/MarkdownSettings.cpp:15`：`settings.value(QStringLiteral("markdown/highlight"), false).toBool();`
- `src/app/PrefsMarkdownPage.cpp`：偏好设置页默认未勾选。

上游在 `MARKDOWN-TODO.md`（P0 第 3 项）中也已记录“评估是否默认开启高亮”。

### 2. 处理方案

- **零代码改动（推荐）**：直接在 Muffin 的 **偏好设置 → Markdown → 扩展语法** 中勾选 **高亮 (`==key==`)** 即可永久生效。
- **若需源码层默认开启**：将上述 3 处默认值改为 `true`（注意先检查现有单元测试是否断言 `enableHighlight` 默认为 `false`）。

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
