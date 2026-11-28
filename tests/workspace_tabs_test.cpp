// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "app/theme_runtime.hpp"
#include "core/app_paths.hpp"
#include "core/theme_mode.hpp"
#include "ui/main_window/main_window.hpp"
#include "ui/main_window/user_preferences.hpp"
#include "ui/workspace_window.hpp"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QTimer>
#include <QLineEdit>
#include <QSettings>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTabBar>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>
#include <QToolButton>
#ifdef Q_OS_MACOS
#include "core/api_auth.hpp"
#include "ui/login_dialog.hpp"
#include "ssh/ssh_tunnel_manager.hpp"
#include "core/credential_store.hpp"
#include <QTcpServer>
#include <QTcpSocket>

class SshTunnelManagerTestAccess {
public:
    static void setPreparing(SshTunnelManager& manager, bool busy)
    {
        manager.preparationInProgress_ = busy;
        if (!busy) emit manager.preparationFinished();
    }
};
#endif

namespace {
void press(QWidget* target, Qt::Key key, Qt::KeyboardModifiers modifier = Qt::ControlModifier)
{
    QKeyEvent event(QEvent::KeyPress, key, modifier);
    QApplication::sendEvent(target, &event);
}

bool expect(bool result, const char* message)
{
    if (!result) qCritical("%s", message);
    return result;
}

QLineEdit* shotInput(QWidget* page)
{
    for (auto* combo : page->findChildren<QComboBox*>()) {
        if (combo->isEditable()) return combo->lineEdit();
    }
    return nullptr;
}

template<typename Check>
bool waitFor(Check check)
{
    QElapsedTimer timer;
    timer.start();
    while (!check() && timer.elapsed() < 4000) {
        QApplication::processEvents();
        QThread::msleep(2);
    }
    return check();
}

}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QTemporaryDir root;
    if (!root.isValid()) return 1;
    app.setApplicationName("MdsScopeWorkspaceTabsTest");
    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, root.path());
    qputenv("MDSSCOPE_CREDENTIAL_PROFILE", "mdsscope-test-" + QUuid::createUuid().toByteArray());
    installThemeRuntime(app);
    QDir().mkpath(root.filePath("environment"));
    QFile init(root.filePath("environment/init.toml"));
    if (!init.open(QIODevice::WriteOnly)) return 1;
    init.write("version = 1\n[[panels]]\ncolumn = 1\nrow = 1\ntitle = \"Tab fixture\"\n");
    init.close();

#ifdef Q_OS_MACOS
    // A session-only fixture exercises the HTTP and UI paths without a saved password.
    beginMacKeychainSession();
    if (!useApiLoginForSession("fixture", "local-test-token")) return 1;
    QTcpServer api;
    if (!api.listen(QHostAddress::LocalHost)) return 1;
    QFile endpoint(root.filePath("APIurl"));
    if (!endpoint.open(QIODevice::WriteOnly)) return 1;
    endpoint.write("http://127.0.0.1:" + QByteArray::number(api.serverPort()));
    endpoint.close();
    int loginRequests = 0;
    QByteArray shot = "154321";
    QObject::connect(&api, &QTcpServer::newConnection, &api, [&] {
        while (auto* socket = api.nextPendingConnection()) {
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, &shot, &loginRequests] {
                if (!socket->peek(socket->bytesAvailable()).contains("\r\n\r\n")) return;
                const auto request = socket->readAll();
                const bool latest = request.startsWith("POST /treeShot ");
                QByteArray body = "{}";
                if (latest && !shot.isEmpty()) {
                    body = "{\"code\":20000,\"data\":" + shot + "}";
                } else if (request.startsWith("POST /login ")) {
                    ++loginRequests;
                    body = R"({"code":20000,"data":{"token":"local-test-token"}})";
                } else if (request.startsWith("POST /pcsEastTree ")) {
                    body = request.contains("Bearer local-test-token")
                        ? R"({"code":"20000","data":{"pcrl01":403,"shot_len":7.5,"iv":7700,"curr_time":"08:16:30"}})"
                        : R"({"code":21000,"message":"token expired"})";
                }
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        }
    });
#endif

    // Each tab owns its own preferences object, backed by the same settings file.
    const QString prefsPath = root.filePath("directory-test.ini");
    const QString openDir = root.filePath("experiments/run 1/configs");
    const QString saveDir = root.filePath("copies");
    if (!QDir().mkpath(openDir) || !QDir().mkpath(saveDir)) return 1;
    QSettings(prefsPath, QSettings::IniFormat).setValue("files/last_dir", openDir);
    UserPreferences firstTabPrefs(prefsPath);
    UserPreferences secondTabPrefs(prefsPath);
    firstTabPrefs.rememberSavedConfig(QDir(saveDir).filePath("copy.toml"));
    if (!expect(secondTabPrefs.openConfigDir(root.path()) == openDir
                    && secondTabPrefs.saveConfigDir(root.path()) == saveDir,
                "Save As replaced the last open directory from an existing installation")) return 1;
    const QString nestedDir = QDir(openDir).filePath("nested");
    if (!QDir().mkpath(nestedDir)) return 1;
    secondTabPrefs.rememberOpenedConfig(QDir(nestedDir).filePath("run.webscp"));
    if (!expect(firstTabPrefs.openConfigDir(root.path()) == nestedDir
                    && UserPreferences(prefsPath).openConfigDir(root.path()) == nestedDir,
                "The full open directory was not shared and persisted")) return 1;

    WorkspaceWindows windows(root.path());
    auto& window = *windows.openWindow();
    window.resize(900, 600);
    window.show();
    auto* tabs = window.findChild<QTabBar*>("workspaceTabs");
    auto* pages = window.findChild<QStackedWidget*>();
    auto* first = pages->currentWidget();
    auto* input = shotInput(first);
    if (!expect(tabs->count() == 1 && input && first->window() == &window, "First page was not embedded")) return 1;
    // Startup init loading is intentionally deferred beyond the first frame.
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 70) {
        app.processEvents();
        QThread::msleep(1);
    }
#ifdef Q_OS_MACOS
    bool ok = expect(waitFor([&] { return input->text() == "154321"; }), "Startup did not apply the latest HTTP shot");
    ok &= expect(tabs->tabToolTip(0) == "init · 154321", "Initial tab caption missed the fetched shot");
    shot = "154322";
#else
    bool ok = expect(tabs->tabToolTip(0) == "init", "First tab did not load init");
#endif
#ifdef Q_OS_MACOS
    const auto closeSide = QTabBar::LeftSide;
#else
    const auto closeSide = static_cast<QTabBar::ButtonPosition>(
        tabs->style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, tabs));
#endif
    const QString originalCaption = tabs->tabText(0);
    auto* addTab = window.findChild<QToolButton*>("tabAdd");
    if (!expect(addTab, "Missing new-tab button")) return 1;
    for (const QString& caption : {QStringLiteral("init"), QStringLiteral("Plasma current · 154321")}) {
        tabs->setTabText(0, caption);
        app.processEvents();
        const auto tab = tabs->tabRect(0);
        auto* close = tabs->tabButton(0, closeSide);
        ok &= expect(tabs->width() == tab.width(),
                     "A single tab left unused space before the new-tab button");
        ok &= expect(close && close->size() == addTab->size() && close->width() >= 24
                         && qAbs(close->mapToGlobal(close->rect().center()).y()
                                 - addTab->mapToGlobal(addTab->rect().center()).y()) <= 1
                         && tab.contains(close->geometry().center())
                         && tab.width() <= tabs->fontMetrics().horizontalAdvance(caption) + close->width() + 24,
                     "Tab buttons were misaligned or the tab did not fit its caption");
    }
    tabs->setTabText(0, originalCaption);
    input->setText("4242");
    press(input, Qt::Key_T);
    if (!expect(tabs->count() == 2 && pages->currentIndex() == 1, "New tab shortcut failed from shot input")) return 1;
    auto* second = pages->currentWidget();
    auto* secondInput = shotInput(second);
    timer.restart();
    while (timer.elapsed() < 70) {
        app.processEvents();
        QThread::msleep(1);
    }
#ifdef Q_OS_MACOS
    ok &= expect(secondInput && waitFor([&] { return secondInput->text() == "154322"; }),
                 "New tab did not fetch the newer server shot");
    shot.clear();
    press(second, Qt::Key_T);
    auto* retryPage = pages->currentWidget();
    auto* retryInput = shotInput(retryPage);
    ok &= expect(waitFor([&] { return retryInput->placeholderText() == "Latest unavailable"; }),
                 "Empty service response was not reported");
    shot = "154323";
    press(retryPage, Qt::Key_2);
    press(second, Qt::Key_3);
    ok &= expect(waitFor([&] { return retryInput->text() == "154323"; }),
                 "A recovered connection did not fill the pending init shot");
    auto* closeTab = qobject_cast<QToolButton*>(tabs->tabButton(2, QTabBar::LeftSide));
    if (!expect(closeTab && !tabs->tabButton(2, QTabBar::RightSide), "Expected a single tab close button")) return 1;
    closeTab->click();
    ok &= expect(pages->count() == 2 && pages->currentWidget() == second, "Tab close button removed the wrong page");
#endif
    ok &= expect(tabs->tabToolTip(1).startsWith("init") && secondInput && secondInput->text() != "4242",
                 "New tab inherited the first tab's shot or failed to load init");
    press(second, Qt::Key_1);
    ok &= expect(pages->currentWidget() == first && input->text() == "4242", "Switching tabs lost the shot draft");
    press(first, Qt::Key_9);
    ok &= expect(pages->currentWidget() == first, "Out-of-range tab selection changed the active page");
    press(first, Qt::Key_2);

    press(second, Qt::Key_N);
    WorkspaceWindow* other = nullptr;
    for (QWidget* top : QApplication::topLevelWidgets()) {
        auto* candidate = qobject_cast<WorkspaceWindow*>(top);
        if (candidate && candidate != &window && candidate->isVisible()) other = candidate;
    }
    if (!expect(other && tabs->count() == 2, "New window shortcut mutated the current window")) return 1;
    auto* otherPages = other->findChild<QStackedWidget*>();
    press(otherPages->currentWidget(), Qt::Key_T);
    ok &= expect(otherPages->count() == 2 && tabs->count() == 2, "New window did not own its tabs");
    press(otherPages->currentWidget(), Qt::Key_W, Qt::ControlModifier | Qt::ShiftModifier);
    ok &= expect(!other->isVisible() && window.isVisible() && tabs->count() == 2,
                 "Close window must only close the current window and its tabs");
    window.activateWindow();

    auto* header = window.findChild<QWidget*>("workspaceTitleBar");
    setMdsScopeThemeMode(ThemeMode::Light);
    app.processEvents();
    const auto light = header->grab().toImage().pixelColor(header->width() / 2, 2);
    setMdsScopeThemeMode(ThemeMode::Dark);
    app.processEvents();
    const auto dark = header->grab().toImage().pixelColor(header->width() / 2, 2);
    ok &= expect(light.lightness() > dark.lightness() + 60, "Title bar did not follow the app theme");

    // Reassign the action as the shortcut editor does; other open pages must see it.
    auto bindings = defaultShortcutBindings();
    for (auto& binding : bindings) {
        if (binding.command == ShortcutCommand::CloseTab) {
            binding.sequence = QKeySequence("Alt+F8");
            binding.alternative = {};
        }
    }
    auto* current = qobject_cast<MainWindow*>(second);
    current->applyShortcutBindings(bindings);
    current->shortcutBindingsChanged(bindings);
    press(second, Qt::Key_W);
    ok &= expect(pages->count() == 2, "Former close shortcut still closed a tab");
    press(secondInput, Qt::Key_F8, Qt::AltModifier);
    ok &= expect(pages->count() == 1 && pages->currentWidget() == first, "Closing active tab removed the wrong page");
    press(first, Qt::Key_F8, Qt::AltModifier);
    ok &= expect(!window.isVisible() && tabs->count() == 0, "Last tab did not close the window");
#ifdef Q_OS_MACOS
    if (!useApiLoginForSession({}, {})) return 1;
#endif
    auto* fresh = windows.openWindow();
    auto* freshPages = fresh->findChild<QStackedWidget*>();
    ok &= expect(freshPages->count() == 1 && shotInput(freshPages->currentWidget())->text() != "4242",
                 "Reopening the window did not start fresh");
#ifdef Q_OS_MACOS
    auto* freshInput = shotInput(freshPages->currentWidget());
    ok &= expect(waitFor([&] { return freshInput->placeholderText() == "Sign in for latest"; })
                     && freshInput->text().isEmpty(), "Skipped login supplied a spurious latest shot");
    freshInput->setText("154324");
    freshInput->returnPressed();
    press(freshInput, Qt::Key_T);
    auto* nextInput = shotInput(freshPages->currentWidget());
    ok &= expect(waitFor([&] { return nextInput->placeholderText() == "Sign in for latest"; })
                     && nextInput->text().isEmpty(), "New tab substituted an earlier shot");
    nextInput->setText("154325");
    nextInput->returnPressed();
    auto* details = freshPages->currentWidget()->findChild<QToolButton*>("shotSummaryAction");
    if (!expect(details && details->text() == "Sign in for shot details", "Missing signed-out summary action")) return 1;
    auto* page = freshPages->currentWidget();
    QAction* toolbarLogin = nullptr;
    for (auto* action : page->findChildren<QAction*>()) {
        if (action->text() == "Login") toolbarLogin = action;
    }
    auto* tunnel = windows.findChild<SshTunnelManager*>();
    if (!expect(toolbarLogin && tunnel, "Missing toolbar Login or shared SSH manager")) return 1;
    SshTunnelManagerTestAccess::setPreparing(*tunnel, true);
    toolbarLogin->trigger();
    auto* login = qobject_cast<LoginDialog*>(app.activeModalWidget());
    if (!expect(login && login->isVisible(), "The first toolbar click must show Login during SSH setup")) return 1;
    toolbarLogin->trigger();
    ok &= expect(app.activeModalWidget() == login && page->findChildren<LoginDialog*>().size() == 1,
                 "Repeated Login opened a second dialog");
    const auto submit = [](LoginDialog* form) {
        const auto fields = form->findChildren<QLineEdit*>();
        fields[0]->setText("fixture");
        fields[1]->setText("fixture-password");
        form->findChild<QCheckBox*>()->setChecked(false);
        form->findChild<QPushButton*>("primary")->click();
    };
    submit(login);
    login->reject();
    SshTunnelManagerTestAccess::setPreparing(*tunnel, false);
    app.processEvents();
    ok &= expect(loginRequests == 0, "A canceled login sent credentials");
    SshTunnelManagerTestAccess::setPreparing(*tunnel, true);
    details->click();
    login = qobject_cast<LoginDialog*>(app.activeModalWidget());
    if (!expect(login && login->isVisible(), "Shot details sign-in did not open")) return 1;
    submit(login);
    app.processEvents();
    ok &= expect(loginRequests == 0 && !login->findChild<QPushButton*>("primary")->isEnabled(),
                 "Login did not wait for the in-progress route");
    SshTunnelManagerTestAccess::setPreparing(*tunnel, false);
    const auto hasSummary = [](QWidget* page) {
        QStringList labels;
        for (auto* label : page->findChildren<QLabel*>()) labels.append(label->text());
        return labels.contains("Ip: 403 KA") && labels.contains("Pulse: 7.5 s")
            && labels.contains("It: 7700 A") && labels.contains("Time: 08:16:30");
    };
    ok &= expect(waitFor([&] { return hasSummary(freshPages->currentWidget()); }) && loginRequests == 1,
                 "Signing in did not fill the four metadata fields on the same shot");
    press(nextInput, Qt::Key_1);
    ok &= expect(waitFor([&] { return hasSummary(freshPages->currentWidget()); }),
                 "Previously open tab did not pick up the signed-in session");
#endif
    const auto originalFonts = loadFontSettings(root.path());
    auto* editingPage = freshPages->currentWidget();
    QAction* appearance = nullptr;
    for (auto* action : editingPage->findChildren<QAction*>()) {
        if (action->text() == "Customize appearance") appearance = action;
    }
    if (!expect(appearance, "Missing appearance action")) return 1;
    auto* otherWindow = windows.openWindow();
    auto* otherPage = otherWindow->findChild<MainWindow*>();
    const int uiSize = originalFonts.uiSize == 18 ? 19 : 18;
    const QList<int> sizes{16, 17, 15, uiSize};
    QTimer::singleShot(0, [&] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!dialog) qFatal("Appearance action did not open its dialog");
        const auto boxes = dialog->findChildren<QSpinBox*>();
        ok &= expect(boxes.size() == sizes.size(), "Missing font size fields");
        for (int i = 0; i < qMin(boxes.size(), sizes.size()); ++i) {
            auto* box = boxes[i];
            auto* edit = box->findChild<QLineEdit*>();
            if (!expect(edit && edit->isVisible() && edit->width() >= edit->fontMetrics().horizontalAdvance("28") + 4,
                        "The font size editor clips two-digit sizes")) {
                ok = false;
                continue;
            }
            box->setFocus();
            box->selectAll();
            for (const QChar digit : QString::number(sizes[i])) {
                QKeyEvent key(QEvent::KeyPress, Qt::Key_0 + digit.digitValue(), Qt::NoModifier, QString(digit));
                QApplication::sendEvent(box, &key);
            }
            ok &= expect(box->value() == sizes[i], "Could not type a font size");
        }
        dialog->accept();
    });
    appearance->trigger();
    const auto saved = loadFontSettings(root.path());
    ok &= expect(saved.legendSize == sizes[0] && saved.axisSize == sizes[1]
                     && saved.unitSize == sizes[2] && saved.uiSize == uiSize,
                 "The four edited font sizes were not saved");
    ok &= expect(editingPage->font().pointSize() == uiSize && otherPage->font().pointSize() == uiSize,
                 "An open workspace missed the updated UI font");
    saveFontSettings(root.path(), originalFonts);

    // When every tab has the short startup title, scroll arrows must not cover the last title.
    otherWindow->addTab();
    otherWindow->addTab();
    app.processEvents();
    auto* shortTabs = otherWindow->findChild<QTabBar*>("workspaceTabs");
    for (int i = 0; i < shortTabs->count(); ++i) shortTabs->setTabText(i, "init");
    app.processEvents();
    ok &= expect(shortTabs->count() == 3 && shortTabs->width() >= shortTabs->sizeHint().width(),
                 "The workspace did not allocate room for three short tabs");
    for (auto* button : shortTabs->findChildren<QToolButton*>()) {
        ok &= expect(button->arrowType() == Qt::NoArrow || !button->isVisible(),
                     "Scroll arrows covered an init title despite all tabs fitting");
    }
    return ok ? 0 : 1;
}
