# AITestWindow 技术文档

| 文档项 | 内容 |
| --- | --- |
| 文档版本 | **v1.1**（修订完成，待提交并打 tag `doc-v1.1`） |
| 发布日期 | 2026-12-31 |
| 对应代码基线 | 基于 `ba03881`（`doc fix`，其父提交 `35dbd59` 为 tag `doc-v1.0`）的工作区修改：新增 `StreamMarkdownView` 流式 Markdown 渲染（含受控内联颜色）并接入 `chat`；代码提交与 tag `doc-v1.1` 待完成 |
| 文档位置 | `doc/AITestWindow_TECHNICAL_DOC.md`（随 Git 跟踪；远端 `origin` 为 `https://github.com/Vitalemontea/CNC_AI_QT_TestWindow.git`） |
| 版本管理与迭代契约 | 见第 10 章 |

## 程序信息

- **项目名称**：AITestWindow（GSK-AgentC 本地 Qt 测试窗口）
- **一句话定位**：运行在开发板上的 Qt Widgets 桌面窗口，直接通过 `QProcess` 驱动本机 `gsk-agentc` 后端，完成会话管理、流式 Markdown 问答、Think 与工具调用展示、停止生成和历史回显。
- **技术栈**：C++11、Qt Widgets（目标板 Qt 5.3.2，兼容主机 Qt 5）、qmake、`QProcess`、JSON Lines（JSONL）、本地 C 后端 `gsk-agentc`、md4c 0.5.3（`md4c-html`，随仓库提供的 ARM64 动态库，输出经标签白名单过滤并支持受控内联颜色）；代理仅通过子进程环境变量 `https_proxy` 注入。
- **代码/目录结构（当前工作区快照）**：

```text
/home/gsk/cncAI/TestWindowQT/          # Git 仓库根目录（origin: github.com/Vitalemontea/CNC_AI_QT_TestWindow.git；main 跟踪 origin/main，HEAD ba03881）
├── .git/                         # Git 版本库
├── .gitignore                    # 忽略 .workbuddy、build-AITestWindow-E2000Q-Release、build-AITestWindow-unknown-Debug
├── AITestWindow/
│   ├── AITestWindow.pro          # qmake 工程定义（含 md4c 头文件/库链接与 rpath）
│   ├── AITestWindow.pro.user     # Qt Creator 本机 kit / 构建配置
│   ├── main.cpp                  # 程序入口、命令行参数解析
│   ├── mainwindow.cpp            # 主窗口控制逻辑、进程管理、协议解析、Markdown 喂流
│   ├── mainwindow.h              # MainWindow 类声明与状态字段
│   ├── mainwindow.ui             # 全部界面控件与布局（chat 提升为 StreamMarkdownView）
│   ├── streammarkdownview.h      # 流式 Markdown 控件声明
│   ├── streammarkdownview.cpp    # 流式 Markdown 控件实现（防抖/增量/全文渲染/颜色标签白名单）
│   ├── include/md4c/             # md4c 头文件（md4c.h、md4c-html.h）
│   └── lib/md4c/                 # md4c 平台库根目录（由 .pro 的 MD4C_PLATFORM 宏条件选择）
│       ├── aarch64/              # ARM64 动态库（libmd4c.so.0.5.3、libmd4c-html.so.0.5.3 及符号链接）
│       └── mingw32/              # MinGW32 预留目录（当前为空，待放 Windows 库）
├── doc/                          # 技术文档目录（随 Git 跟踪）
│   ├── AITestWindow_TECHNICAL_DOC.md   # 本文档，当前版本 v1.1（待提交并打 tag）
│   └── 流式Markdown渲染方案.md          # 本控件的需求与行为规格
├── build-AITestWindow-E2000Q-Release/  # 目标板交叉构建产物（Git 忽略）
├── build-AITestWindow-unknown-Debug/   # 主机调试构建产物（Git 忽略）
└── .workbuddy/                   # 工作区记录/记忆（非程序运行依赖，Git 忽略）
```

- **核心入口文件与关键模块（可粘贴）**：

```cpp
// 文件：AITestWindow/main.cpp
QTextCodec::setCodecForLocale(QTextCodec::codecForName("UTF-8"));
QApplication a(argc, argv);
QApplication::setApplicationName("gsk-agentc-test");
QCommandLineParser parser;
const QByteArray envPrefix = qgetenv("GSK_AGENTC_HOME");
QString prefix = envPrefix.isEmpty() ? QStringLiteral("/opt/gsk-agentc")
                                     : QString::fromLocal8Bit(envPrefix);
parser.addOption(QCommandLineOption("agent", QStringLiteral("Local C backend executable"),
                                    "file", QDir(prefix).filePath("bin/gsk-agentc")));
parser.addOption(QCommandLineOption("config", QStringLiteral("Local agent.conf"),
                                    "file", QDir(prefix).filePath("config/agent.conf")));
parser.process(a);
MainWindow w(parser.value("agent"), parser.value("config"));
w.show();
return a.exec();
```

```cpp
// 文件：AITestWindow/mainwindow.cpp（关键模块声明节选）
// 代理环境：每次启动重建子进程环境
void applyProxyEnvironment(QProcess *process, bool useProxy);
// 发送问题 / 中文键盘回车激活 / 历史与列表查询
void sendQuestion();
bool activateWithEnter(QWidget *focus);
void beginQuery(Query kind);          // Query::Sessions | Query::History
// JSONL 行缓冲解析与事件分发
bool consume(QByteArray &buffer, const QByteArray &data,
             const std::function<void(const QJsonObject &)> &receive);
void onAgentEvent(const QJsonObject &event);
void onQueryEvent(const QJsonObject &event);
```

```cpp
// 文件：AITestWindow/streammarkdownview.h（公开接口）
class StreamMarkdownView : public QTextBrowser {
public:
    void appendBytes(const QByteArray &data); // 追加 UTF-8 Markdown 字节，不解析
    void finishStream();                      // 流结束：强制全文渲染
    void abortStream();                       // 流中断：停防抖，保持当前显示
    void setDebounceInterval(int ms);         // 默认 33 ms
    void setMaxAccumulatedLength(int chars);  // 默认 200000 字符，0=不限
    void clear();                             // 会话清空时重置缓冲/解码器/文档
};
```

- **部署方式**：使用 `/opt/arm64-qt-5.3.2/bin/qmake`（E2000Q arm64 kit）或 Qt Creator 交叉构建生成 `AITestWindow` 可执行文件，拷贝/烧录到目标板运行；链接后的程序运行时依赖同目录的 `libmd4c-html.so.0`、`libmd4c.so.0`（构建脚本通过 `QMAKE_POST_LINK` 自动复制到构建输出目录，rpath 为 `$ORIGIN`），需与可执行文件一并部署。后端需位于 `/opt/gsk-agentc/bin/gsk-agentc`、配置位于 `/opt/gsk-agentc/config/agent.conf`（可用 `--agent`、`--config` 或 `GSK_AGENTC_HOME` 覆盖）。具体烧录/打包流程待确认。
- **我已知的疑点/重点**：
  - Qt 不再调用 `start.sh`，而是直接启动 `gsk-agentc`，代理仅作为聊天子进程环境变量注入；`--list`/`--history` 显式清除代理。
  - 右侧为 `QStackedWidget`：默认显示 `Quick Questions` 预设列表，Think/工具面板默认隐藏，可通过 `Show Details` 切换。
  - 界面文字除两条中文预设问题外均为英文 ASCII；目标板中文字体显示效果待上板确认。
  - 全键盘可用：按钮/列表/输入框都支持回车触发，启动后焦点在输入框。
  - `chat` 已由 `QPlainTextEdit` 改为提升的 `StreamMarkdownView`（`QTextBrowser` 子类），回答/历史用 md4c 流式渲染 Markdown；`think`/`toolDetails` 仍为纯文本；md4c 输出经标签白名单过滤，仅放行 `<font color="#RRGGBB">`、`<span style="color:#RRGGBB">` 等受限内联颜色标签及 Markdown 自身生成的标签，其余原始 HTML 转义显示、不生效。
  - 工作区当前未包含 `QT_INTEGRATION.md`、`start.sh`、`agent.conf`，接口契约依据此前提供的对接文档，配置与部署细节需确认。

---

## 程序概览

开发板 Qt 窗口，用 QProcess 驱动本地 gsk-agentc 后端：会话管理、流式 Markdown 问答、Think/工具、停止与历史；聊天进程按需注入 https_proxy，查询不联网。经 stdin/stdout 以 JSONL 交互，收到 session 后发送问题，answer 由 StreamMarkdownView（md4c、33ms 防抖、受控颜色标签）流式渲染并定稿。

---

## 1. 定位与适用场景

### 1.1 定位

`AITestWindow` 是 GSK-AgentC 本地后端的人机交互测试壳，不是服务端组件：

- **同机进程集成**：Qt 与 `gsk-agentc` 运行在同一台开发板上，不经过 HTTP/Socket，Qt 直接创建子进程并读写其 `stdin`/`stdout`。
- **面向无鼠标操作**：所有操作均可通过键盘完成，`Tab` 切换焦点，`Enter` 激活按钮/列表项/发送问题；当前焦点控件有蓝色高亮框。
- **面向离线/受限网络的开发板**：聊天进程可注入 `https_proxy` 走主机侧 CONNECT 代理访问模型服务；会话列表、历史读取等离线命令不注入代理。
- **只读展示历史**：查看历史、刷新列表、切换会话只调用 `--list`/`--history`，不会自动调用模型或续跑未完成轮次。

### 1.2 适用场景

- 开发板上验证 `gsk-agentc` 的 JSONL 协议、会话持久化、Think 流式输出、工具调用展示。
- 没有鼠标或键鼠不全的现场，用键盘完成新建会话、选择预设问题、发送、停止与切换。
- 通过代理访问 DeepSeek 等模型服务的离线开发板环境。
- 需要直观看到 Think/工具调用明细的联调排障场景。

### 1.3 不适用/边界

- 不替代正式客户端：仅 md4c GFM 基础 Markdown 子集，无代码语法高亮、无图片拉取、无多行编辑、无设置界面、无运行时配置代理地址的 UI。
- 不管理后端数据库、配置内容或 API Key；Qt 只传递 `agent.conf` 路径。
- 不提供 HTTP API、IPC 服务或跨机通信。
- 不支持同一窗口内并行生成多个会话（单聊天进程串行模型）。

---

## 2. 整体架构（含 Mermaid 组件图/流程图）

### 2.1 组件图

```mermaid
flowchart LR
    User["用户键盘/鼠标"] --> UI["MainWindow<br/>mainwindow.cpp / mainwindow.ui"]
    UI --> Chat["StreamMarkdownView<br/>QTextBrowser 子类"]
    Chat --> MD["md4c（libmd4c-html）"]
    MD -->|"HTML（标签白名单过滤）"| Chat
    UI -->|信号/槽| AgentProc["QProcess agent_<br/>常驻聊天进程"]
    UI -->|信号/槽| QueryProc["QProcess query_<br/>短命令 --list / --history"]
    AgentProc -->|stdin 单行 UTF-8 问题| Backend[gsk-agentc 本地 C 后端]
    Backend -->|stdout JSONL 事件| AgentProc
    QueryProc -->|"--config ... --jsonl --list/--history"| Backend
    Backend -->|stdout JSONL| QueryProc
    AgentProc -. 环境变量 https_proxy（仅聊天、可编译关闭） .-> Proxy[主机侧 CONNECT 代理]
    Backend --> Conf["agent.conf<br/>Qt 只传路径不读取内容"]
    Backend --> DB[("sessions.db<br/>由后端读写")]
```

### 2.2 总体状态与关系

- **两个进程**：
  - `agent_`：长生命周期聊天进程，参数为 `--config <cfg> --jsonl --new` 或 `--session <id>`，支持同一进程连续多轮提问；停止时 `terminate()`（Linux 下为 SIGTERM），5 秒未退再 `kill()`。
  - `query_`：短生命周期查询进程，参数为 `--config <cfg> --jsonl --list` 或 `--history <id>`，退出后由 `finishQuery()` 汇总结果；15 秒超时强杀。
- **三层 UI 数据区**：
  - 左：`sessions` 会话列表 + `newSession` / `refreshSessions`。
  - 中：`chat` 对话/最终回答，类型为 `StreamMarkdownView`（继承 `QTextBrowser`）：累积 Markdown 文本、33ms 防抖、结构标记与颜色标签触发全文重建、纯文本增量走 `QTextCursor`、受控内联颜色渲染、结束 `finishStream()` 定稿。
  - 右：`QStackedWidget rightStack`，默认页 `presetGroup`（`presetList` 预设问题），另一页 `details`（`think` 与 `tools`/`toolDetails`），顶部 `toggleDetails` 按钮切换。
  - 底：`question` 单行输入、`send`、`stop`、`status`、`paths`。
- **数据流**：`stdout` 按行缓冲 -> `consume()` -> `onAgentEvent()`/`onQueryEvent()` -> 更新文本/列表/工具表/状态；chat 通过 `appendChatMarkdown()` 喂给 `StreamMarkdownView::appendBytes()`，`stderr` 仅保留末尾 4096 字符用于异常诊断，不参与协议解析。

### 2.3 启动时序图

```mermaid
sequenceDiagram
    participant OS as 启动环境
    participant Main as main.cpp
    participant MW as MainWindow
    participant Q as query_ QProcess
    participant B as gsk-agentc
    OS->>Main: 执行 AITestWindow [--agent ...] [--config ...]
    Main->>Main: 设置 UTF-8 codec、解析 CLI 参数
    Main->>MW: new MainWindow(agent, config)
    MW->>MW: setupUi、绑定控件指针、创建 selectionFrame 并安装事件过滤器
    MW->>MW: 创建 agent_/query_、三个 QTimer、连接信号
    MW->>MW: updateControls()，并将焦点设到 input_
    MW-->>Q: QTimer::singleShot(0, refreshSessions)
    MW->>Q: start(--config <cfg> --jsonl --list)（清除代理环境）
    Q->>B: 执行 --list
    B-->>Q: {"type":"sessions","list":[...]}
    Q-->>MW: readQuery -> onQueryEvent(sessions)
    MW->>MW: 填充 sessions 列表并选中当前会话
    B-->>Q: exit code 0
    Q-->>MW: finishQuery -> status "Ready - ..."
```

---

## 3. 启动与主流程（按调用顺序描述）

### 3.1 启动阶段

1. `main()` 调用 `QTextCodec::setCodecForLocale(QTextCodec::codecForName("UTF-8"))`，创建 `QApplication`，设置应用名 `gsk-agentc-test`。
2. `QCommandLineParser` 解析 `--help`、`--agent <file>`、`--config <file>`；若环境变量 `GSK_AGENTC_HOME` 非空，则以它作为前缀，否则默认 `/opt/gsk-agentc`。
3. 构造 `MainWindow`：
   - `ui->setupUi(this)` 创建 `.ui` 中定义的全部控件；
   - 绑定成员指针（如 `chat_ = ui->chat`）并设置工具表列宽策略；
   - 填充底部 `paths` 标签（代理模式显示 `Backend`、`Config`、`Proxy` 三行）；
   - `applyDetailsVisible(false)`：右侧默认切到预设问题页；
   - 创建透明叠层 `selectionFrame_`，安装到 `qApp` 作为全局事件过滤器；
   - 创建 `agent_`、`query_` 两个 `QProcess`，均使用 `SeparateChannels`；
   - 创建 `startupTimer_`（10s）、`stopTimer_`（5s）、`queryTimer_`（15s）；
   - 连接按钮、列表、进程、定时器信号；
   - `updateControls()` 后 `input_->setFocus()`；
   - `QTimer::singleShot(0, this, SLOT(refreshSessions()))` 异步触发第一次列表刷新。
4. `refreshSessions()` 校验不忙碌、非关闭、无其他 query、`query_` 未运行后进入 `beginQuery(Query::Sessions)`。
5. `beginQuery()` 组装 `--config <cfg> --jsonl --list`，设置状态 `Loading session list...`，以 `applyProxyEnvironment(query_, false)` 清代理环境，启动 `query_` 并启动 15s 定时器。
6. 后端输出 `sessions` 事件 -> `onQueryEvent()` 填充左侧 `sessions_` 列表（标题为空则显示 `New chat - <id 前 8 位>`，`Qt::UserRole` 存完整 ID）；`finishQuery()` 校验退出码为 0、无失败、收到结束事件、缓冲区无剩余半行后，状态恢复 `Ready - select a session or send a new question`。

### 3.2 首次发送/新建会话流程

1. 用户输入问题后按 `Enter`（`input_->returnPressed`）或焦点在 `send` 按钮按 `Enter`（`activateWithEnter` 触发 `click()`）-> `sendQuestion()`。
2. 校验：`isBusy()`、`historyValid_`、`closing_`；问题 `trimmed()` 后非空；不含 `\n`/`\r`；UTF-8 字节数 ≤ 16000。
3. 立即清空 `input_`，保存 `pendingInput_`，生成 `selectedTurn_ = "live_<seq>"`，轮次 `roundNumber_++`，置 `generating_ = true`、`roundOpen_ = true`，向 `chat_` 追加经过 Markdown 转义的用户轮次标题（`You: <转义问题>\n\nAnswer:\n\n`，避免问题被当成标题/加粗等 Markdown），向 `think_` 追加 `Turn N - <question>`，状态改为 `Generating...`。
4. 若 `agent_` 已在运行（上一轮结束但进程保留），直接 `writeQuestion()` 写入 `问题 + '\n'`。
5. 否则：清空 `agentBuffer_`/`stderrText_`，置 `awaitingSession_ = true`；组装参数 `--config <cfg> --jsonl --new`（或已有 `sessionId_` 时 `--session <id>`）；执行 `applyProxyEnvironment(agent_, true)`；`agent_->start(program_, args)`；启动 10s `startupTimer_`。
6. 收到首个 `session` 事件后停止定时器，校验 `id` 非空且与当前 `sessionId_` 不冲突，保存 `sessionId_`，更新 `sessionLabel_`，调用 `writeQuestion()` 写入等待的问题并刷新控件状态。
7. 流式事件依次经 `readAgent()` -> `consume()` -> `onAgentEvent()`：
   - `answer`：`appendChatMarkdown(text)` -> `chat_->appendBytes(text.toUtf8())`，由 `StreamMarkdownView` 防抖渲染；
   - `think`：纯文本追加到 `think_`；
   - `tool_call`：在工具表新增/更新一行（运行中）；
   - `tool_result`：按同一轮 `turn/id` 更新结果（已返回）；
   - `done`：`finishRound()` 追加换行后调用 `chat_->finishStream()` 强制全文渲染，状态 `Answer complete`，触发一次后台 `refreshSessions()`；
   - `error`：`finishRound(<text>)` 在 `chat_` 尾部追加 `[Incomplete: <error>]` 并 `finishStream()`。

```mermaid
sequenceDiagram
    participant U as 用户
    participant MW as MainWindow
    participant A as agent_ QProcess
    participant B as gsk-agentc
    U->>MW: 输入问题并回车
    MW->>MW: sendQuestion() 校验/清输入/显示 You & Answer 标题
    alt agent_ 未运行
        MW->>MW: applyProxyEnvironment(agent_, true)
        MW->>A: start(--config <cfg> --jsonl --new|--session <id>)
        A->>B: 启动聊天进程
        B-->>A: {"type":"session","id","title"}
        A-->>MW: onAgentEvent(session) -> writeQuestion()
    else agent_ 已在运行
        MW->>A: write(question + "\n")
    end
    loop 流式输出
        B-->>A: think / answer / tool_call / tool_result
        A-->>MW: readAgent -> consume -> onAgentEvent
        MW->>MW: appendChatMarkdown(answer) -> StreamMarkdownView.appendBytes
        MW->>MW: append 纯文本 think / showTool()
    end
    B-->>A: {"type":"done"}
    A-->>MW: finishRound() -> chat_.finishStream() -> status Answer complete
    MW->>MW: 后台 refreshSessions()
```

### 3.3 继续旧会话

- 一轮 `done` 后 `agent_` 进程仍在运行，`sessionId_` 保留，`sendQuestion()` 检测 `agent_` 为 Running，直接写入下一行问题，复用同一进程和同一会话上下文，不重新启动后端。
- 若上一轮后进程已退出（异常退出/停止），下次发送会以 `--session <当前 sessionId_>` 重新启动同一会话。

### 3.4 切换会话/查看历史（只读）

1. 用户在左侧 `sessions_` 点击或回车（`requestSwitch(id)`）。
2. `requestSwitch()` 校验 `isBusy()`、`closing_`；切换已有会话时若还有其他 query 正在运行也直接返回。
3. 若目标为 `New Chat`（空 ID）：**立即**清空对话/Think/工具区/输入框，清空 `sessionId_`、取消列表选中、重置标题，状态 `New chat...`；无需等待旧后端退出。
4. 若 `agent_` 正在运行：调用 `closeWriteChannel()` 发送 EOF，并启动 `stopTimer_`（5s 强杀兜底）；进程 `finished` 后 `onAgentFinished()` 检测 `switching_` 调用 `finishSwitch()`。
5. 若 `agent_` 未运行：直接 `finishSwitch()`。
6. `finishSwitch()` 清空视图并把 `sessionId_` 设为目标 ID：
   - 空 ID：回到新会话，状态 `Ready - send the first question to create a session`，聚焦输入框；
   - 非空 ID：`beginQuery(Query::History)` -> 启动 `query_`，参数 `--config <cfg> --jsonl --history <id>`，环境清空代理。
7. 历史输出 `history_begin` -> 多条 `history_message` -> `history_end`：
   - 按 `turn_id` 分轮，`turn_status != "complete"` 标记未完成；
   - `role=user`：chat 追加 `You: <转义 content>\n\nAnswer:\n\n`，think 追加 `Turn N - <content>`；
   - `role=assistant`：正文经 `appendChatMarkdown()` 流入 `StreamMarkdownView`，`reasoning_content` 追加到 `think_`，`tool_calls` 逐条建工具行并标 `Not returned`；
   - `role=tool`：按 `tool_call_id` 更新工具结果；
   - `history_end` 时补轮次分隔及 `[Incomplete]` 标记；查询结束时（`finishQuery()` 中 `kind == Query::History`）调用 `chat_->finishStream()` 定稿；
   - 仅当进程退出码 0 且收到 `history_end` 且缓冲区无残留半行时 `finishQuery()` 认为成功，置 `historyValid_ = true`。

```mermaid
sequenceDiagram
    participant U as 用户
    participant MW as MainWindow
    participant A as agent_ QProcess
    participant Q as query_ QProcess
    participant B as gsk-agentc
    U->>MW: 点击/回车会话（或 New Chat）
    MW->>MW: requestSwitch(id)
    alt agent_ 正在运行
        MW->>A: closeWriteChannel()
        B-->>A: EOF 后保存并退出
        A-->>MW: finished -> finishSwitch()
    else agent_ 未运行
        MW->>MW: finishSwitch()
    end
    MW->>MW: clearConversation()，设置 sessionId_ = target
    alt 目标会话 ID 非空
        MW->>Q: start(--config <cfg> --jsonl --history <id>)（无代理）
        Q->>B: --history <id>
        B-->>Q: history_begin / history_message* / history_end
        Q-->>MW: onQueryEvent -> 追加历史视图
        Q-->>MW: finished(0) -> finishQuery() -> historyValid_=true
    else 目标为空（New Chat）
        MW->>MW: 保持空白视图，等待首问创建会话
    end
```

### 3.5 停止生成与关闭窗口

- **停止**：`stopGeneration()` 若 `stopping_` 已为真直接返回；若 `agent_` 未运行则直接 `finishRound("Stopped")`；否则置 `stopping_ = true`、停止 `startupTimer_`、清空 `pendingInput_`、调用 `chat_->abortStream()` 停止 Markdown 防抖并保留当前显示、状态 `Stopping, saving partial output...`，执行 `agent_->terminate()`（SIGTERM），启动 5s `stopTimer_`；超时仍未退则 `kill()`。进程 `finished` 后在 `onAgentFinished()` 中识别为主动停止/关闭，以 `Stopped; answer incomplete` 结束本轮，状态提示 `Stopped; you can switch sessions or continue asking.`。
- **关闭窗口**：`closeEvent()` 若两个进程均未运行则直接接受；否则置 `closing_ = true`、忽略本次关闭、`query_->terminate()`，若 `agent_` 正在运行则置 `stopping_ = true`、`agent_->terminate()` 并启动 `stopTimer_`；等进程 `finished` 后再次 `close()`，全部退出后接受关闭事件。析构函数有 1.5s terminate + 1s kill 的同步兜底。

```mermaid
flowchart TD
    A["Stop 按钮/关闭窗口"] --> B{"agent_ 是否运行?"}
    B -- 否 --> C["finishRound Stopped"]
    B -- 是 --> D["stopping_=true<br/>agent_->terminate SIGTERM"]
    D --> E["stopTimer_ 5s"]
    E -- 进程先退出 --> F["onAgentFinished<br/>finishRound Stopped / Incomplete"]
    E -- 超时 --> G["agent_->kill"]
    G --> F
    F --> H{"closing_?"}
    H -- 是 --> I["再次 close()，接受关闭"]
    H -- 否 --> J{"switching_?"}
    J -- 是 --> K["finishSwitch 加载历史/新会话"]
    J -- 否 --> L["updateControls，可切换或继续提问"]
```

---

## 4. 核心模块说明

> 每个模块按“职责 / 输入 / 输出 / 关键逻辑 / 注意事项”说明。源码位置均相对于 `AITestWindow/`。

### 4.1 启动入口模块（`main.cpp`）

- **职责**：初始化编码与 `QApplication`，解析命令行参数并把后端路径、配置路径交给 `MainWindow`。
- **输入**：进程命令行参数 `--agent`、`--config`、`--help`；环境变量 `GSK_AGENTC_HOME`。
- **输出**：构造并显示 `MainWindow`，进入 Qt 事件循环；无控制台正式输出。
- **关键逻辑**：设置 locale 编码为 UTF-8；默认前缀 `/opt/gsk-agentc`，拼接默认 `bin/gsk-agentc` 与 `config/agent.conf`；使用 `QCommandLineOption` 显式构造以兼容 Qt 5.3.2。
- **注意事项**：路径由 `MainWindow` 再用 `QFileInfo(...).absoluteFilePath()` 规范化；参数解析失败会按 Qt 默认行为退出；`main.cpp` 不创建任何控件。

### 4.2 主窗口与状态控制模块（`MainWindow` 生命周期与状态）

- **职责**：创建/持有 UI、`QProcess`、定时器，维护会话状态与控件启用状态，驱动新建、发送、停止、切换等操作。
- **输入**：用户按钮/列表/键盘事件；进程 `readyRead`/`finished`/`error` 信号；定时器超时。
- **输出**：更新文本区、列表、工具表、状态栏与控件启用状态；启动/写入/终止后端子进程。
- **关键逻辑**：
  - 状态字段：`generating_`、`awaitingSession_`、`stopping_`、`switching_`、`closing_`、`roundOpen_`、`historyValid_`、`queryFailed_`、`gotQueryEnd_`、`historyIncomplete_`、`queryKind_`。
  - `isBusy()`：`generating_ || awaitingSession_ || stopping_ || switching_ || queryKind_ == Query::History`（后台 `Sessions` 查询不算忙碌）。
  - `updateControls()`：`new_` 仅空闲；`refresh_`/`sessions_` 仅空闲且无 query；`input_`/`presetList_` 在非关闭、非切换、`historyValid_` 时可用（生成期间也可输入/选预设，但 `send_` 禁用）；`stop_` 仅在非关闭、非停止且有生成/等待会话时可用。
  - `choosePreset()`：把预设文本填入 `question`，按需聚焦并移动光标到末尾。
  - `applyDetailsVisible(bool)`：切换 `rightStack` 当前页并在 `Show Details` / `Hide Details` 间更新按钮文字。
- **注意事项**：生成期间输入框保持启用是有意设计，避免按回车发送后输入框被禁用导致焦点跳到其他按钮误触；`sendQuestion()` 会因 `isBusy()` 忽略重复发送。后台列表刷新失败/超时不会覆盖“生成中”状态。

### 4.3 后端进程与代理环境模块

- **职责**：按对接说明直接启动 `gsk-agentc`，隔离聊天进程与离线查询进程的代理环境，管理进程停止与强制终止。
- **输入**：`program_`、`config_`、命令参数；`GSK_AGENTC_USE_PROXY` 与 `GSK_AGENTC_PROXY_URL` 编译宏；系统环境变量。
- **输出**：启动的 `agent_`/`query_` 进程及其子进程环境；写入 `agent_` 的标准输入。
- **关键逻辑**：
  - 参数固定为 `--config <config_> --jsonl` 开头：聊天追加 `--new` 或 `--session <id>`；查询追加 `--list` 或 `--history <id>`。
  - `applyProxyEnvironment(process, useProxy)` 每次启动都从 `systemEnvironment()` 重建环境：先删除 `https_proxy`、`HTTPS_PROXY`、`http_proxy`、`HTTP_PROXY`、`all_proxy`、`ALL_PROXY`；宏为 1 且 `useProxy=true` 时只插入小写 `https_proxy = GSK_AGENTC_PROXY_URL`；查询进程固定 `useProxy=false`。
  - `agent_->start(...)` 前调用 `applyProxyEnvironment(agent_, true)`；`beginQuery()` 中调用 `applyProxyEnvironment(query_, false)`。
  - 停止：`terminate()`（SIGTERM）+ 5s 定时器 `kill()`；切换会话时优先 `closeWriteChannel()` 发送 EOF 让后端自行退出。
- **注意事项**：代理 URL 默认 `http://192.168.1.69:18080` 编译期写死，切换直连需宏 `GSK_AGENTC_USE_PROXY=0` 重新编译；不使用 `start.sh`；不读取/导出 `agent.conf` 内容；父进程即使带有 `https_proxy` 也不会泄漏给查询进程或直连模式。

### 4.4 JSONL 解析与事件分发模块

- **职责**：按行缓冲解析后端 `stdout` 的 JSON Lines，校验协议结构并分发到聊天事件/查询事件处理函数。
- **输入**：`QProcess::readAllStandardOutput()` 返回的任意分片字节流；`stdout` 仅按 UTF-8 JSON 解析。
- **输出**：解析出的 `QJsonObject`；错误时返回失败，触发错误提示/杀死查询进程。
- **关键逻辑**：
  - `consume(buffer, data, receive)`：追加数据；循环查找 `\n`；去掉行尾空白；空行跳过；不以 `{` 开头的杂散文本跳过；`QJsonDocument::fromJson` 解析，必须是非空 JSON object 且含字符串字段 `type`，否则返回 `false`；单行最大 16 MiB。
  - `onAgentEvent()`：处理 `session`、`error`、以及 `roundOpen_` 期间的 `answer`、`think`、`tool_call`、`tool_result`、`done`；非本轮（`!roundOpen_`）的流事件被忽略。
  - `onQueryEvent()`：`Sessions` 模式只接受 `sessions` 数组；`History` 模式校验事件 `session_id == sessionId_`，处理 `history_begin`、`history_message`、`history_end`；`error` 或其他未知事件置失败。
  - `finishQuery()`：校验退出码 0、`!queryFailed_`、`gotQueryEnd_`、`queryBuffer_.trimmed().isEmpty()`。
- **注意事项**：一行 JSON 超过 16 MiB 或格式错误会直接失败；不以 `{` 开头但实际包含错误的文本会被静默跳过（兼容历史包装脚本遗留输出）；历史/列表若进程退出时仍有未换行的半截 JSON 会判定失败；`stderr` 只保留末尾 4096 字符用于报错展示。

### 4.5 展示与工具调用模块（`append` / `appendChatMarkdown` / `showTool` / 历史展示）

- **职责**：把回答/历史以流式 Markdown 交给 `StreamMarkdownView`；以纯文本安全地渲染 Think 与工具详情；维护工具调用表及按 `turn/id` 的关联。
- **输入**：文本片段；`session`/`answer`/`think`/`tool_call`/`tool_result` 事件；`history_message` 事件；工具表选择变化。
- **输出**：`chat_`（Markdown 文档）、`think_`、`toolList_`、`toolDetails_` 的界面文本/行项目。
- **关键逻辑**：
  - `appendChatMarkdown(markdown)`：`chat_->appendBytes(markdown.toUtf8())`，只喂数据不解析；进入/离开轮次由 `sendQuestion()` / `finishRound()` 追加 Markdown 文本并最终 `finishStream()` 定稿。
  - 用户问题在送入 chat 前经 `escapeMarkdownInline()` 转义 Markdown 标点，由 `userTurnMarkdown()` 生成 `You: <转义问题>\n\nAnswer:\n\n`，保证用户文本按字面显示。
  - `append(edit, text)`：用于 `think_`（以及保留给纯文本控件）：判断滚动条是否接近底部；用 `QTextCursor` 移到文档末尾 `insertText(text)` 纯文本插入，保留模型换行；若原本在底部则跟随滚动。
  - `showTool(turn, id, name, args, result, completed)`：以 `turn + "/" + id` 为 key（`QHash<QString, Tool>`）创建/更新 `QTreeWidgetItem`；状态列显示 `Running` / `Returned`；历史中 `assistant.tool_calls` 暂标 `Not returned`，之后 `role=tool` 用 `Returned` 更新。
  - `showSelectedTool()`：详情区显示 `Call ID`、格式化后的参数 JSON（`readableJson` 成功则缩进美化，否则原文本）和结果。
  - 历史：按 `turn_id` 分轮递增 `roundNumber_`，`turn_status != complete` 时累计 `historyIncomplete_`，在轮次结束时追加 `[Incomplete]`；`You:`、`Answer:`、`Turn N -` 均用英文模板；历史结束后在 `finishQuery()` 调用 `chat_->finishStream()`。
- **注意事项**：Think/工具详情保持纯文本；chat 中模型 Markdown 经 md4c 转 HTML，输出再经白名单过滤（仅保留 Markdown 标准标签及受限颜色标签，其余原始 HTML 转义显示），不会执行脚本或注入任意 HTML；工具参数/结果仅展示原始/美化 JSON，不执行；`showTool` 每次更新都会 `setCurrentItem` 并刷新详情，工具数量大时详情跟随最后调用。

### 4.6 交互与可访问性模块（`eventFilter` / 高亮框）

- **职责**：实现全局键盘回车激活与运行时焦点/点击控件的蓝色高亮框。
- **输入**：应用内所有控件的 `KeyPress`、`MouseButtonPress`、`FocusIn`、`Resize`、`Move`、`Hide`、`Show` 事件。
- **输出**：按钮 `click()`、列表项选择/切换/填入、蓝色边框 `QFrame` 的位置与显隐。
- **关键逻辑**：
  - `eventFilter()` 捕获 `Key_Return`/`Key_Enter`：优先取事件目标为 `QPushButton`/`presetList_`/`sessions_`，否则取 `QApplication::focusWidget()`；落在当前窗口内则调用 `activateWithEnter()`；忽略长按重复（`isAutoRepeat()` 直接吞掉）；激活成功返回 `true`。
  - `activateWithEnter()`：`QPushButton` -> `click()`；`presetList_` -> 取当前项 `choosePreset(item, true)`；`sessions_` -> 取当前项 `Qt::UserRole` 的会话 ID 调用 `requestSwitch()`；输入框由 `QLineEdit::returnPressed` 原生触发 `sendQuestion()`。
  - 高亮框：`selectWidget()` 从被点/聚焦控件沿父链找到最近的 `objectName` 非空祖先（限定在当前窗口内），`updateSelectionFrame()` 用 `mapTo(this, ...)` 设置几何；`selectionFrame_` 设 `WA_TransparentForMouseEvents` 不拦截操作。
- **注意事项**：按钮获得焦点后回车即触发，无需鼠标；`input_` 在生成期间保持启用，避免发送回车后焦点跳到按钮误触；蓝色高亮只是运行时叠层，`.ui` 中不存在该控件。

### 4.7 界面定义模块（`mainwindow.ui`）

- **职责**：集中声明全部控件、布局、文本、字号、窗口尺寸与可读性属性，供 Qt Designer 直接编辑预览。
- **输入**：由 `uic` 生成 `ui_mainwindow.h`，`setupUi()` 在构造时执行。
- **输出**：对象树与初始属性；代码仅通过 `ui->objectName` 访问并补充动态属性/尺寸。
- **关键逻辑**：窗口 1024×768、最小 850×560、全局字体 9pt；根布局 `rootLayout` 依次为顶部标题行（`sessionLabel` + `toggleDetails`）、主分割区 `split`（`leftPanel` / `chatGroup` / `rightStack`）、输入行 `inputRow`（`question`/`send`/`stop`）、`status`、`paths`；`presetList` 设 `wordWrap=true`、`resizeMode=QListView::Adjust`、`spacing=2`，预置两条中文问题。
- **注意事项**：除两条预设中文外界面均为 ASCII 英文（规避此前目标机编码/字体问题）；`paths` 初始为空，由构造函数按代理宏填写；Think/工具面板不是删除而是位于 `rightStack` 第二页，默认不显示。

### 4.8 流式 Markdown 渲染模块（`StreamMarkdownView`）

- **职责**：实现 `doc/流式Markdown渲染方案.md` 的 `QTextBrowser` 子类，接收 UTF-8 Markdown 字节流并以低延迟、防抖方式增量渲染，流结束强制全文定稿；同时支持受控内联颜色标签，使模型输出可带前景色且不引入任意 HTML 注入。
- **输入**：`appendBytes(QByteArray)`（任意分片 UTF-8 Markdown，含可选 `<font color="#RRGGBB">…</font>` 或 `<span style="color:#RRGGBB">…</span>` 颜色标签）；`finishStream()` / `abortStream()`；`setDebounceInterval(int)`、`setMaxAccumulatedLength(int)`、`clear()`；来自 `MainWindow` 的回答、历史、标记文本。
- **输出**：`QTextBrowser` 文档内容（md4c 生成并经白名单过滤的 HTML，或纯文本增量）；文字前景色；自动滚动跟随状态。
- **关键逻辑**：
  - **字节缓冲**：`appendBytes()` 用 `QTextDecoder`（UTF-8，`QTextCodec::IgnoreHeader`）做有状态解码，正确处理跨块多字节字符；只追加到 `markdown_` 并重启单次 `QTimer`（默认 33ms），不做解析/布局；超过 `maxAccumulatedLength_`（默认 200000 字符，0 不限）按段落/行边界从头部截断并置 `forceFullRender_`。
  - **防抖回调**：`onDebounceTimeout()` 在流已结束/已定稿时直接返回；计算 `delta = markdown_.mid(renderedSnapshot_.size())`；若 `forceFullRender_`、`pendingPartialTag_`、快照不再是前缀，或 `hasStructuralMarker(delta)` 命中行首 `#`、代码围栏（三反引号）、`-`/`*`/`+`/`>`、数字+`.`、`---`/`***`/`___`、`|---`/`| ---`，或 `delta` 含 `<`、当前有未闭合颜色标签、尾部存在未收完的颜色标签时，走 `renderFullMarkdown()`；否则 `appendPlainTextDelta(delta)`（`QTextCursor::beginEditBlock/setCharFormat/insertText/endEditBlock`，显式将前景色设为默认 `#1f2328`，避免上一个颜色标签的颜色泄漏到后续纯文本）。
  - **全文渲染与颜色过滤**：`convertMarkdownToHtml()` 调 `md_html()`（解析 flags=`MD_DIALECT_GITHUB`，渲染 flags=`MD_HTML_FLAG_SKIP_UTF8_BOM`；开启原始 HTML 是为了让模型的内联颜色标签透传，随后立即做白名单过滤），输出经 `sanitizeRenderedHtml()` / `sanitizeHtmlTag()` 处理：仅保留 md4c 标准标签（`p`/`h1`-`h6`/`ul`/`ol`/`li`/`blockquote`/`pre`/`code`/`em`/`strong`/`del`/`a`/`table` 系列/`br`/`hr`/`input` 等）以及带合法颜色的 `<font color="#…">`、`<span style="color:#…">`；颜色仅接受 `#RGB` 或 `#RRGGBB`（统一规范化为小写 6 位），非法颜色标签被丢弃，其他 HTML 标签整体转义为文本，HTML 注释被剔除；过滤后的 HTML 交给 `setHtml()`，`document()->setDefaultStyleSheet()` 定义正文/标题/代码/引用/表格/链接样式与配色。
  - **流式颜色适配**：颜色标签跨字节块到达（如先收 `<fo` 再收 `nt color="#e65100">`）时，`trailingPartialColorTagStart()` + `pendingPartialTag_` 暂不显示未收完的标签，标签收全后立即按颜色渲染；颜色标签未闭合期间每个防抖周期都全文重渲染，闭合后恢复纯文本增量并可恢复默认色；代码块中的 `<font ...>` 仍按字面代码显示，不解析为颜色。
  - **流结束**：`finishStream()` 置结束/定稿标志、停表、强制 `renderFullMarkdown()`，重复调用幂等；`abortStream()` 停表并保持当前显示，不做最终渲染；`clear()` 清缓冲、快照、颜色待定标记并重建解码器与文档。
  - **滚动跟随**：渲染前判断滚动条是否接近底部（阈值 8px）；位于底部才在更新后滚动到底；用户上翻时恢复原滚动位置，不打断阅读。
- **注意事项**：依赖 `AITestWindow/include/md4c` 与 `AITestWindow/lib/md4c/<platform>`（当前 ARM64 库在 `lib/md4c/aarch64`，`lib/md4c/mingw32` 为空目录）；`AITestWindow.pro` 已加 `INCLUDEPATH`、按 `MD4C_PLATFORM` 宏变量选择平台目录的 `LIBS`、`rpath $ORIGIN`，`QMAKE_POST_LINK` 会把两份 `.so.0` 复制到构建输出目录；`StreamMarkdownView` 设计为整个会话累积一个 Markdown 缓冲区，下一轮 `appendBytes()` 会自动重开一个 stream；颜色渲染依赖模型按提示词输出 `<font color="#RRGGBB">…</font>`（或控件兼容的 `<span style="color:#RRGGBB">…</span>`）；建议在后端系统提示词中固定唯一颜色格式并约定语义色（如错误/报警 `#d32f2f`、警告 `#e65100`、正常 `#2e7d32`、提示 `#1565c0`），仅支持前景色、只接受十六进制 RGB 颜色，未做语法高亮、图片拉取、公式/图表等扩展；颜色标签未闭合期间会持续触发全文重渲染，长段颜色文本的板上性能待上板确认；板端 Qt 5.3.2 无 `setMarkdown()`，一律走 md4c。

---

## 5. 数据结构与配置（表/结构体/配置项清单）

### 5.1 核心 C++ 结构

```cpp
// 文件：AITestWindow/mainwindow.h
enum class Query { None, Sessions, History };

struct Tool {
    QTreeWidgetItem *item = nullptr;
    QString id, name, args, result;
};

QHash<QString, Tool> tools_;   // key = "<turn>/<tool_call_id>"
```

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `program_` / `config_` | `QString` | 规范化后的后端可执行文件与配置文件绝对路径 |
| `sessionId_` | `QString` | 当前会话 ID；空表示新会话（首问由 `--new` 创建） |
| `targetSession_` | `QString` | 正在切换的目标会话 ID（空表示 New Chat） |
| `pendingInput_` | `QString` | 已提交但尚未写入后端 `stdin` 的问题 |
| `lastHistoryTurn_` | `QString` | 历史消息分轮游标 |
| `selectedTurn_` | `QString` | 当前实时轮次键 `live_<seq>`，用于关联工具调用 |
| `stderrText_` / `queryStderr_` | `QString` | 两个进程的 stderr 尾部缓存（最多 4096 字符） |
| `generating_` / `awaitingSession_` | `bool` | 本轮生成中 / 等待后端首个 `session` |
| `stopping_` / `switching_` / `closing_` / `roundOpen_` | `bool` | 停止中 / 切换中 / 关闭中 / 实时轮次是否开启 |
| `historyValid_` | `bool` | 当前历史加载是否有效；失败时禁用输入与发送 |
| `queryFailed_` / `gotQueryEnd_` | `bool` | 查询失败标记 / 是否收到结束事件 |
| `historyIncomplete_` | `bool` | 历史中当前轮次是否为不完整轮次 |
| `roundNumber_` / `liveSequence_` | `int` | 展示用轮次号 / 实时轮次唯一序号 |
| `queryKind_` | `Query` | 当前查询类型，防止并发 query 重入 |

`StreamMarkdownView` 内部状态（`streammarkdownview.h`）：

| 成员 | 类型 | 说明 |
| --- | --- | --- |
| `markdown_` | `QString` | 累积的已解码 Markdown 原文 |
| `renderedSnapshot_` | `QString` | 上次已渲染内容快照，用于计算增量 delta 与前缀校验 |
| `decoder_` | `QTextDecoder *` | UTF-8 流式解码器，保留未完成多字节序列；`clear()` 时重建 |
| `debounceTimer_` | `QTimer *` | 单次触发防抖定时器，默认 33ms |
| `maxAccumulatedLength_` | `int` | 累积上限（字符），默认 200000，0 不限 |
| `streamFinished_` | `bool` | 流已结束/中断标志；为真时不触发防抖渲染 |
| `streamFinalized_` | `bool` | 已通过 `finishStream()` 定稿；保证重复 `finishStream()` 幂等 |
| `forceFullRender_` | `bool` | 截断/上限变更后要求下一次渲染走全文重建 |
| `pendingPartialTag_` | `bool` | 上次全文渲染时曾隐藏尾部未收完的颜色标签，下一周期强制全文重建以补显/继续等待 |

### 5.2 定时器与阈值

| 名称 / 常量 | 值 | 作用 |
| --- | --- | --- |
| `startupTimer_` | 10000 ms | 启动聊天进程后等待首个 `session` 事件，超时提示并停止 |
| `stopTimer_` | 5000 ms | `terminate()` 后等待退出，超时 `kill()`；也用于切换时等待旧进程 EOF 退出 |
| `queryTimer_` | 15000 ms | `--list` / `--history` 查询超时，超时置失败并 `kill()` |
| `maxLine` | 16 MiB | `consume()` 单行 JSON 上限 |
| stderr 缓存 | 4096 字符 | 两个进程诊断输出上限（保留末尾） |
| 问题长度 | 16000 UTF-8 字节 | 单行问题校验上限 |
| 窗口尺寸 | 1024×768（最小 850×560） | `.ui` 设定 |
| 全局字号 | 9pt | `.ui` 根字体，`paths` 样式同为 9pt |
| `StreamMarkdownView` 防抖间隔 | 33 ms | `QTimer` 单次触发，`setDebounceInterval()` 可调 |
| Markdown 累积上限 | 200000 字符 | `maxAccumulatedLength_` 默认，超出从头部按段落/行边界截断；`setMaxAccumulatedLength(0)` 不限 |
| 滚动跟随阈值 | 8 px | 距底部 ≤8px 视为在底部，自动跟随 |

### 5.3 界面控件对象名

| 区域 | objectName | 类型 | 说明 |
| --- | --- | --- | --- |
| 顶部 | `sessionLabel` | `QLabel` | 当前会话标题/ID 或新会话提示 |
| 顶部 | `toggleDetails` | `QPushButton`（checkable） | 切换右侧预设列表 / Think+工具面板 |
| 左 | `newSession` / `refreshSessions` | `QPushButton` | 新建对话 / 刷新列表 |
| 左 | `sessions` | `QListWidget` | 会话列表，`Qt::UserRole` 存会话 ID |
| 中 | `chat` | `StreamMarkdownView`（继承 `QTextBrowser`，只读，`.ui` 中提升自 `QTextBrowser`） | 流式 Markdown 对话/回答；Think/工具详情仍为 `QPlainTextEdit` |
| 右 | `rightStack` | `QStackedWidget` | 右侧页面容器 |
| 右页 1 | `presetGroup` / `presetList` | `QGroupBox` / `QListWidget` | 预设问题列表（默认页） |
| 右页 2 | `details` | `QSplitter`（垂直） | Think + 工具调用面板 |
| 右页 2 | `think` | `QPlainTextEdit`（只读） | Think 增量与历史 reasoning |
| 右页 2 | `tools` / `toolDetails` | `QTreeWidget` / `QPlainTextEdit` | 工具调用行 / 选中工具参数与结果 |
| 底部 | `question` | `QLineEdit` | 单行问题输入 |
| 底部 | `send` / `stop` | `QPushButton` | 发送 / 停止 |
| 底部 | `status` | `QLabel` | 状态提示（英文） |
| 底部 | `paths` | `QLabel` | 后端、配置、（可选）代理路径信息 |

### 5.4 JSONL 协议事件

| 方向 | `type` | 关键字段 | 处理位置 / 语义 |
| --- | --- | --- | --- |
| 后端 -> Qt（聊天） | `session` | `id`, `title` | `onAgentEvent`：保存会话 ID、更新标题、触发 `writeQuestion()` |
| 后端 -> Qt（聊天） | `think` | `text` | 纯文本追加 `think_` |
| 后端 -> Qt（聊天） | `tool_call` | `id`, `name`, `args` | 以 `selectedTurn_/id` 建/更新工具行，状态 Running |
| 后端 -> Qt（聊天） | `tool_result` | `id`, `name`, `text` | 关联同 key，写入结果，状态 Returned |
| 后端 -> Qt（聊天） | `answer` | `text` | `appendChatMarkdown(text)` -> `chat_->appendBytes()`，流式 Markdown 渲染 |
| 后端 -> Qt（聊天） | `done` | 无 | `finishRound()` 结束本轮 |
| 后端 -> Qt（聊天） | `error` | `text` | `finishRound(text)` 并标记 Incomplete |
| 后端 -> Qt（查询） | `sessions` | `list[{id,title,updated_at}]` | 填充左侧列表；`updated_at` 当前未使用 |
| 后端 -> Qt（查询） | `history_begin` | `session_id`, `title` | 校验 session_id，更新标题 |
| 后端 -> Qt（查询） | `history_message` | `session_id`, `message_id`, `role`, `content`, `reasoning_content`, `tool_call_id`, `turn_id`, `turn_status`, `created_at`, `tool_calls` | 组装历史：user/assistant/tool 三类消息；assistant `content` 经 `appendChatMarkdown` 渲染 Markdown |
| 后端 -> Qt（查询） | `history_end` | `session_id`, `message_count` | 结束轮次并置 `gotQueryEnd_` |
| 后端 -> Qt（查询/聊天） | `error` | `text` | 查询置 `queryFailed_`；聊天 `finishRound(text)` |
| Qt -> 后端（聊天 stdin） | （无 JSON 包装） | 单行 UTF-8 问题 + `\n` | `writeQuestion()` 写入 |

注：`sessions` 中的 `updated_at`、`history_message` 的 `message_id`、`created_at`、`message_count` 当前界面未直接展示；`tool_calls` 结构为 OpenAI 风格 `[{id, type, function:{name, arguments}}]` 的假设来自对接文档，若后端字段变化需更新 `onHistoryMessage()`。

### 5.5 配置项清单

| 类别 | 名称 | 默认值 | 说明 |
| --- | --- | --- | --- |
| 编译宏 | `GSK_AGENTC_USE_PROXY` | `1` | 1=聊天进程注入 `https_proxy`；0=直连（同时清空代理变量）；定义于 `mainwindow.cpp` 顶部，可用 `DEFINES+=GSK_AGENTC_USE_PROXY=0` 覆盖 |
| 编译宏 | `GSK_AGENTC_PROXY_URL` | `http://192.168.1.69:18080` | 聊天进程 `https_proxy` 值 |
| 环境变量 | `GSK_AGENTC_HOME` | 未设置（默认 `/opt/gsk-agentc`） | 当未显式传 `--agent`/`--config` 时用于推导默认前缀 |
| CLI | `--agent <file>` | `<prefix>/bin/gsk-agentc` | 后端可执行文件路径 |
| CLI | `--config <file>` | `<prefix>/config/agent.conf` | 后端配置文件路径（Qt 只传路径） |
| CLI | `--help` | — | 打印帮助并退出 |
| 后端配置 | `agent.conf` | 文件路径默认 `/opt/gsk-agentc/config/agent.conf` | 内容由 `gsk-agentc` 解析；Qt 不读取、不导出、不展示其内容。具体字段清单与当前值待确认（当前工作区未包含该文件） |
| 运行时 API | `StreamMarkdownView::setDebounceInterval(int)` | 33 ms | Markdown 渲染防抖间隔，可在代码中调整 |
| 运行时 API | `StreamMarkdownView::setMaxAccumulatedLength(int)` | 200000 字符 | Markdown 累积上限；0 表示不限制（不建议弱内存板长期关闭） |
| 编译链接 | md4c 库 | `AITestWindow/lib/md4c/aarch64/libmd4c-html.so.0.5.3`、`libmd4c.so.0.5.3`；`AITestWindow/lib/md4c/mingw32/`（当前为空） | `.pro` 通过 `MD4C_PLATFORM` 宏变量选择平台子目录（aarch64 → `-L.../aarch64`；MinGW32 → `-L.../mingw32`，可用 `qmake MD4C_PLATFORM=...` 覆盖），再链接 `-lmd4c-html -lmd4c`；头文件 `AITestWindow/include/md4c` |

预设问题（定义于 `mainwindow.ui` 的 `presetList`）：

1. `你好。`
2. `报警号000出现了，怎样解决？`

---

## 6. 对外接口与依赖（API/CLI/MQ/第三方）

### 6.1 CLI 与进程调用矩阵

| 用途 | 程序 | 参数 | 进程生命周期 | 代理环境 |
| --- | --- | --- | --- | --- |
| 新建会话聊天 | `program_`（默认 `/opt/gsk-agentc/bin/gsk-agentc`） | `--config <cfg> --jsonl --new` | 常驻，支持多轮 stdin 提问 | `GSK_AGENTC_USE_PROXY=1` 时注入 `https_proxy` |
| 续聊旧会话 | 同上 | `--config <cfg> --jsonl --session <id>` | 常驻 | 同上 |
| 会话列表 | 同上 | `--config <cfg> --jsonl --list` | 短命令，退出码须 0 | 清除所有代理变量 |
| 会话历史 | 同上 | `--config <cfg> --jsonl --history <id>` | 短命令，退出码须 0 | 清除所有代理变量 |

示例命令（与 Qt 内部调用一致）：

```sh
# 新建会话聊天（Qt 在子进程环境设置 https_proxy 后执行等价命令）
/opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --jsonl --new

# 续聊
/opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --jsonl --session <SESSION_ID>

# 列表 / 历史（离线，无代理）
/opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --jsonl --list
/opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --jsonl --history <SESSION_ID>
```

### 6.2 通信协议

- **传输**：`QProcess` 子进程管道；`stdout` 为 JSONL（每行一个 JSON object，`type` 分发）；`stderr` 单独收集作诊断；`stdin` 写入单行 UTF-8 问题 + `\n`。
- **时序约束**：新建/续聊必须先收到 `session` 事件再写第一行问题；Qt 用 `awaitingSession_` 与 `pendingInput_` 保证；同一会话禁止 Qt 与命令行同时写（Qt 内通过 `isBusy()`/`stopping_`/`switching_` 串行化）。
- **只读约束**：`--list`/`--history` 不允许触发模型调用；Qt 只在切换/刷新时发起。
- **历史完整性判定**：退出码 0 且收到 `history_end`；否则 `historyValid_ = false`，输入与发送禁用，直到重新新建/切换会话。

### 6.3 第三方/系统依赖

| 依赖 | 用途 | 说明 |
| --- | --- | --- |
| Qt Core / Gui / Widgets | 窗口、控件、事件循环、`QProcess`、JSON、定时器 | 目标板 Qt 5.3.2；工程 `QT += core gui widgets` |
| C++ 编译器（moc/uic） | qmake 构建 | 目标板交叉工具链 `aarch64-linux-gnu-g++`；Qt 5.3.2 适配见第 7/8 节 |
| `gsk-agentc` 可执行文件 | 本地后端 | 由外部部署提供；Qt 不打包、不修改 |
| `agent.conf` | 后端配置 | 含模型、知识库、数据库、API Key 等（具体内容后端管理，待确认） |
| 主机 CONNECT 代理 | 开发板出网访问模型 API | 默认 `192.168.1.69:18080`（按需修改宏）；示例见 `temp_connect_proxy.py`（不在当前工作区） |
| md4c 0.5.3（`md4c` + `md4c-html`） | 将 Markdown 转为受限 HTML 供 `StreamMarkdownView` 渲染 | 源码/头文件在 `AITestWindow/include/md4c`，平台共享库在 `AITestWindow/lib/md4c/aarch64`（ARM64；`mingw32` 预留为空）；解析 flags=`MD_DIALECT_GITHUB`（开启原始 HTML 以透传颜色标签，输出再由 `sanitizeRenderedHtml()` 按标签白名单过滤），渲染 flags=`MD_HTML_FLAG_SKIP_UTF8_BOM`；运行时需部署 `libmd4c-html.so.0`、`libmd4c.so.0` |
| 目标板字体/编码环境 | 显示中文预设与中文回答 | 其余 UI 英文 ASCII；中文显示依赖板端字体（Markdown 中文同理），待确认 |

无 HTTP API、无消息队列、无 WebSocket、无本地服务端口；Qt 不直接访问 SQLite 或外网。

---

## 7. 部署与运行（环境、构建、配置、日志）

### 7.1 目标环境

- **目标板**：E2000Q（arm64）嵌入式 Linux；Qt 5.3.2，GCC 4.8.1（此前构建环境）。
- **运行界面**：1024×768 屏适配（最小 850×560），全局 9pt；SVG/高 DPI 未特殊处理。
- **后端位置**：`/opt/gsk-agentc/bin/gsk-agentc`、`/opt/gsk-agentc/config/agent.conf`（默认；或通过 `--agent`/`--config`/`GSK_AGENTC_HOME` 修改）。
- **md4c 运行库**：`libmd4c-html.so.0`、`libmd4c.so.0` 需与 `AITestWindow` 可执行文件同目录（rpath 为 `$ORIGIN`，并使用 `--disable-new-dtags` 生成 DT_RPATH 以覆盖传递依赖），或安装到目标板动态链接器搜索路径。构建时由 `QMAKE_POST_LINK` 自动复制到构建输出目录。
- **网络**：开发板通常不能直连公网；聊天进程通过 `https_proxy` 走主机侧代理；列表/历史不需要联网。

### 7.2 构建方式

```sh
# 目标板 arm64 交叉构建（Qt 5.3.2）
mkdir -p /tmp/ai53 && cd /tmp/ai53
/opt/arm64-qt-5.3.2/bin/qmake /home/gsk/cncAI/TestWindowQT/AITestWindow/AITestWindow.pro
make -j4

# 主机验证构建
mkdir -p /tmp/ai_host && cd /tmp/ai_host
qmake /home/gsk/cncAI/TestWindowQT/AITestWindow/AITestWindow.pro
make -j4

# 关闭代理（直连）构建：在 qmake 时增加 DEFINES
qmake /home/gsk/cncAI/TestWindowQT/AITestWindow/AITestWindow.pro "DEFINES+=GSK_AGENTC_USE_PROXY=0"
make -j4
```

- Qt Creator 中已有 `AITestWindow.pro.user`（E2000Q kit）并存在 `build-AITestWindow-E2000Q-Release/`、`build-AITestWindow-unknown-Debug/` 构建目录；建议在 Qt Creator 修改代码后执行 qmake + 清理旧对象再构建，避免旧 `moc_testwindow.*` 或旧 Makefile 残留影响。
- `.pro` 通过 `MD4C_PLATFORM` 宏变量选择 `AITestWindow/lib/md4c/<platform>`：`win32-g++` 默认 `mingw32`，aarch64 交叉编译器（`QMAKE_CXX` 含 `aarch64`）默认 `aarch64`，也可命令行 `qmake MD4C_PLATFORM=aarch64|mingw32` 覆盖；`unix` 下设置 `-Wl,--disable-new-dtags,-rpath,'$ORIGIN'` 并自动复制 `libmd4c.so.0`、`libmd4c-html.so.0` 到构建目录，因此目标构建产物 `AITestWindow` 必须与这两个 `.so.0` 一起部署。`mingw32/` 当前为空，待补充 Windows 版 md4c 导入库/动态库并补充对应复制规则。
- 主机 x86 Qt 5.15 验证时不能直接链接 ARM64 `.so`：本次验证在临时目录用 md4c 0.5.3 源码编译了 x86_64 版本库替换链接（未写入仓库）；仓库内提供的主机可运行 md4c 库归属待确认。
- `.pro` 中 `target.path` 为 `/opt/$${TARGET}/bin`（即 `/opt/AITestWindow/bin`），`INSTALLS += target` 仅在使用 `make install` 时生效；当前实际烧录/拷贝方式待确认。

### 7.3 运行与配置

```sh
# 目标板默认路径直接启动
./AITestWindow

# 指定后端与配置
./AITestWindow --agent /opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf

# 用 GSK_AGENTC_HOME 改变默认前缀
GSK_AGENTC_HOME=/opt/gsk-agentc ./AITestWindow
```

- 在目标板运行前确认 `AITestWindow` 同目录存在 `libmd4c-html.so.0`、`libmd4c.so.0`；否则会因找不到共享库无法启动（可用 `readelf -d AITestWindow | grep -E "RPATH|NEEDED.*md4c"` 检查）。
- 代理由编译宏决定，不依赖父 shell 的代理变量（Qt 会清掉父环境中的所有代理变量后再按宏注入聊天进程）。若目标机改为直连，需使用 `GSK_AGENTC_USE_PROXY=0` 重新构建，或修改 `mainwindow.cpp` 顶部宏后重建。
- 后端子进程的 `https_proxy` 仅聊天进程可见；`--list`/`--history` 无代理。
- 代理 URL 改变时修改 `GSK_AGENTC_PROXY_URL` 或构建时 `DEFINES+=GSK_AGENTC_PROXY_URL='"http://host:port"'`（注意 shell 引号转义）。

### 7.4 日志与诊断

- 程序本身不写日志文件；界面底部 `status` 展示状态/错误，`paths` 展示后端/配置/代理路径。
- 后端 `stdout` 是唯一协议输出，不直接展示原始 JSON；`stderr` 由 Qt 读取并在异常退出时把末尾最多 4096 字符拼入 `Backend exited (code): ...` 状态文本。
- 失败提示示例：`Backend failed to start: ...`、`Backend output is not valid JSON Lines; check backend and --jsonl support.`、`Backend did not return a session event; ...`、`Load failed: ...; check path, permissions, and backend --history support.`、`Backend did not exit in time; killed. Last turn may not be fully saved.`。
- 手工联调后端可参考（详见对接文档）：

```sh
/opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --check
/opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --jsonl --list
/opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --jsonl --history <ID>
printf '报警号000是什么意思？\n' | /opt/gsk-agentc/bin/gsk-agentc --config /opt/gsk-agentc/config/agent.conf --jsonl --new
```

---

## 8. 非功能性说明（性能、安全、并发、已知限制）

### 8.1 性能

- `StreamMarkdownView` 将高频字节流用 33ms 单次定时器合并渲染：`appendBytes()` 只做有状态 UTF-8 解码与追加，不解析/不布局；全文解析（md4c + `setHtml`）每个防抖周期最多一次，仅在结构标记变化、出现颜色标签/未闭合颜色标签/未收完颜色标签、截断、流结束时发生；纯文本增量用 `QTextCursor` 的 `beginEditBlock/setCharFormat/insertText/endEditBlock` 合并为一次编辑。有颜色标签的回答在标签未闭合期间每个防抖周期都会全文重渲染，长段彩色文本会增加 CPU 开销，板上实际性能未基准测试，待确认。`think_` 仍沿用逐片段 `append()` 纯文本插入。长流式输出受 200000 字符上限保护，超出从头部按段落/行边界截断；板上实际性能未基准测试，待确认。
- `consume()` 每次读取全部 `stdout` 后按 `\n` 循环截行；单行限制 16 MiB；`stderr` 只保留末尾 4096 字符，避免内存增长。
- 工具详情 JSON 仅在选中/更新时格式化；历史一次性全量回显，无分页/虚拟化，长历史性能待确认。
- 定时器：启动会话等待 10s、停止等待 5s、查询 15s；UI 响应基于事件驱动，`--list` 后台查询不阻塞聊天。

### 8.2 安全

- Qt 不读取、保存或展示 `agent.conf` 内容，不接触 API Key；只传配置路径给同机后端。
- chat 中模型输出只作为 Markdown 文本交给 md4c；解析开启原始 HTML 以支持受控颜色标签，但 md4c 输出立即经 `sanitizeRenderedHtml()`/`sanitizeHtmlTag()` 白名单过滤：仅保留 Markdown 标准标签及 `<font color="#RGB|#RRGGBB">`、`<span style="color:#RGB|#RRGGBB">`，非法颜色被丢弃，其他标签（`<script>`、`<style>`、`<img>` 等）全部转义为普通文本，HTML 注释剔除；过滤后的 HTML 仅由 Qt 富文本引擎渲染，`StreamMarkdownView` 设置 `setOpenLinks(false)`、`setOpenExternalLinks(false)`，链接不触发导航/外部打开；Think/工具详情仍为纯文本。
- 本机通过 `QProcess` 参数数组启动，无 shell 拼接，降低命令注入风险。
- 代理仅影响聊天子进程环境变量；清空父进程遗留代理变量，避免查询进程意外出网或直连模式被环境污染。
- 注意：`agent.conf` 与后端二进制/数据库的权限由目标系统管理；若开发板被非信任用户访问，需另行加固（待确认）。
- 未实现 TLS 客户端、认证、用户隔离等，均由模型服务和后端负责。

### 8.3 并发与生命周期

- 聊天进程 `agent_` 与查询进程 `query_` 分离：刷新列表/查看历史不会杀掉正在进行的聊天；但 `isBusy()` 期间禁止发送/新建/切换，避免对同一会话并发写入。
- 切换会话时优先 `closeWriteChannel()` 让旧聊天进程正常退出保存状态；若 5s 未退则 `kill()`。停止生成同样 SIGTERM -> 5s -> SIGKILL。
- 关闭窗口先异步终止子进程，等 `finished` 后再次 `close()`；析构函数另有同步兜底。
- 后台 `--list` 查询不计入 `isBusy()`，因此允许在列表刷新期间继续发送问题；`query_` 同一时刻只允许一个查询，`refreshSessions()`/已有会话切换会因 `queryKind_ != None` 被拒绝，而 `New Chat` 在 `queryKind_` 非空时仍可执行（当前行为，是否需进一步限制待确认）。

### 8.4 兼容性

- 针对 Qt 5.3.2 适配：不使用 `QOverload`，信号连接用 `static_cast` 消除重载；使用 `QProcess::error` 而非 `errorOccurred`；`qgetenv` 替代 `qEnvironmentVariable`；`QTimer::singleShot(0, this, SLOT(refreshSessions()))` 而非成员函数指针；`QCommandLineOption` 显式构造。
- 工程 `CONFIG += c++11`；`main.cpp` 设置 UTF-8 locale codec；早期目标机曾出现 `QIconvCodec::convertToUnicode ... iconv_open failed` 且中文不显示，因此除两条预设外界面均为英文 ASCII，中文预设的实际显示需上板确认。
- 当前 `.ui` 根字体 9pt 通过继承应用到全部界面控件（`paths` 样式表也设为 9pt）。
- 目标板 Qt 5.3.2 无 `QTextDocument::setMarkdown()`，流式 Markdown 走 `md4c` → HTML → 标签白名单过滤 → `QTextBrowser::setHtml()`；代码只使用 Qt 5.3 已有的 `QTextCodec`/`QTextDecoder`、`QTextBrowser`、`QTextCursor`、`QTextCharFormat` 等 API；内联颜色使用 `QTextDocument` 支持的传统 `<font color>` 及有限 `<span style>` 子集。

### 8.5 已知限制

1. 单行提问，最大 16000 UTF-8 字节，禁止 `\n`/`\r`；无多行编辑与附件。
2. 预设问题硬编码在 `.ui` 中（2 条），修改需编辑 `.ui` 重新构建，无配置化/持久化。
3. chat 仅用 md4c 渲染 GFM 基础 Markdown（标题/列表/引用/代码块/表格/删除线等）并支持受控内联前景色；无代码语法高亮、无远程图片加载、无数学公式/图表，不接受任意 HTML 渲染；流式过程中结构标记与行内格式主要在结构变化或 `finishStream()` 后体现，颜色标签在闭合前后按 4.8 节规则即时渲染。
4. 无运行时设置界面：代理地址/开关是编译宏，切换直连需重新编译。
5. 历史读取严格校验：进程非 0 退出、缺少 `history_end` 或有未换行残留都会判定失败并禁用输入/发送，只能切换或新建恢复。
6. `consume()` 对以 `{` 开头但非法 JSON 的行直接判失败；非 `{` 行静默忽略。
7. 超时时间固定（10s/5s/15s），板上慢环境/慢代理下可能需要调整。
8. 当前工作区无自动化测试脚本/测试工程；已有验证多为临时离屏驱动测试（未纳入仓库）。
9. `build-AITestWindow-E2000Q-Release/` 存在之前移植遗留的 `moc_testwindow.cpp/.o` 等旧文件，建议清理后重建。
10. 界面为固定 1024×768 设计，未做 DPI/分辨率自适应（除 Qt 布局拉伸）；最小 850×560。
11. `StreamMarkdownView` 默认累积上限 200000 字符，超长会话会从头部截断，旧内容不再显示/无法向上滚动查看；历史/工具列表仍一次性加载，长历史性能待确认。
12. 链接仅显示样式不可点击跳转（`setOpenLinks(false)`），图片/Markdown 引用资源不加载。
13. 颜色仅支持文字前景色，且只接受 `#RGB`/`#RRGGBB` 十六进制颜色（`rgb()`、命名颜色不支持）；颜色标签依赖模型按提示词输出 `<font color="#RRGGBB">`，若模型输出其他 HTML 颜色写法会被过滤/转义；未收完的颜色标签在流式期间暂不显示，颜色标签未闭合期间每个防抖周期会全文重渲染，长段彩色的板上帧率/CPU 占用待确认。

---

## 9. 代码目录与开发约定

### 9.1 目录职责

```text
AITestWindow/
├── AITestWindow.pro          # qmake 工程：QT=core gui widgets，C++11，SOURCES/HEADERS/FORMS，md4c 按平台选择链接/rpath
├── AITestWindow.pro.user     # Qt Creator 本机配置（E2000Q kit），当前随仓库跟踪
├── main.cpp                  # 应用入口、UTF-8 codec、CLI 解析
├── mainwindow.h              # MainWindow 声明、结构体、状态字段
├── mainwindow.cpp            # 运行逻辑（进程/状态机/协议/键盘/高亮/Markdown 喂流）
├── mainwindow.ui             # 全部界面控件与布局（chat 提升为 StreamMarkdownView）
├── streammarkdownview.h      # 流式 Markdown 控件声明
├── streammarkdownview.cpp    # 流式 Markdown 控件实现（md4c + 防抖 + 增量/全文渲染 + 颜色标签白名单）
├── include/md4c/             # md4c 头文件（md4c.h、md4c-html.h）
└── lib/md4c/                 # md4c 平台库根目录（由 MD4C_PLATFORM 宏条件选择）
    ├── aarch64/              # ARM64 共享库（libmd4c*.so.0.5.3 及符号链接）
    └── mingw32/              # MinGW32 预留目录（当前为空）

doc/                                # 技术文档目录（随 Git 跟踪）
└── AITestWindow_TECHNICAL_DOC.md   # 本文档（当前 v1.1），后续版本迭代见第 10 章
.gitignore                          # 忽略 .workbuddy 与两个构建目录
build-AITestWindow-E2000Q-Release/  # 目标板 arm64 Release 构建输出（Git 忽略）
build-AITestWindow-unknown-Debug/   # 主机 Debug 构建输出（Git 忽略）
.workbuddy/                         # 工作过程记录（非构建依赖，Git 忽略）
```

### 9.2 开发约定（从现有代码归纳）

1. **界面全部放 `.ui`**：不通过代码 `new` 布局控件；`mainwindow.cpp` 只绑定指针、设置动态属性/尺寸/列宽、连接信号、更新文本。
2. **界面文案保持 ASCII 英文**：除 `presetList` 两条中文预设外，状态、按钮、错误信息、工具状态均为英文，降低目标板中文编码/字体依赖；新增文案默认英文。
3. **后端直连启动**：不调用 `start.sh`；统一 `--config <cfg> --jsonl <cmd>`；代理只通过子进程环境变量注入，且仅聊天进程；每次启动重建环境、清理代理变量。
4. **协议按行缓冲**：`consume()` 负责行切分、跳过空行/杂散文本、JSON object 校验与 `type` 检查；不要在别处直接 `readAllStandardOutput()` 拼 JSON。
5. **Markdown 渲染与纯文本边界**：chat 回答/历史统一经 `appendChatMarkdown()` -> `StreamMarkdownView::appendBytes()` 喂入，由控件用 md4c（`MD_DIALECT_GITHUB`）转 HTML 后经标签白名单过滤再 `setHtml()`；仅放行 Markdown 标准标签及 `<font color="#RRGGBB">`、`<span style="color:#RRGGBB">` 内联前景色，其余原始 HTML 一律转义，流结束必须 `finishStream()`；用户问题用 `escapeMarkdownInline()` 转义后再拼入 `You:` 模板；Think/工具详情继续用 `append()` 纯文本，不允许把模型输出直接 `setHtml()`。新增 Markdown 行为改动需同步 `doc/流式Markdown渲染方案.md` 与本文件 4.8 节。
6. **工具调用关联键**：实时轮次 `live_<seq>`、历史轮次 `turn_id`，统一使用 `turn + "/" + id` 的 `QHash` key；历史 `assistant.tool_calls` 先标 `Not returned`，`role=tool` 更新 `Returned`。
7. **状态集中管理**：所有控件启用状态经 `updateControls()`；权限判断先看 `isBusy()`；后台列表刷新不纳入 busy。
8. **Qt 5.3.2 兼容写法**：信号连接用 `static_cast`，避免 Qt 5.4/5.6/5.7/5.10 新 API；新增代码需用 `/opt/arm64-qt-5.3.2/bin/qmake` 交叉验证。
9. **无鼠标可操作**：按钮/列表通过全局 `eventFilter` 支持回车；输入框用 `returnPressed`；启动聚焦 `question`；任何交互修改后需验证 Enter 路径及焦点不误触。
10. **Git 版本管理与忽略规则**：仓库根目录已初始化 Git 并关联远端 `origin`（`https://github.com/Vitalemontea/CNC_AI_QT_TestWindow.git`），分支 `main` 跟踪 `origin/main`；当前 HEAD 为 `ba03881`（`doc fix`），tag `doc-v1.0` 指向 `35dbd59`；已跟踪 `.gitignore`、`AITestWindow/` 原有 6 个工程文件与 `doc/AITestWindow_TECHNICAL_DOC.md`；v1.1 新增的 `streammarkdownview.h/.cpp`、`include/md4c/`、`lib/md4c/`、`doc/流式Markdown渲染方案.md` 与本文档修改待提交并打 tag `doc-v1.1`；`.gitignore` 忽略 `.workbuddy`、`build-AITestWindow-E2000Q-Release`、`build-AITestWindow-unknown-Debug`。修改前先查看 `git status`/`git diff`，文档变更按第 10 章迭代契约登记版本。
11. **构建清理**：切换宏（如 `GSK_AGENTC_USE_PROXY`）后必须重新执行 qmake 并清理对象，避免旧定义/旧 `ui_mainwindow.h`/旧 moc 残留。

---

## 10. 文档版本管理与迭代契约

### 10.1 版本号规则与文件约定

- **唯一主文档**：`doc/AITestWindow_TECHNICAL_DOC.md`（本文件），随 Git 跟踪并推送到 `origin`；历史版本由 Git 提交和 tag `doc-vX.Y` 追溯，当前版本号同时记录在文首元数据与 10.2 版本记录表。
- **版本号格式**：`vMAJOR.MINOR`，必要时可加 `PATCH`（`vMAJOR.MINOR.PATCH`）。

| 位 | 递增条件 | 示例 |
| --- | --- | --- |
| MAJOR | 整体架构、后端启动方式、JSONL 协议/CLI 契约、部署形态发生不兼容变化 | v1.x → v2.0 |
| MINOR | 新增或调整模块、界面交互、配置项、流程、状态字段，且向后兼容 | v1.0 → v1.1 |
| PATCH | 文字勘误、格式、链接、图表微调，不改变技术事实 | v1.0 → v1.0.1 |

- **归档方式**：旧版由 Git 历史（tag `doc-vX.Y` 已包含 `doc/`）保留；如需离线交付快照，可复制到 `doc/archive/AITestWindow_TECHNICAL_DOC_v<旧版本>.md`（可选，随 `doc/` 一起提交），主文件只维护当前版本。

### 10.2 版本记录（只追加，不删除/不改写历史行）

| 版本 | 日期 | 状态 | 对应代码基线 | 变更摘要 | 修订 |
| --- | --- | --- | --- | --- | --- |
| v1.0 | 2026-12-30 | 基线（Baseline） | `main` / `origin/main` 提交 `35dbd59`，tag `doc-v1.0` 指向同一提交 | 首版：程序信息、概览、9 章正文（定位/架构/流程/模块/数据配置/接口/部署/非功能/目录约定）、待确认问题清单；文档位于 `doc/` 并随 Git 跟踪，仓库已推送 `origin`；`.gitignore` 忽略 `.workbuddy` 与两个 `build-*`；tag `doc-v1.0` 已对齐基线提交 `35dbd59` | 待确认 |
| v1.1 | 2026-12-31 | 修订完成（待提交并打 tag `doc-v1.1`） | 基于 `ba03881`（`doc fix`，父提交 `35dbd59` 为 tag `doc-v1.0`）的工作区修改 | 新增 `StreamMarkdownView`（`QTextBrowser` 子类 + md4c 0.5.3，33ms 防抖、UTF-8 流式解码、结构标记全文重建/纯文本增量、`finishStream` 定稿、`abortStream` 中断、200000 字符上限、滚动跟随）；新增受控内联颜色渲染：`<font color="#RRGGBB">` / `<span style="color:#RRGGBB">` 白名单、其余 HTML 转义、流式拆分标签隐藏与未闭合颜色全文重渲染、关闭后恢复默认前景色；`chat` 由 `QPlainTextEdit` 提升为该类，回答/历史流式 Markdown 渲染，用户问题转义；`.pro` 增加 md4c 头文件/动态库链接、`$ORIGIN` rpath 与 post-link 库拷贝；更新模块/配置/依赖/部署/性能/安全/兼容/限制/目录约定章节，新增待确认问题 15 | 待确认 |
| v2.0（预留） | 待定 | 待发布 | — | 架构/协议/部署形态级变更预留（发布时替换本行占位） | — |

### 10.3 迭代契约（强制约定）

1. **单一主文档**：技术说明只维护本文件，不另建副本；旧版本由 Git 历史（tag `doc-vX.Y`，含 `doc/`）与 10.2 版本记录表追溯，必要时另存 `doc/archive/` 快照。
2. **代码与文档同迭代交付**：凡影响行为、接口、界面、配置、编译宏、超时参数的代码修改，必须在同一次迭代内更新本文件对应章节；文档未同步视为迭代未完成，不得烧板发布。
3. **每次升版必做四项**：
   - 改文首元数据（文档版本、发布日期、对应代码基线）；
   - 在 10.2 追加一行版本记录（版本、日期、状态、代码提交/tag、变更摘要、修订人）；
   - 修订受影响章节，保持第 4 章模块说明的“职责/输入/输出/关键逻辑/注意事项”五段式；
   - 更新“待确认问题”清单：新问题追加编号，已闭环问题保留原文并标注结论与关闭版本。
4. **版本号选取**：按 10.1 规则由改动性质决定；一次迭代内多处小改可合并为一条版本记录，发布时只保留最终版本行。
5. **代码基线锚定**：文档发布 `vX.Y` 时，在仓库打轻量 tag `doc-vX.Y` 指向与文档一致的提交（`doc/` 随仓库跟踪，tag 同时锚定代码与文档），并在版本记录“对应代码基线”列填写该 tag 与短 commit。当前 tag `doc-v1.0` 指向基线提交 `35dbd59`（与 `main` / `origin/main` 一致）。
6. **文档状态定义**：`草案`（修改中，不可作为联调依据）→ `评审中` → `基线/已发布`（与代码基线和 tag 一致）→ `已废弃`（被新版取代，仅存于历史版本/tag）。
7. **禁止事项**：不得无记录修改版本号；不得删除或回写历史版本记录行；不得在文档中写入 API Key、密码等敏感信息；未验证内容必须标注“待确认”，不得编造；不得在 `doc/` 内混放构建产物。
8. **修订人**：当前维护者待确认；每次发布由实际修订人填写 10.2“修订”列。

### 10.4 迭代操作清单（按序执行）

1. 提交当前代码到 Git，保持工作区干净（`git status` 无未提交变更）。
2. 若是发布新版本：确认当前版本已提交到 Git（旧版可由 tag `doc-vX.Y` 追溯）；如需离线快照，可另存 `doc/archive/AITestWindow_TECHNICAL_DOC_v<当前版本>.md`。
3. 按 10.1 选定新版本号，更新文首元数据与 10.2 版本记录表中对应的预留行。
4. 修改代码/界面后，同步修订受影响章节与第 5 章配置清单（宏、超时、控件对象名等）。
5. 核对“待确认问题”清单，新增或闭环条目。
6. 完成 Qt 5.3.2 arm64 与主机两套构建验证，并将结果写入版本记录摘要。
7. 提交代码（含 `doc/AITestWindow_TECHNICAL_DOC.md`）并打 tag `doc-vX.Y`，推送 `main` 与 tag 到 `origin`；提交说明中引用文档版本号（如 `docs: sync AITestWindow_TECHNICAL_DOC v1.1`）。

---

## 待确认问题

1. **对接文档与脚本归属**：当前工作区未发现 `QT_INTEGRATION.md`、`start.sh`、`agent.conf`，这些文件是临时移出还是在其他目录？归档/部署时是否需要一并纳入仓库？（`QT_INTEGRATION.md` 的接口契约此前已提供，本文以其为准。）
2. **后端配置**：`/opt/gsk-agentc/config/agent.conf` 的字段清单、模型服务地址、API Key 管理方式、知识库/数据库路径均由后端定义，Qt 未读取；需要后端侧文档确认，不能由 Qt 代码推断。
3. **实际部署/烧录流程**：目标机二进制通过 Qt Creator Deploy、scp、SD 卡还是固件镜像方式部署？`.pro` 的 `target.path=/opt/AITestWindow/bin` 是否实际使用？待确认。
4. **目标机中文显示**：两条中文预设问题依赖板端中文字体；此前曾出现 `QIconvCodec ... iconv_open failed` 与中文不显示。目标机是否加载 `/opt/arm-qt/lib/fonts/GSK_CHS.ttf` 或设置 `LANG`？中文是否需改为英文/拼音？待确认。
5. **代理地址与开关**：`GSK_AGENTC_PROXY_URL` 默认 `http://192.168.1.69:18080` 是否为现场固定地址？是否需要改成运行时可配置（命令行/配置项/界面）而非编译宏？待确认。
6. **后端行为边界**：`gsk-agentc` 对重复 `--config`、多行/超长问题、并发登录、SQLite 锁、SIGTERM 保存耗时、工具调用字段结构的实际行为未在本仓库验证，待端到端联调确认。
7. **超时参数**：10s/5s/15s 在目标板慢代理、大模型首包时是否足够？是否需要调大或做成配置？待上板确认。
8. **性能与内存**：文档称目标板剩余可用内存约 83 MB；长历史/长回答/大量工具调用下的 UI 内存与卡顿未在板上实测，待确认；是否需要历史分页/虚拟化待定。
9. **构建目录残留**：`build-AITestWindow-E2000Q-Release/` 中仍有旧的 `moc_testwindow.cpp/.o` 等移植前产物；是否清理并统一由 Qt Creator 管理构建目录待确认。
10. **多实例/并发会话**：同一台板同时打开多个 `AITestWindow` 或命令行手动 `start.sh` 时的后端锁与数据一致性行为未验证，待确认。
11. **自动化测试**：当前仓库没有测试工程/CI/部署脚本；是否需要补充离屏 QtTest 或脚本化回归测试，待确认。
12. **窗口行为细节**：后台 `--list` 刷新期间仍允许发送/新建（`isBusy()` 不包含 Sessions 查询）；点击 New Chat 在列表查询进行中也可执行。该行为是否符合最终交互要求待确认。
13. **md4c 运行库部署**：构建产物 `AITestWindow` 运行时依赖与可执行同目录的 `libmd4c-html.so.0`、`libmd4c.so.0`（rpath `$ORIGIN`）；ARM64 库已归档在 `lib/md4c/aarch64/`，`lib/md4c/mingw32/` 为空待补充 Windows 库；目标板实际烧录方式是否会把这两份库一并拷贝到同一目录，还是放入系统库路径，待确认；主机 x86 可运行 md4c 库是否纳入仓库也待确认。
14. **Markdown 体验细节**：目标板 Qt 5.3.2 上 md4c 生成的表格/代码块/标题样式、中文字体显示、长会话 200000 字符截断后的可接受性，以及是否需要启用代码高亮/可点击链接，待上板确认。
15. **模型颜色输出约定**：颜色渲染依赖模型按系统提示词输出 `<font color="#RRGGBB">…</font>`（控件同时兼容 `<span style="color:#RRGGBB">…</span>`）；`agent.conf` 中系统提示词的具体配置位置、后端是否会过滤/改写这些标签、以及目标板上颜色显示与长段彩色文本的流式性能，待确认。

---

### 附：文档依据

- 当前源码：`AITestWindow/main.cpp`、`mainwindow.h`、`mainwindow.cpp`、`mainwindow.ui`、`streammarkdownview.h`、`streammarkdownview.cpp`、`AITestWindow.pro`、`AITestWindow.pro.user`、`include/md4c/*`、`lib/md4c/aarch64/*`、`lib/md4c/mingw32/`（空）。
- Markdown 需求规格：`doc/流式Markdown渲染方案.md`（本控件行为/性能/验收依据）。
- 构建与交互验证记录：`.workbuddy/memory/2026-12-24.md`（含键盘/回车、预设列表、代理环境、Qt 5.3.2 兼容等迭代记录；该目录当前由 `.gitignore` 忽略，仅存在于本地工作区）。
- v1.1 验证：Qt 5.3.2 arm64 交叉构建通过（含 md4c 链接、rpath、post-link 拷贝）；主机 Qt 5.15 + x86_64 md4c 0.5.3 临时构建下，离屏单元测试（防抖/UTF-8 跨块/结构渲染/abort/finish 幂等/滚动跟随/截断）与 MainWindow 集成测试（历史、New Chat、两轮流式 Markdown、停止）均通过；颜色能力专项测试 4 组通过（整段 `<font>`/`<span>` 着色与非法颜色拒绝、`<script>`/`<img>` 转义、颜色标签跨字节块拆分隐藏与未闭合期间持续着色、闭合后恢复默认前景色、`a < b` 与代码块字面量不被误解析）；测试工程未纳入仓库。
- 后端接口契约：此前提供的 `QT_INTEGRATION.md`（JSONL 事件、命令矩阵、Qt 5.3.2 适配要求）。该文件当前未出现在工作区，部署归档状态待确认。
