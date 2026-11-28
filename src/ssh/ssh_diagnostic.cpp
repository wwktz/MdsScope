// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ssh_diagnostic.hpp"
#include "ssh_tunnel_manager.hpp"
#include "core/api_auth.hpp"
#include "core/credential_store.hpp"
#include "core/environment_io.hpp"
#include "core/mds_helpers.hpp"
#include "core/shot_metadata_client.hpp"
#include "mds/mds_client.hpp"

#include <QTextStream>
#include <QElapsedTimer>

int runSshTunnelBenchmark(const QString& configPath, const QString& shotOverride)
{
    QTextStream out(stdout);
    QTextStream err(stderr);

    QString parseError;
    LayoutConfig source = parseEnvironment(configPath, &parseError);
    if (!parseError.isEmpty()) {
        err << "Cannot load SSH benchmark config: " << parseError << Qt::endl;
        return 2;
    }
    if (!shotOverride.trimmed().isEmpty()) {
        for (auto& column : source.columns) {
            for (PlotSpec& plot : column) {
                plot.shot = shotOverride.trimmed();
                for (SignalSpec& signal : plot.signalSpecs) {
                    signal.shot.clear();
                }
            }
        }
    }
    source = expandedShotLayout(source);

    SshTunnelManager manager;
    if (manager.settings().mode == SshMode::Disabled || manager.settings().host.trimmed().isEmpty()) {
        err << "SSH is disabled or not configured in the encrypted user cache." << Qt::endl;
        return 2;
    }

    LayoutConfig prepared;
    QString error;
    QElapsedTimer tunnelTimer;
    tunnelTimer.start();
    if (!manager.prepareLayout(source, &prepared, &error)) {
        err << "SSH tunnel setup failed after "
            << tunnelTimer.elapsed() << " ms: " << error << Qt::endl;
        return 3;
    }
    const qint64 tunnelMs = tunnelTimer.elapsed();

    int ok = 0;
    int empty = 0;
    int failed = 0;
    qint64 points = 0;
    const QVector<LoadedSignal> loaded = fetchMdsSignals(prepared, DataReadMode::Thin);
    for (const LoadedSignal& item : loaded) {
        points += item.series.pointCount();
        if (!item.series.error.isEmpty()) {
            ++failed;
        } else if (!item.series.hasData()) {
            ++empty;
        } else {
            ++ok;
        }
    }

    out << "ssh-tunnel"
        << "\ttunnel_ms=" << tunnelMs
        << "\tok=" << ok
        << "\tempty=" << empty
        << "\tfailed=" << failed
        << "\tsignals=" << loaded.size()
        << "\tpoints=" << points << Qt::endl;
    return ok > 0 ? 0 : 1;
}

int runSshApiTest(const QString& rootPath)
{
    QTextStream out(stdout);
    QTextStream err(stderr);
    const auto properties = readApiSettings(rootPath);
    const QString originalApi = properties.value(QStringLiteral("ApiUrl")).trimmed();
    const QString token = properties.value(QStringLiteral("Token")).trimmed();
    if (originalApi.isEmpty()) {
        err << "Missing EAST API URL." << Qt::endl;
        return 2;
    }
    if (token.isEmpty()) {
#ifdef Q_OS_MACOS
        if (macApiNeedsUserAction()) {
            err << "Access to the saved login was not granted." << Qt::endl;
        } else
#endif
        {
            err << "No API login token is available." << Qt::endl;
        }
        return 2;
    }

    SshTunnelManager manager;
    QString api;
    QString error;
    if (!manager.prepareUrl(originalApi, &api, &error)) {
        err << "SSH API tunnel setup failed: " << error << Qt::endl;
        return 3;
    }
    const auto latest = ShotMetadataClient::latestShot(api, properties);
    if (latest.shot.isEmpty()) {
        err << (latest.signInRequired ? "Sign in to get the latest shot." : "Latest shot unavailable.") << Qt::endl;
        return 4;
    }
    out << "ssh-api\tlatest=" << latest.shot << Qt::endl;
    const auto summary = ShotMetadataClient::loadSummary(latest.shot, api, properties);
    if (summary.status != SummaryStatus::Ready) {
        err << "Shot summary unavailable for " << latest.shot << Qt::endl;
        return 5;
    }
    out << "ip=" << summary.ip << "\tpulse=" << summary.pulse
        << "\tit=" << summary.it << "\ttime=" << summary.time << Qt::endl;
    return 0;
}
