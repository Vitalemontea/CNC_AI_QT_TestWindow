#include "mainwindow.h"
#include "ui_mainwindow.h"
#include "streammarkdownview.h"
#include <QApplication>
#include <QCloseEvent>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTextCursor>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

// Compile-time switch for the chat process proxy environment:
//   1 = set https_proxy in the chat child process environment (offline dev board
//       reaching the API through the host-side CONNECT proxy)
//   0 = direct connection, no proxy variables are set
// The backend binary is always started directly with "--config <agent.conf>";
// start.sh is not used (see QT_INTEGRATION.md). --list / --history never get a proxy.
#ifndef GSK_AGENTC_USE_PROXY
#define GSK_AGENTC_USE_PROXY 1
#endif

#ifndef GSK_AGENTC_PROXY_URL
#define GSK_AGENTC_PROXY_URL "http://192.168.1.69:18080"
#endif

namespace {
QString escapeMarkdownInline(const QString &text)
{
    static const QString special = QStringLiteral("\\`*_{}[]()#+-.!>|~");
    QString out;
    out.reserve(text.size() + 16);
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch != QLatin1Char('\n') && ch != QLatin1Char('\r') && special.contains(ch))
            out.append(QLatin1Char('\\'));
        out.append(ch);
    }
    return out;
}

QString userTurnMarkdown(const QString &question)
{
    return QStringLiteral("You: %1\n\nAnswer:\n\n").arg(escapeMarkdownInline(question));
}

QString readableJson(const QString &text)
{
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(text.toUtf8(), &error);
    return error.error == QJsonParseError::NoError && !doc.isNull()
        ? QString::fromUtf8(doc.toJson(QJsonDocument::Indented)).trimmed() : text;
}

// Rebuild the child environment on every start so a reused QProcess never keeps
// a stale proxy, and so non-chat commands (--list / --history) stay proxy-free
// even when this process itself was launched from a shell with https_proxy set.
void applyProxyEnvironment(QProcess *process, bool useProxy)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("https_proxy"));
    env.remove(QStringLiteral("HTTPS_PROXY"));
    env.remove(QStringLiteral("http_proxy"));
    env.remove(QStringLiteral("HTTP_PROXY"));
    env.remove(QStringLiteral("all_proxy"));
    env.remove(QStringLiteral("ALL_PROXY"));
#if GSK_AGENTC_USE_PROXY
    if (useProxy) env.insert(QStringLiteral("https_proxy"), QStringLiteral(GSK_AGENTC_PROXY_URL));
#else
    Q_UNUSED(useProxy);
#endif
    process->setProcessEnvironment(env);
}
}

MainWindow::MainWindow(const QString &agent, const QString &config, QWidget *parent)
    : QMainWindow(parent), program_(QFileInfo(agent).absoluteFilePath()),
      config_(QFileInfo(config).absoluteFilePath()), ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    sessionLabel_ = ui->sessionLabel;
    new_ = ui->newSession; refresh_ = ui->refreshSessions;
    sessions_ = ui->sessions;
    presetList_ = ui->presetList;
    chat_ = ui->chat;
    think_ = ui->think;
    toolList_ = ui->tools; toolDetails_ = ui->toolDetails;
    toolList_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    toolList_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    input_ = ui->question;
    send_ = ui->send; stop_ = ui->stop;
    toggleDetails_ = ui->toggleDetails;
    status_ = ui->status;
#if GSK_AGENTC_USE_PROXY
    ui->paths->setText(QStringLiteral("Backend: %1\nConfig: %2\nProxy: %3")
                       .arg(program_, config_, QStringLiteral(GSK_AGENTC_PROXY_URL)));
#else
    ui->paths->setText(QStringLiteral("Backend: %1\nConfig: %2").arg(program_, config_));
#endif
    applyDetailsVisible(false);
    ui->toolSplit->setSizes({110, 190});
    ui->details->setSizes({270, 330});
    ui->split->setSizes({200, 580, 260});
    ui->split->setStretchFactor(0, 0); ui->split->setStretchFactor(1, 2); ui->split->setStretchFactor(2, 1);

    selectionFrame_ = new QFrame(this);
    selectionFrame_->setObjectName("selectionFrame");
    selectionFrame_->setStyleSheet("QFrame#selectionFrame { border: 2px solid #1e90ff; background: transparent; }");
    selectionFrame_->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    selectionFrame_->hide();
    qApp->installEventFilter(this);

    agent_ = new QProcess(this); query_ = new QProcess(this);
    agent_->setProcessChannelMode(QProcess::SeparateChannels);
    query_->setProcessChannelMode(QProcess::SeparateChannels);
    startupTimer_ = new QTimer(this); startupTimer_->setSingleShot(true); startupTimer_->setInterval(10000);
    stopTimer_ = new QTimer(this); stopTimer_->setSingleShot(true); stopTimer_->setInterval(5000);
    queryTimer_ = new QTimer(this); queryTimer_->setSingleShot(true); queryTimer_->setInterval(15000);

    connect(send_, &QPushButton::clicked, this, &MainWindow::sendQuestion);
    connect(input_, &QLineEdit::returnPressed, this, &MainWindow::sendQuestion);
    connect(new_, &QPushButton::clicked, this, [this] { requestSwitch(QString()); });
    connect(refresh_, &QPushButton::clicked, this, &MainWindow::refreshSessions);
    connect(stop_, &QPushButton::clicked, this, &MainWindow::stopGeneration);
    connect(sessions_, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        requestSwitch(item->data(Qt::UserRole).toString());
    });
    connect(toolList_, &QTreeWidget::itemSelectionChanged, this, &MainWindow::showSelectedTool);
    connect(toggleDetails_, &QPushButton::toggled, this, &MainWindow::applyDetailsVisible);
    connect(presetList_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *item, QListWidgetItem *) {
        choosePreset(item, false);
    });
    connect(presetList_, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        choosePreset(item, true);
    });
    connect(presetList_, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        choosePreset(item, true);
    });
    connect(agent_, &QProcess::readyReadStandardOutput, this, &MainWindow::readAgent);
    connect(agent_, &QProcess::readyReadStandardError, this, [this] {
        stderrText_ += QString::fromUtf8(agent_->readAllStandardError());
        stderrText_ = stderrText_.right(4096);
    });
    connect(agent_, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) { onAgentFinished(code); });
    connect(agent_, static_cast<void(QProcess::*)(QProcess::ProcessError)>(&QProcess::error), this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        startupTimer_->stop(); stopTimer_->stop();
        awaitingSession_ = false; stopping_ = false;
        finishRound(QStringLiteral("Backend failed to start: %1").arg(agent_->errorString()));
        updateControls();
        if (closing_) close();
    });
    connect(query_, &QProcess::readyReadStandardOutput, this, &MainWindow::readQuery);
    connect(query_, &QProcess::readyReadStandardError, this, [this] {
        queryStderr_ += QString::fromUtf8(query_->readAllStandardError());
        queryStderr_ = queryStderr_.right(4096);
    });
    connect(query_, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus) { finishQuery(code); });
    connect(query_, static_cast<void(QProcess::*)(QProcess::ProcessError)>(&QProcess::error), this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            queryFailed_ = true; queryStderr_ = query_->errorString(); finishQuery(1);
        }
    });
    connect(startupTimer_, &QTimer::timeout, this, [this] {
        finishRound(QStringLiteral("Backend did not return a session event; update backend and ensure --jsonl is supported."));
        stopGeneration();
    });
    connect(stopTimer_, &QTimer::timeout, this, [this] {
        if (agent_->state() != QProcess::NotRunning) {
            status_->setText(QStringLiteral("Backend did not exit in time; killed. Last turn may not be fully saved."));
            agent_->kill();
        }
    });
    connect(queryTimer_, &QTimer::timeout, this, [this] {
        queryFailed_ = true; queryStderr_ = QStringLiteral("History/list query timed out"); query_->kill();
    });
    updateControls();
    input_->setFocus();
    QTimer::singleShot(0, this, SLOT(refreshSessions()));
}

MainWindow::~MainWindow()
{
    // Fallback only; normal window close finishes asynchronously in closeEvent.
    for (auto *process : {agent_, query_}) {
        process->disconnect(this);
        if (process->state() != QProcess::NotRunning) {
            process->terminate();
            if (!process->waitForFinished(1500)) { process->kill(); process->waitForFinished(1000); }
        }
    }
    delete ui;
}

bool MainWindow::isBusy() const
{
    // A background session-list refresh must not block the chat; only a history
    // load (which owns the visible conversation) makes the window busy.
    return generating_ || awaitingSession_ || stopping_ || switching_ ||
           queryKind_ == Query::History;
}

void MainWindow::choosePreset(QListWidgetItem *item, bool focusInput)
{
    if (!item) return;
    input_->setText(item->text());
    if (focusInput) {
        input_->setFocus();
        input_->setCursorPosition(input_->text().size());
    }
}

bool MainWindow::activateWithEnter(QWidget *focus)
{
    if (!focus || !focus->isEnabled()) return false;
    if (auto *button = qobject_cast<QPushButton *>(focus)) {
        button->click();
        return true;
    }
    if (focus == presetList_) {
        QListWidgetItem *item = presetList_->currentItem();
        if (item) choosePreset(item, true);
        return true;
    }
    if (focus == sessions_) {
        QListWidgetItem *item = sessions_->currentItem();
        if (item) requestSwitch(item->data(Qt::UserRole).toString());
        return true;
    }
    return false;
}

void MainWindow::applyDetailsVisible(bool showDetails)
{
    // Right side swaps between the preset question list (default) and the
    // Think / Tool Calls panels; the toggle button controls which one is shown.
    ui->rightStack->setCurrentWidget(showDetails ? static_cast<QWidget *>(ui->details) : static_cast<QWidget *>(ui->presetGroup));
    toggleDetails_->setText(showDetails ? QStringLiteral("Hide Details") : QStringLiteral("Show Details"));
    updateSelectionFrame();
}

void MainWindow::updateControls()
{
    const bool idle = !isBusy() && !closing_;
    const bool noQuery = queryKind_ == Query::None;
    new_->setEnabled(idle); refresh_->setEnabled(idle && noQuery);
    sessions_->setEnabled(idle && noQuery);
    // Keep the input focused/enabled while generating and during background
    // list refreshes so pressing Enter to send does not move focus onto another
    // button; Send stays disabled until the round finishes, and sendQuestion()
    // ignores input while busy. Only history loading (historyValid_ == false),
    // switching sessions or closing disable the input.
    input_->setEnabled(!closing_ && !switching_ && historyValid_);
    send_->setEnabled(idle && historyValid_);
    presetList_->setEnabled(!closing_ && !switching_ && historyValid_);
    stop_->setEnabled(!closing_ && !stopping_ && (generating_ || awaitingSession_));
}

void MainWindow::append(QPlainTextEdit *edit, const QString &text)
{
    if (text.isEmpty()) return;
    auto *bar = edit->verticalScrollBar();
    const bool follow = bar->value() >= bar->maximum() - 4;
    QTextCursor cursor(edit->document()); cursor.movePosition(QTextCursor::End);
    cursor.insertText(text); // Plain text: model output never becomes active HTML.
    if (follow) bar->setValue(bar->maximum());
}

void MainWindow::appendChatMarkdown(const QString &markdown)
{
    if (markdown.isEmpty()) return;
    chat_->appendBytes(markdown.toUtf8());
}

bool MainWindow::consume(QByteArray &buffer, const QByteArray &data,
                         const std::function<void(const QJsonObject &)> &receive)
{
    buffer += data;
    const int maxLine = 16 * 1024 * 1024;
    for (;;) {
        const auto newline = buffer.indexOf('\n');
        if (newline < 0) return buffer.size() <= maxLine;
        if (newline > maxLine) return false;
        const QByteArray line = buffer.left(newline).trimmed();
        buffer.remove(0, newline + 1);
        if (line.isEmpty()) continue;
        // --jsonl output is one JSON object per line; skip any stray non-JSON text.
        if (line.at(0) != '{') continue;
        QJsonParseError error;
        const auto json = QJsonDocument::fromJson(line, &error);
        if (error.error != QJsonParseError::NoError || !json.isObject()) return false;
        const auto object = json.object();
        if (!object.value("type").isString()) return false;
        receive(object);
    }
}

void MainWindow::readAgent()
{
    if (!consume(agentBuffer_, agent_->readAllStandardOutput(), [this](const QJsonObject &o) { onAgentEvent(o); })) {
        finishRound(QStringLiteral("Backend output is not valid JSON Lines; check backend and --jsonl support."));
        stopGeneration();
    }
}

void MainWindow::readQuery()
{
    if (!consume(queryBuffer_, query_->readAllStandardOutput(), [this](const QJsonObject &o) { onQueryEvent(o); })) {
        queryFailed_ = true; queryStderr_ = QStringLiteral("Cannot parse history/list JSON Lines"); query_->kill();
    }
}

void MainWindow::refreshSessions()
{
    if (isBusy() || closing_ || queryKind_ != Query::None || query_->state() != QProcess::NotRunning) return;
    beginQuery(Query::Sessions);
}

void MainWindow::beginQuery(Query kind)
{
    queryKind_ = kind; queryBuffer_.clear(); queryStderr_.clear();
    queryFailed_ = false; gotQueryEnd_ = false;
    QStringList args = {"--config", config_, "--jsonl"};
    if (kind == Query::Sessions) {
        args << "--list"; status_->setText(QStringLiteral("Loading session list..."));
    } else {
        args << "--history" << sessionId_; status_->setText(QStringLiteral("Loading saved history..."));
        historyValid_ = false;
    }
    updateControls();
    // --list / --history are offline commands: never pass a proxy environment.
    applyProxyEnvironment(query_, false);
    query_->start(program_, args);
    queryTimer_->start();
}

void MainWindow::onQueryEvent(const QJsonObject &event)
{
    const auto type = event.value("type").toString();
    if (type == "error") { queryFailed_ = true; queryStderr_ = event.value("text").toString(); return; }
    if (queryKind_ == Query::Sessions && type == "sessions" && event.value("list").isArray()) {
        const QSignalBlocker block(sessions_);
        sessions_->clear();
        for (const auto &value : event.value("list").toArray()) {
            const auto session = value.toObject();
            const auto id = session.value("id").toString();
            if (id.isEmpty()) continue;
            const auto title = session.value("title").toString();
            auto *item = new QListWidgetItem(title.isEmpty() ? QStringLiteral("New chat - %1").arg(id.left(8)) : title, sessions_);
            item->setData(Qt::UserRole, id); item->setToolTip(id);
            if (id == sessionId_) sessions_->setCurrentItem(item);
        }
        gotQueryEnd_ = true;
    } else if (queryKind_ == Query::History) {
        if (event.value("session_id").toString() != sessionId_) { queryFailed_ = true; return; }
        if (type == "history_begin") {
            sessionLabel_->setText(event.value("title").toString() + " - " + sessionId_);
        } else if (type == "history_message") onHistoryMessage(event);
        else if (type == "history_end") { finishHistoryTurn(); gotQueryEnd_ = true; }
        else queryFailed_ = true;
    } else queryFailed_ = true;
}

void MainWindow::finishQuery(int code)
{
    if (queryKind_ == Query::None) return;
    readQuery(); queryTimer_->stop();
    const Query kind = queryKind_;
    const bool success = code == 0 && !queryFailed_ && gotQueryEnd_ && queryBuffer_.trimmed().isEmpty();
    queryKind_ = Query::None;
    if (kind == Query::History) historyValid_ = success;
    if (!success) {
        if (!generating_ && !awaitingSession_ && !stopping_ && !closing_) {
            status_->setText(QStringLiteral("Load failed: %1; check path, permissions, and backend --history support.")
                             .arg(queryStderr_.isEmpty() ? QStringLiteral("missing complete end event") : queryStderr_.trimmed()));
        }
    } else if (!generating_ && !awaitingSession_ && !stopping_) {
        status_->setText(kind == Query::History ? QStringLiteral("History loaded (incomplete turns are not resumed).")
                                               : QStringLiteral("Ready - select a session or send a new question"));
    }
    if (kind == Query::History) chat_->finishStream();
    updateControls();
    if (closing_) close();
}

void MainWindow::clearConversation()
{
    chat_->clear(); think_->clear(); toolDetails_->clear();
    toolList_->clear(); tools_.clear(); lastHistoryTurn_.clear(); selectedTurn_.clear();
    roundNumber_ = 0; historyIncomplete_ = false; historyValid_ = true; roundOpen_ = false;
    input_->clear();
}

void MainWindow::requestSwitch(const QString &id)
{
    if (isBusy() || closing_) return;
    if (!id.isEmpty() && queryKind_ != Query::None) return;
    targetSession_ = id;
    switching_ = true;
    if (id.isEmpty()) {
        // "New Chat" clears the view first; backend creates the session on first send.
        clearConversation(); sessionId_.clear();
        sessions_->clearSelection(); sessions_->setCurrentRow(-1);
        sessionLabel_->setText(QStringLiteral("New chat - session created on first send"));
        status_->setText(QStringLiteral("New chat..."));
    } else {
        status_->setText(QStringLiteral("Switching session..."));
    }
    updateControls();
    if (agent_->state() == QProcess::NotRunning) finishSwitch();
    else { agent_->closeWriteChannel(); stopTimer_->start(); }
}

void MainWindow::finishSwitch()
{
    clearConversation(); sessionId_ = targetSession_; switching_ = false;
    if (sessionId_.isEmpty()) {
        sessions_->clearSelection(); sessions_->setCurrentRow(-1);
        sessionLabel_->setText(QStringLiteral("New chat - session created on first send"));
        status_->setText(QStringLiteral("Ready - send the first question to create a session"));
        updateControls(); input_->setFocus();
    } else beginQuery(Query::History);
}

void MainWindow::finishHistoryTurn()
{
    if (lastHistoryTurn_.isEmpty()) return;
    appendChatMarkdown(historyIncomplete_ ? QStringLiteral("\n[Incomplete]\n\n") : QStringLiteral("\n\n"));
    if (historyIncomplete_) append(think_, QStringLiteral("\n[Incomplete]\n"));
    lastHistoryTurn_.clear(); historyIncomplete_ = false;
}

void MainWindow::onHistoryMessage(const QJsonObject &event)
{
    const auto turn = event.value("turn_id").toString();
    if (turn != lastHistoryTurn_) { finishHistoryTurn(); lastHistoryTurn_ = turn; roundNumber_++; }
    if (event.value("turn_status").toString() != "complete") historyIncomplete_ = true;
    const auto role = event.value("role").toString();
    if (role == "user") {
        appendChatMarkdown(userTurnMarkdown(event.value("content").toString()));
        append(think_, QStringLiteral("\nTurn %1 - %2\n").arg(roundNumber_).arg(event.value("content").toString()));
    } else if (role == "assistant") {
        appendChatMarkdown(event.value("content").toString());
        append(think_, event.value("reasoning_content").toString());
        for (const auto &value : event.value("tool_calls").toArray()) {
            const auto call = value.toObject(), fn = call.value("function").toObject();
            const auto id = call.value("id").toString();
            showTool(turn, id, fn.value("name").toString(), fn.value("arguments").toString(), QString(), false);
            tools_[turn + '/' + id].item->setText(1, QStringLiteral("Not returned"));
        }
    } else if (role == "tool") {
        showTool(turn, event.value("tool_call_id").toString(), QString(), QString(), event.value("content").toString(), true);
    }
}

void MainWindow::sendQuestion()
{
    if (isBusy() || !historyValid_ || closing_) return;
    const auto question = input_->text().trimmed();
    if (question.isEmpty()) return;
    if (question.contains('\n') || question.contains('\r') || question.toUtf8().size() > 16000) {
        status_->setText(QStringLiteral("Send a single-line question up to 16000 UTF-8 bytes.")); return;
    }
    input_->clear(); pendingInput_ = question;
    selectedTurn_ = "live_" + QString::number(++liveSequence_);
    ++roundNumber_; roundOpen_ = true; generating_ = true;
    appendChatMarkdown(userTurnMarkdown(question));
    append(think_, QStringLiteral("\nTurn %1 - %2\n").arg(roundNumber_).arg(question));
    status_->setText(QStringLiteral("Generating..."));
    if (agent_->state() == QProcess::Running) writeQuestion();
    else {
        agentBuffer_.clear(); stderrText_.clear(); awaitingSession_ = true;
        QStringList args = {"--config", config_, "--jsonl"};
        if (sessionId_.isEmpty()) args << "--new"; else args << "--session" << sessionId_;
        // Chat needs network access: set the proxy on every launch (or clear it
        // when direct mode is compiled in) right before start().
        applyProxyEnvironment(agent_, true);
        agent_->start(program_, args); startupTimer_->start();
    }
    updateControls();
}

void MainWindow::writeQuestion()
{
    if (pendingInput_.isEmpty() || stopping_ || closing_) return;
    QByteArray bytes = pendingInput_.toUtf8() + '\n';
    pendingInput_.clear();
    if (agent_->write(bytes) != bytes.size()) {
        finishRound(QStringLiteral("Failed to write input to backend")); stopGeneration();
    }
}

void MainWindow::onAgentEvent(const QJsonObject &event)
{
    const QString type = event.value("type").toString();
    if (type == "session") {
        startupTimer_->stop(); awaitingSession_ = false;
        const QString id = event.value("id").toString();
        if (id.isEmpty() || (!sessionId_.isEmpty() && sessionId_ != id)) {
            finishRound(QStringLiteral("Backend returned a different session ID")); stopGeneration(); return;
        }
        sessionId_ = id;
        sessionLabel_->setText((event.value("title").toString().isEmpty() ? QStringLiteral("Current session") : event.value("title").toString()) + " - " + id);
        writeQuestion(); updateControls(); return;
    }
    if (type == "error") { finishRound(event.value("text").toString()); return; }
    if (!roundOpen_) return;
    if (type == "answer") appendChatMarkdown(event.value("text").toString());
    else if (type == "think") append(think_, event.value("text").toString());
    else if (type == "tool_call") {
        showTool(selectedTurn_, event.value("id").toString(), event.value("name").toString(), event.value("args").toString(), QString(), false);
    } else if (type == "tool_result") {
        showTool(selectedTurn_, event.value("id").toString(), event.value("name").toString(), QString(), event.value("text").toString(), true);
    } else if (type == "done") finishRound();
}

void MainWindow::finishRound(const QString &error)
{
    if (roundOpen_) {
        appendChatMarkdown(error.isEmpty() ? QStringLiteral("\n\n") : QStringLiteral("\n[Incomplete: %1]\n\n").arg(error));
        chat_->finishStream();
        if (!error.isEmpty()) {
            for (auto it = tools_.begin(); it != tools_.end(); ++it) {
                if (it.key().startsWith(selectedTurn_ + '/') && it->result.isEmpty())
                    it->item->setText(1, QStringLiteral("Incomplete"));
            }
        }
    }
    roundOpen_ = false; generating_ = false; awaitingSession_ = false;
    startupTimer_->stop(); pendingInput_.clear();
    status_->setText(error.isEmpty() ? QStringLiteral("Answer complete") : QStringLiteral("Error: %1").arg(error));
    updateControls();
    if (!stopping_ && !switching_ && !closing_ && error.isEmpty()) refreshSessions();
}

void MainWindow::stopGeneration()
{
    if (stopping_) return;
    if (agent_->state() == QProcess::NotRunning) { finishRound(QStringLiteral("Stopped")); return; }
    stopping_ = true; startupTimer_->stop(); pendingInput_.clear();
    chat_->abortStream();
    status_->setText(QStringLiteral("Stopping, saving partial output...")); updateControls();
    agent_->terminate(); stopTimer_->start();
}

void MainWindow::onAgentFinished(int code)
{
    readAgent(); startupTimer_->stop(); stopTimer_->stop();
    const bool requestedStop = stopping_;
    stopping_ = false;
    if (roundOpen_ || generating_ || awaitingSession_) {
        finishRound(requestedStop || closing_ ? QStringLiteral("Stopped; answer incomplete")
                    : QStringLiteral("Backend exited (%1): %2").arg(code).arg(stderrText_.trimmed()));
    }
    agentBuffer_.clear(); awaitingSession_ = false;
    if (closing_) { close(); return; }
    if (switching_) { finishSwitch(); return; }
    if (requestedStop) status_->setText(QStringLiteral("Stopped; you can switch sessions or continue asking."));
    updateControls();
}

void MainWindow::showTool(const QString &turn, const QString &id, const QString &name,
                          const QString &args, const QString &result, bool completed)
{
    const QString key = turn + '/' + id;
    auto &tool = tools_[key];
    if (!tool.item) {
        tool.item = new QTreeWidgetItem(toolList_);
        tool.item->setData(0, Qt::UserRole, key); tool.id = id;
    }
    if (!name.isEmpty()) tool.name = name;
    if (!args.isEmpty()) tool.args = args;
    if (completed) tool.result = result;
    tool.item->setText(0, tool.name.isEmpty() ? id : tool.name);
    tool.item->setText(1, completed ? QStringLiteral("Returned") : QStringLiteral("Running"));
    tool.item->setToolTip(0, id);
    toolList_->setCurrentItem(tool.item);
    showSelectedTool();
}

void MainWindow::showSelectedTool()
{
    auto *item = toolList_->currentItem();
    if (!item) { toolDetails_->clear(); return; }
    const auto tool = tools_.value(item->data(0, Qt::UserRole).toString());
    toolDetails_->setPlainText(QStringLiteral("Call ID: %1\n\nArguments:\n%2\n\nResult:\n%3")
                              .arg(tool.id, readableJson(tool.args), readableJson(tool.result)));
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (agent_->state() == QProcess::NotRunning && query_->state() == QProcess::NotRunning) { event->accept(); return; }
    closing_ = true; updateControls(); event->ignore();
    if (query_->state() != QProcess::NotRunning) query_->terminate();
    if (agent_->state() != QProcess::NotRunning) {
        stopping_ = true; chat_->abortStream(); agent_->terminate(); stopTimer_->start();
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            auto *target = qobject_cast<QWidget *>(watched);
            QWidget *focus = (target && (qobject_cast<QPushButton *>(target) ||
                                         target == presetList_ || target == sessions_))
                ? target : QApplication::focusWidget();
            if (!focus || (focus != this && !isAncestorOf(focus)))
                focus = target;
            if (focus && (focus == this || isAncestorOf(focus))) {
                if (key->isAutoRepeat()) return true;
                if (activateWithEnter(focus)) return true;
            }
        }
    }
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::FocusIn) {
        auto *widget = qobject_cast<QWidget *>(watched);
        if (widget && widget != selectionFrame_) selectWidget(widget);
    } else if (event->type() == QEvent::Resize || event->type() == QEvent::Move) {
        if (watched == this || watched == selectedWidget_.data()) updateSelectionFrame();
    } else if (event->type() == QEvent::Hide) {
        if (watched == this || watched == selectedWidget_.data()) selectionFrame_->hide();
    } else if (event->type() == QEvent::Show) {
        if (watched == this || watched == selectedWidget_.data()) updateSelectionFrame();
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::selectWidget(QWidget *widget)
{
    if (!widget || widget == this || widget == selectionFrame_) return;
    // Walk up from internal children (viewport, scrollbar, header...) to the nearest named widget.
    QWidget *target = widget;
    while (target && target != this && target->objectName().isEmpty()) target = target->parentWidget();
    if (!target || target == this || target == selectionFrame_) return;
    // Only widgets belonging to this window.
    bool inside = false;
    for (QWidget *w = target; w; w = w->parentWidget()) {
        if (w == this) { inside = true; break; }
    }
    if (!inside) return;
    selectedWidget_ = target;
    updateSelectionFrame();
}

void MainWindow::updateSelectionFrame()
{
    QWidget *w = selectedWidget_.data();
    if (!selectionFrame_) return;
    if (!w || !w->isVisible() || !isVisible()) { selectionFrame_->hide(); return; }
    const QRect rect(w->mapTo(this, QPoint(0, 0)), w->size());
    selectionFrame_->setGeometry(rect.adjusted(-1, -1, 1, 1));
    selectionFrame_->show();
    selectionFrame_->raise();
}
