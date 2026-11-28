// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/api_auth.hpp"
#ifdef Q_OS_MACOS
#include "ui/macos_keychain_restore.hpp"
#endif
#include "ssh/ssh_tunnel_manager.hpp"
#include "core/mds_helpers.hpp"
#include "ui/visuals.hpp"
#include "main_window.hpp"
#include "shot_workflow.hpp"
#include "user_preferences.hpp"
#include "refresh_coordinator.hpp"
#include "about_dialog.hpp"
#include "shared.hpp"
#include "ui/login_dialog.hpp"

#include <QLineEdit>
#include <QtConcurrentRun>

namespace {
bool layoutUsesFullRate(const LayoutConfig& config, DataReadMode globalMode)
{
    for (const QVector<PlotSpec>& column : config.columns) {
        for (const PlotSpec& plot : column) {
            for (const SignalSpec& sig : plot.signalSpecs) {
                if (!sig.hidden
                    && effectiveSignalReadMode(globalMode, sig) == DataReadMode::Full) {
                    return true;
                }
            }
        }
    }
    return false;
}
}

void MainWindow::applyShot()
{
    if (!shotEdit_) {
        return;
    }
    const QString shot = shotEdit_->text().trimmed();
    if (shot.isEmpty()) {
        return;
    }
    if (shotEdit_->text() != shot) {
        shotEdit_->setText(shot);
    }
    initialShotPending_ = false;
    shotEdit_->setPlaceholderText({});
    shotEditSessionText_ = shot;
    shotEditSessionActive_ = false;
    pendingShotEditExitKeys_.clear();
    shotEditExitTimer_.stop();
    preferences_->rememberShotExpression(shot);
    refreshShotHistory();
    shotWorkflow_->invalidateLatest();
    setAllPlotShots(shot);
    scheduleShotRefresh();
}

void MainWindow::scheduleShotRefresh()
{
    // A preserved view belongs only to a Rate refresh of the same shot.
    // Never let a queued or in-flight Rate change apply its old X range after
    // Prev/Next has selected a different shot.
    refresh_->discardPreservedRateViews();

    if (!layoutUsesFullRate(config_, globalRateMode_)) {
        refresh_->resetFullShotDebounce();
        refreshData();
        return;
    }

    // Suppress any late old-shot result immediately, but let its transfer run
    // during the short debounce window. It may reach a clean socket boundary
    // before the final shot is known, avoiding an unnecessary abort/reconnect.
    if (refresh_->dataWorkerRunning()) {
        refresh_->suppressDataResults();
    }
    if (refresh_->panelWatcher().isRunning()) {
        refresh_->suppressPanelResults();
    }

    const int debounceMs = refresh_->fullShotDebounceDelay(
        refresh_->dataOrPanelRunning());
    refresh_->startFullShotDebounce(debounceMs);
    setStatus(QString("Shot selected; refreshing after %1 ms pause").arg(debounceMs));
}

void MainWindow::stepShot(int delta)
{
    if (!shotEdit_) {
        return;
    }
    if (shotEditSessionActive_) {
        cancelShotEditSession();
    }
    bool ok = false;
    const int shot = shotEdit_->text().trimmed().toInt(&ok);
    if (!ok) {
        return;
    }
    int next = std::max(0, shot + delta);
    if (delta > 0) {
        bool latestOk = false;
        const QString latestShot = shotWorkflow_->latestShot();
        const int latest = latestShot.trimmed().toInt(&latestOk);
        if (latestOk && next > latest) {
            if (shot != latest && shotEdit_->text() != latestShot) {
                shotEdit_->setText(latestShot);
                applyShot();
            } else {
                setStatus(QString("Already at latest shot %1").arg(latestShot));
            }
            return;
        }
    }
    const QString nextShot = QString::number(next);
    if (shotEdit_->text() != nextShot) {
        shotEdit_->setText(nextShot);
    }
    applyShot();
}

void MainWindow::latestShot()
{
    if (shotEditSessionActive_) {
        cancelShotEditSession();
    }
    // Latest is an active refresh, not a jump to a possibly stale cached value.
    fetchLatestShotAsync(true);
}

#ifdef Q_OS_MACOS
bool MainWindow::applyRestoredCredentials()
{
    sshTunnelManager_->reloadSettings();
    updateSshActionIcon();
    CachedAuth auth;
    if (!loadApiAuth(&auth)) return false;
    if ((auth.token.trimmed().isEmpty() || tokenExpiresSoon(auth.token)) && !auth.userName.isEmpty()
        && !auth.password.isEmpty()) {
        QString apiUrl;
        if (prepareSshUrl(readApiUrl(rootPath_), &apiUrl)) {
            const auto login = requestApiToken(apiUrl, QStringLiteral("UTF-8"), auth.userName, auth.password);
            if (login.ok) {
                auth.token = login.token;
                acceptRenewedApiAuth(auth);
            }
        }
    }
    if (!auth.token.trimmed().isEmpty() && !tokenExpiresSoon(auth.token)) {
        applyLoginSuccessStatus("Saved login restored");
        return true;
    }
    updateLoginActionIcon();
    return false;
}
#endif

void MainWindow::openLoginDialog()
{
    if (loginDialog_) {
        loginDialog_->raise();
        loginDialog_->activateWindow();
        return;
    }
    auto* dialog = new LoginDialog(rootPath_, *sshTunnelManager_, this);
    loginDialog_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::finished, this, [this](int result) {
        loginDialog_.clear();
#ifdef Q_OS_MACOS
        if (result == MacKeychainRestore::Restored) {
            if (!applyRestoredCredentials()) openLoginDialog();
            return;
        }
#endif
        if (result == LoginDialog::LoggedOut) {
            applyLogoutStatus();
        } else if (result == QDialog::Accepted) {
            applyLoginSuccessStatus("Signed in");
        }
    });
    // Let an in-flight startup tunnel finish after the toolbar click returns.
    dialog->show();
}

void MainWindow::openAboutDialog()
{
    showAboutDialog(fontSettings_, this);
}

void MainWindow::refreshApiLogin()
{
    updateLoginActionIcon();
    shotWorkflow_->clearLatest();
    shotWorkflow_->clearSummary();
    shotWorkflow_->invalidateSummary();
    if (isVisible()) updateTopInfoLabels();
}

void MainWindow::applyLoginSuccessStatus(const QString& statusText)
{
    refreshApiLogin();
    emit apiLoginChanged();
    setStatus(statusText);

    const QString currentShot = shotEdit_ ? shotEdit_->text().trimmed() : QString();
    if (currentShot.isEmpty()) {
        // A skipped first login leaves the init layout without a shot. Once
        // login succeeds, obtain the latest shot and let applyShot() refresh
        // the init data through the newly configured SSH connection.
        fetchLatestShotAsync(true);
    } else {
        // Re-login should preserve the shot the user is viewing while
        // reconnecting its MDS sources and metadata with the new credentials.
        refreshData();
    }
}

void MainWindow::applyLogoutStatus()
{
    shotWorkflow_->invalidateLatest();
    refreshApiLogin();
    emit apiLoginChanged();
    setStatus("Logged out");
}

void MainWindow::updateLoginActionIcon()
{
    if (!loginAction_) {
        return;
    }

    CachedAuth auth;
    const bool loggedIn = loadApiAuth(&auth)
        && !auth.token.trimmed().isEmpty()
        && !tokenExpiresSoon(auth.token);
    loginAction_->setIcon(loginIcon(loggedIn));
}

void MainWindow::fetchLatestShotAsync(bool applyLatest)
{
    const bool needsShot = initialShotPending_ && shotEdit_->text().trimmed().isEmpty();
    const auto properties = readApiSettings(rootPath_);
    if (sshTunnelManager_->preparationInProgress()) {
        latestWaitingForTunnel_ = true;
        applyLatestAfterTunnel_ |= applyLatest;
        return;
    }
    if (applyLatest || needsShot) {
        setStatus(tr("Fetching latest shot…"));
    }
    const ShotWorkflow::LatestRequest request =
        shotWorkflow_->beginLatestFetch(applyLatest);
    if (!request.started) {
        return;
    }
    const int generation = request.generation;
    if (properties.value(QStringLiteral("Token")).isEmpty()) {
        finishLatestShot(generation, {{}, true});
        return;
    }
    QString apiUrl;
    if (!prepareSshUrl(properties.value(QStringLiteral("ApiUrl")), &apiUrl)) {
        finishLatestShot(generation, {});
        return;
    }
    auto future = QtConcurrent::run([properties, apiUrl] {
        return ShotMetadataClient::latestShot(apiUrl, properties);
    });
    future.then(this, [this, generation](const LatestShotResult& result) {
        finishLatestShot(generation, result);
    });
}

void MainWindow::finishLatestShot(int generation, const LatestShotResult& result)
{
    const ShotWorkflow::LatestCompletion completion =
        shotWorkflow_->completeLatestFetch(generation, result.shot);
    if (!completion.current) {
        return;
    }
    // Polls may fill an unresolved init tab after login or reconnection.
    // An in-progress edit or an applied historical shot belongs to the user.
    const bool fillInit = initialShotPending_ && shotEdit_->text().trimmed().isEmpty();
    if (!completion.shouldApply && !fillInit) {
        return;
    }
    if (result.shot.isEmpty()) {
        if (result.signInRequired) {
            shotEdit_->setPlaceholderText(tr("Sign in for latest"));
            setStatus(tr("Sign in to get the latest shot, or enter a shot number."));
        } else {
            shotEdit_->setPlaceholderText(tr("Latest unavailable"));
            setStatus(tr("Latest shot unavailable. Check the connection."));
        }
        return;
    }
    initialShotPending_ = false;
    shotEdit_->setPlaceholderText({});
    const QString latestShot = shotWorkflow_->latestShot();
    if (shotEdit_ && shotEdit_->text() != latestShot) {
        shotEdit_->setText(latestShot);
    }
    if (refresh_->initialRefreshDeferred()) {
        preferences_->rememberShotExpression(latestShot);
        refreshShotHistory();
        setAllPlotShots(latestShot);
        setStatus(QString("Preparing MDS connections for shot %1...").arg(latestShot));
        if (prewarmConnections()) {
            return;
        }
        refresh_->cancelDeferredInitialRefresh();
    }
    applyShot();
}

void MainWindow::updateShotControlsFromConfig(const QString& preferredShot)
{
    QString shot = preferredShot.trimmed();
    if (shot.isEmpty()) {
        shot = maxShotInConfig();
    }
    if (!shot.isEmpty()) {
        if (shotEdit_) {
            shotEdit_->setText(shot);
        }
        shotWorkflow_->invalidateLatest();
        setAllPlotShots(shot);
    }
}

void MainWindow::setAllPlotShots(const QString& shot)
{
    updateTabCaption();
    bool changed = false;
    for (auto& col : config_.columns) {
        for (PlotSpec& plot : col) {
            if (plot.shot != shot) {
                plot.shot = shot;
                changed = true;
            }
        }
    }
    if (changed) {
        syncDisplayConfig();
    }
    updateTopInfoLabels();
    setStatus(QString("ShotNo:%1").arg(shot));
}

QString MainWindow::maxShotInConfig() const
{
    int best = -1;
    QString bestText;
    for (const auto& col : config_.columns) {
        for (const PlotSpec& plot : col) {
            bool ok = false;
            const int shot = plot.shot.trimmed().toInt(&ok);
            if (ok && shot > best) {
                best = shot;
                bestText = plot.shot.trimmed();
            }
        }
    }
    return bestText;
}
