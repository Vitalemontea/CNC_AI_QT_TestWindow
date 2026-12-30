#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTextCodec>
#include <QDir>

int main(int argc, char *argv[])
{
    QTextCodec::setCodecForLocale(QTextCodec::codecForName("UTF-8"));
    QApplication a(argc, argv);
    QApplication::setApplicationName("gsk-agentc-test");
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("GSK-AgentC local Qt test window"));
    parser.addHelpOption();
    const QByteArray envPrefix = qgetenv("GSK_AGENTC_HOME");
    QString prefix = envPrefix.isEmpty() ? QStringLiteral("/opt/gsk-agentc") : QString::fromLocal8Bit(envPrefix);
    parser.addOption(QCommandLineOption("agent", QStringLiteral("Local C backend executable"), "file", QDir(prefix).filePath("bin/gsk-agentc")));
    parser.addOption(QCommandLineOption("config", QStringLiteral("Local agent.conf"), "file", QDir(prefix).filePath("config/agent.conf")));
    parser.process(a);
    MainWindow w(parser.value("agent"), parser.value("config"));
    w.show();
    return a.exec();
}
