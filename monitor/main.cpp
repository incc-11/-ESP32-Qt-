#include "mainwindow.h"

#include <QApplication>
#include <QDir>
#include <QStringList>

// 用法：Monitor.exe [端口] [--db 数据库文件]
//   端口          默认 9000
//   --db <path>   默认 <exe目录>/data/monitor.db（目录不存在会自动创建）
int main(int argc, char *argv[])
{
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Monitor"));
    app.setApplicationVersion(QStringLiteral("0.2"));

    quint16 port = 9000;
    QString dbPath;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString a = args.at(i);
        if (a == QStringLiteral("--db") && i + 1 < args.size()) {
            dbPath = args.at(++i);
            continue;
        }
        if (a == QStringLiteral("--port") && i + 1 < args.size()) {
            bool ok = false;
            const uint v = args.at(++i).toUInt(&ok);
            if (ok && v > 0 && v < 65536)
                port = static_cast<quint16>(v);
            continue;
        }
        bool ok = false;
        const uint v = a.toUInt(&ok);
        if (ok && v > 0 && v < 65536)
            port = static_cast<quint16>(v);
    }

    if (dbPath.isEmpty())
        dbPath = QCoreApplication::applicationDirPath() + QStringLiteral("/data/monitor.db");

    MainWindow w(port, dbPath);
    w.show();
    return app.exec();
}
