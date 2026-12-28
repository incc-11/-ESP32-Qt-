#include "simwindow.h"

#include <QApplication>
#include <QStringList>

// 用法：Simulator.exe [--host 127.0.0.1] [--port 9000] [--nodes 3] [--period 1000] [--start]
//   --start  窗口打开后立即开始连接与上报（免去手点"启动模拟"，便于一键演示/录屏）
int main(int argc, char *argv[])
{
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Simulator"));
    app.setApplicationVersion(QStringLiteral("0.1"));

    QString host;
    quint16 port = 0;
    int nodes = 0;
    int periodMs = 0;
    bool autoStart = false;

    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString a = args.at(i);
        if (a == QLatin1String("--start")) {
            autoStart = true;
        } else if (a == QLatin1String("--host") && i + 1 < args.size()) {
            host = args.at(++i);
        } else if (a == QLatin1String("--port") && i + 1 < args.size()) {
            port = static_cast<quint16>(args.at(++i).toUInt());
        } else if (a == QLatin1String("--nodes") && i + 1 < args.size()) {
            nodes = args.at(++i).toInt();
        } else if (a == QLatin1String("--period") && i + 1 < args.size()) {
            periodMs = args.at(++i).toInt();
        }
    }

    SimWindow w(host, port, nodes, periodMs, autoStart);
    w.show();
    return app.exec();
}
