// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mds/mds_client.hpp"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtConcurrentRun>
#include <QtEndian>

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return 1;

    bool readAfterFailedOpen = false;
    int connections = 0;
    int validOpens = 0;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        auto* socket = server.nextPendingConnection();
        ++connections;
        QObject::connect(socket, &QTcpSocket::readyRead, socket,
                         [&, socket, missing = false]() mutable {
            while (socket->bytesAvailable() >= 48) {
                QByteArray header = socket->peek(48);
                const int size = qFromBigEndian<qint32>(header.constData());
                if (socket->bytesAvailable() < size) return;
                const auto expr = socket->read(size).mid(48);
                int scalar = 1;
                if (expr.startsWith("TreeOpen(")) {
                    missing = expr.endsWith(",102)");
                    if (!missing) ++validOpens;
                    // The server still has its previous tree after returning this even status.
                    scalar = missing ? 265392154 : 265388041;
                } else if (expr != "JAVA_USER") {
                    readAfterFailedOpen |= missing;
                }
                const bool waveform = expr.contains("fs_float") || expr.contains("test_time");
                QByteArray body(waveform ? 8 : 4, '\0');
                qToBigEndian<qint32>(scalar, body.data());
                if (waveform) qToBigEndian<qint32>(2, body.data() + 4);
                qToBigEndian<qint32>(48 + body.size(), header.data());
                qToBigEndian<qint32>(1, header.data() + 4);
                qToBigEndian<qint16>(4, header.data() + 8);
                header[13] = 8; // DTYPE_L
                socket->write(header + body);
            }
        });
    });

    const QString endpoint = QString("127.0.0.1:%1").arg(server.serverPort());
    QFutureWatcher<bool> watcher;
    QObject::connect(&watcher, &QFutureWatcher<bool>::finished, &app, &QCoreApplication::quit);
    watcher.setFuture(QtConcurrent::run([endpoint] {
        SignalSpec signal;
        signal.serverIp = endpoint;
        signal.experiment = "pcs_east";
        signal.yExpr = "\\ip";
        signal.xExpr = "test_time";
        signal.readMode = DataReadMode::Full;
        PlotSpec plot;
        plot.shot = "101";
        plot.signalSpecs = {signal};
        LayoutConfig config;
        config.columns = {{plot}};
        const auto first = fetchMdsSignals(config, DataReadMode::Full);
        config.columns[0][0].shot = "102";
        const auto result = fetchMdsSignals(config, DataReadMode::Full);
        config.columns[0][0].shot = "101";
        const auto restored = fetchMdsSignals(config, DataReadMode::Full);
        shutdownMdsConnectionWorkers();
        return first.size() == 1 && first[0].series.hasData()
               && restored.size() == 1 && restored[0].series.hasData()
               && result.size() == 1 && !result[0].series.hasData()
               && result[0].series.error.contains("102");
    }));
    app.exec();
    return watcher.result() && !readAfterFailedOpen && connections == 1 && validOpens == 2 ? 0 : 1;
}
