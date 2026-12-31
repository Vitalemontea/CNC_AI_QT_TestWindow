#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QHash>
#include <QJsonObject>
#include <QByteArray>
#include <QPointer>
#include <functional>

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class QProcess;
class QTimer;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class StreamMarkdownView;
class QPushButton;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;
class QCloseEvent;
class QFrame;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(const QString &agent, const QString &config, QWidget *parent = nullptr);
    ~MainWindow();
    bool isBusy() const;
    QString currentSession() const { return sessionId_; }
protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
private slots:
    void refreshSessions();
private:
    enum class Query { None, Sessions, History };
    struct Tool {
        QTreeWidgetItem *item = nullptr;
        QString id, name, args, result;
    };
    QString program_, config_, sessionId_, pendingInput_, lastHistoryTurn_;
    QString targetSession_, selectedTurn_, stderrText_, queryStderr_;
    bool generating_ = false, awaitingSession_ = false, stopping_ = false;
    bool switching_ = false, closing_ = false, roundOpen_ = false;
    bool historyValid_ = true, queryFailed_ = false, gotQueryEnd_ = false;
    bool historyIncomplete_ = false;
    int roundNumber_ = 0, liveSequence_ = 0;
    Query queryKind_ = Query::None;
    QProcess *agent_, *query_;
    QTimer *startupTimer_, *stopTimer_, *queryTimer_;
    QByteArray agentBuffer_, queryBuffer_;
    QHash<QString, Tool> tools_;
    QListWidget *sessions_, *presetList_;
    StreamMarkdownView *chat_;
    QPlainTextEdit *think_, *toolDetails_;
    QTreeWidget *toolList_;
    QLineEdit *input_;
    QPushButton *new_, *refresh_, *send_, *stop_, *toggleDetails_;
    QLabel *status_, *sessionLabel_;
    Ui::MainWindow *ui;
    QFrame *selectionFrame_ = nullptr;
    QPointer<QWidget> selectedWidget_;
    void selectWidget(QWidget *widget);
    void updateSelectionFrame();
    void applyDetailsVisible(bool showDetails);
    void choosePreset(QListWidgetItem *item, bool focusInput);
    bool activateWithEnter(QWidget *focus);
    void updateControls();
    void requestSwitch(const QString &id);
    void finishSwitch();
    void clearConversation();
    void beginQuery(Query kind);
    void finishQuery(int code);
    void onQueryEvent(const QJsonObject &event);
    void onHistoryMessage(const QJsonObject &event);
    void finishHistoryTurn();
    void sendQuestion();
    void writeQuestion();
    void stopGeneration();
    void onAgentEvent(const QJsonObject &event);
    void onAgentFinished(int code);
    void finishRound(const QString &error = QString());
    void append(QPlainTextEdit *edit, const QString &text);
    void appendChatMarkdown(const QString &markdown);
    bool consume(QByteArray &buffer, const QByteArray &data,
                 const std::function<void(const QJsonObject &)> &receive);
    void readAgent();
    void readQuery();
    void showTool(const QString &turn, const QString &id, const QString &name,
                  const QString &args, const QString &result, bool completed);
    void showSelectedTool();
};
#endif // MAINWINDOW_H
