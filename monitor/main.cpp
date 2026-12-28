#include "mainwindow.h"

#include <QApplication>
#include <QStringList>

// 用法：Monitor.exe [端口]        默认 9000
int main(int argc, char *argv[])
{
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Monitor"));
    app.setApplicationVersion(QStringLiteral("0.1"));

    quint16 port = 9000;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        bool ok = false;
        const uint v = args.at(i).toUInt(&ok);
        if (ok && v > 0 && v < 65536) {
            port = static_cast<quint16>(v);
            break;
        }
    }

    MainWindow w(port);
    w.show();
    return app.exec();
}
