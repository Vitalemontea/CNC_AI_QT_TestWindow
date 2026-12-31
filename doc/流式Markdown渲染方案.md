# 流式 Markdown 渲染方案（C++ / Qt Widgets）

## 1. 目标

在 C++ Qt Widgets 应用中，基于 `QTextBrowser` 实现一个**边接收字节流边渲染 Markdown** 的控件。字节流来自网络、进程管道或任意异步数据源，内容为 UTF-8 编码的 Markdown 文本。要求：

- 接收过程中界面持续更新，不卡顿。
    
- 流式过程中尽早呈现基本结构（标题、列表、代码块等），而非等到结束才"突变"。
    
- 流结束时保证最终渲染完整、正确。
    
- 兼容旧版 Qt（5.14 以下无 `setMarkdown()`，走 Markdown→HTML 路径）。
	
---

## 2. 设计原则

1. **字节到达与渲染解耦**：数据到达时只做缓冲与计时器重置，不做解析。
    
2. **防抖合并**：用单次触发定时器把高频数据块合并为低频渲染，间隔可配置，默认 33ms（约 30 FPS），弱性能设备可放宽至 50–80ms。
    
3. **结构边界触发全量重建**：仅当新增内容包含 Markdown 结构标记时，才对累积全文做完整解析；纯文本增量走轻量追加路径。
    
4. **流结束强制定稿**：收到结束信号时必须做一次完整解析，确保跨块语法（引用式链接、嵌套结构）正确。
    
5. **文档规模可控**：对累积文本和文档长度设上限，超限时截断或分段，防止长期运行导致布局变慢。
    

---

## 3. 组件与职责

### 3.1 `StreamMarkdownView`（继承 `QTextBrowser`）

对外暴露的控件类，职责：

- 接收字节流数据（`appendBytes`）
    
- 接收流结束/中断信号（`finishStream` / `abortStream`）
    
- 内部维护累积缓冲区、防抖定时器、渲染状态
    
- 负责最终渲染与滚动跟随
    

### 3.2 内部状态

实现者需维护以下逻辑状态（命名自定）：

|状态|含义|
|---|---|
|累积原始 Markdown 文本|所有已接收字节解码后的完整内容|
|上次已渲染内容快照|用于计算增量 delta|
|防抖定时器|单次触发，可重置|
|流结束标志|防止结束后的定时器回调重复渲染|
|结构变化待处理标志（可选）|若实现选择延迟重建|

### 3.3 外部依赖

- Markdown→HTML 转换库：`md4c`。
    
- 库已放在AITestWindow/lib/md4c/aarch64中，头文件在AITestWindow/include/md4c
---

## 4. 接口框架

以下为建议的公开接口与内部函数划分，实现者可调整签名，但语义应保持一致。

### 4.1 公开接口
class StreamMarkdownView : public QTextBrowser
{
public:
    explicit StreamMarkdownView(QWidget *parent = nullptr);
    // 接收一段字节流（UTF-8），可多次调用
    void appendBytes(const QByteArray &data);
    // 流正常结束：触发最终完整渲染
    void finishStream();
    // 流被中断/取消：停止计时器，保持当前显示，不做最终渲染
    void abortStream();
    // 配置防抖间隔（毫秒），默认 33
    void setDebounceInterval(int ms);
    // 配置累积文本上限（字符数），0 表示不限制
    void setMaxAccumulatedLength(int chars);
};

### 4.2 内部函数划分

|函数|职责|
|---|---|
|`onDebounceTimeout()`|定时器到期回调：计算 delta，判断结构标记，选择重建或追加|
|`hasStructuralMarker(delta)`|检测增量中是否含标题/代码围栏/列表/引用/表格分隔/水平线等行首标记|
|`renderFullMarkdown()`|对累积全文做完整解析并渲染（`setMarkdown` 或 `setHtml`）|
|`appendPlainTextDelta(delta)`|纯文本增量路径：用 `QTextCursor` + `beginEditBlock/endEditBlock` 追加|
|`scrollToBottomIfNeeded()`|仅在用户原本位于底部时自动跟随滚动|
|`convertMarkdownToHtml(md)`|旧版 Qt 路径：调用第三方库转换（Qt 5.14+ 可省略）|

---

## 5. 行为规格

### 5.1 `appendBytes(data)`

- 将 `data` 按 UTF-8 解码并追加到累积缓冲区。
    
- 重置防抖定时器（若已运行则重新计时）。
    
- **不得**在此函数内做任何 Markdown 解析或 UI 渲染。
    
- 若累积长度超过上限，按策略截断（见 5.6）。
    

### 5.2 `onDebounceTimeout()`

- 若流已结束，直接返回（由 `finishStream` 负责最终渲染）。
    
- 计算自上次渲染以来的增量 delta。
    
- 若 delta 为空，直接返回。
    
- 调用 `hasStructuralMarker(delta)`：
    
    - 为真 → `renderFullMarkdown()`（全文重建）
        
    - 为假 → `appendPlainTextDelta(delta)`（轻量追加）
        
- 更新"上次已渲染内容快照"。
    
- 渲染后调用 `scrollToBottomIfNeeded()`。
    

### 5.3 `hasStructuralMarker(delta)`

逐行检查增量内容，命中以下任一即返回真：

- 行首为 `#`、`##`、`###` 等标题标记
    
- 行首为 ` ``` `（代码围栏）
    
- 行首为 `-`、`*`、`+`、`>`（列表/引用）
    
- 行首为数字加 `.`（有序列表）
    
- 行内含 `|---` 或 `| ---`（表格分隔行）
    
- 行首为 `---`、`***`、`___`（水平线）
    

实现者可扩展此列表，但不得遗漏上述基本类型。

### 5.4 `renderFullMarkdown()`

- 调用 `convertMarkdownToHtml()` 后 `setHtml()`。
    
- 渲染完成后更新快照、滚动跟随。
    

### 5.5 `appendPlainTextDelta(delta)`

- 使用 `QTextCursor` 定位到文档末尾。
    
- 用 `beginEditBlock()` / `endEditBlock()` 包裹插入操作，合并为一次布局更新。
    
- 插入后更新快照、滚动跟随。
    

### 5.6 `finishStream()` / `abortStream()`

- `finishStream()`：置流结束标志，停止定时器，强制调用一次 `renderFullMarkdown()`，确保最终格式正确。
    
- `abortStream()`：置流结束标志，停止定时器，**不**强制渲染，保持当前显示。
    

### 5.7 滚动跟随策略

- 在渲染/追加前记录滚动条是否位于底部（阈值可设为距最大值若干像素）。
    
- 仅当原本位于底部时才在更新后滚动到底部；用户主动上翻时不打断阅读。
    

### 5.8 内容上限策略

- 累积文本超过 `maxAccumulatedLength` 时，从头部截断（保留最近内容），或按段落边界截断，避免截断在 Markdown 结构中间。
    
- 文档渲染后若仍过大，可考虑分段显示（超出本文档范围，实现者按需取舍）。
    

### 5.9 编码与边界情况

- 字节流可能在一个 UTF-8 多字节字符中间被切分：实现者应使用 `QTextCodec`/`QStringDecoder` 做**流式解码**，保留未完成字节，而非每次 `fromUtf8` 独立解码。
    
- 流可能为空、可能只含空白、可能包含 Windows 换行（`\r\n`）：实现应容错。
    
- 多次调用 `finishStream()` 应幂等。
    

---

## 6. 工作流程

text

字节流到达
    │
    ▼
appendBytes(data)
    ├── 流式解码 → 追加到累积缓冲区
    ├── 超限截断（如配置）
    └── 重置防抖定时器
            │
            ▼ (静默期达到间隔)
    onDebounceTimeout()
            ├── 流已结束？→ 返回
            ├── 计算 delta
            ├── hasStructuralMarker(delta)?
            │       ├── 是 → renderFullMarkdown()   （全文解析）
            │       └── 否 → appendPlainTextDelta() （游标追加）
            ├── 更新快照
            └── scrollToBottomIfNeeded()
流结束信号
    │
    ▼
finishStream()
    ├── 置结束标志
    ├── 停止定时器
    ├── renderFullMarkdown()  （最终定稿）
    └── 更新快照

---

## 7. 性能约束

- 字节到达路径（`appendBytes`）不得触发解析或布局，开销应为 O(数据长度)。
    
- 全文解析频率上限：每防抖间隔最多一次。
    
- 纯文本追加路径使用 `beginEditBlock/endEditBlock`，避免逐字符重排。
    
- 长期运行场景必须启用内容上限，防止 `QTextDocument` 无限膨胀。
    

---

## 8. 验收标准

1. 高频字节流（如每秒数百块）下，界面持续更新且无明显卡顿。
    
2. 流式过程中，标题、列表、代码块等结构在数据到达后一个防抖周期内可见。
    
3. 流结束后，最终渲染与一次性 `setMarkdown(完整文本)` 的结果一致。
    
4. 用户上翻阅读时，新数据到达不强制滚动到底部；用户位于底部时自动跟随。
    
5. 流在 UTF-8 多字节字符中间被切分时，不出现乱码或替换字符。
    
6. 长时间流式输出下，文档长度受上限约束，性能不退化。
    
7. `abortStream()` 后不再有定时器回调触发渲染。
    

---

## 9. 实现者需自行决策的点

- 防抖间隔的默认值与可配置范围。
    
- 结构标记检测的完整集合与匹配策略（行首正则或前缀判断）。
    
- 内容上限的截断粒度（字符数 / 行数 / 段落边界）。
    
- 流式 UTF-8 解码器的具体选型（`QTextCodec` 或 `QStringDecoder`）。
    
- 是否在结构重建时保留滚动位置、是否做渲染节流之外的额外优化。