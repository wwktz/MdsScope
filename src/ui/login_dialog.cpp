// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/api_auth.hpp"
#include "core/credential_store.hpp"
#include "login_dialog.hpp"
#include "ssh/ssh_tunnel_manager.hpp"
#include "ui/visuals.hpp"
#ifdef Q_OS_MACOS
#include "ui/macos_keychain_restore.hpp"
#endif

#include <QtConcurrent>

#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPointer>
#include <QPushButton>
#include <QStyleOptionButton>
#include <QVBoxLayout>

namespace {
// Each field handles Return explicitly. Keep the same key press from also
// reaching the dialog's default button when Username advances to Password.
class LoginField final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;
protected:
    void keyPressEvent(QKeyEvent* event) override
    {
        QLineEdit::keyPressEvent(event);
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            event->accept();
        }
    }
};

class RememberCheckBox final : public QCheckBox {
public:
    using QCheckBox::QCheckBox;
protected:
    void paintEvent(QPaintEvent* event) override
    {
        QCheckBox::paintEvent(event);
        QStyleOptionButton option;
        initStyleOption(&option);
        const QRect indicator = style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF box = QRectF(indicator).adjusted(0.5, 0.5, -0.5, -0.5);
        const auto group = isEnabled() ? QPalette::Active : QPalette::Disabled;
        const auto colors = QApplication::palette();
        const QColor accent = colors.color(group, QPalette::Highlight);
        painter.setPen(isChecked() ? accent : colors.color(group, QPalette::Mid));
        painter.setBrush(isChecked() ? accent : colors.color(group, QPalette::Base));
        painter.drawRoundedRect(box, 3, 3);
        if (isChecked()) {
            painter.translate(box.topLeft());
            painter.scale(box.width(), box.height());
            painter.setPen(QPen(colors.color(group, QPalette::HighlightedText),
                                0.13, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPainterPath tick;
            tick.moveTo(0.22, 0.51);
            tick.lineTo(0.42, 0.72);
            tick.lineTo(0.79, 0.28);
            painter.drawPath(tick);
        }
    }
};
}

LoginDialog::LoginDialog(QString rootPath, SshTunnelManager& tunnel, QWidget* parent, bool allowSkip)
    : QDialog(parent), rootPath_(std::move(rootPath)), tunnel_(tunnel)
{
    setWindowTitle(tr("Sign in"));
    setModal(true);
    setMinimumWidth(360);
#ifdef Q_OS_MACOS
    setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));
#endif
    const auto palette = QApplication::palette();
    const auto secondaryText = palette.color(QPalette::Disabled, QPalette::WindowText);
    setStyleSheet(QStringLiteral(
        "QLabel, QCheckBox { background: transparent; }"
        "QLabel#subtitle, QCheckBox:disabled { color: %1; }"
        "QLabel#error { color: %4; }"
        "QLineEdit { padding: 5px 8px; border-radius: 5px; }"
        "QCheckBox { spacing: 6px; }"
        "QPushButton { padding: 4px 12px; border-radius: 5px; }"
        "QPushButton#primary:enabled { background: %2; color: %3; border: 1px solid %2; }"
        "QPushButton#primary:pressed { background: palette(link); }"
        "QPushButton#secondary { background: transparent; border: 1px solid transparent; color: %1; }"
        "QPushButton#secondary:hover, QPushButton#secondary:focus { color: palette(text);"
        "  background: palette(alternate-base); border-color: palette(mid); }")
        .arg(secondaryText.name(), palette.color(QPalette::Active, QPalette::Highlight).name(),
             palette.color(QPalette::Active, QPalette::HighlightedText).name(),
             palette.color(QPalette::Window).lightness() < 128 ? "#fca5a5" : "#b42318"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 20);
    layout->setSpacing(0);

    auto* header = new QHBoxLayout;
    header->setSpacing(10);
    auto* icon = new QLabel(this);
    icon->setPixmap(appIcon().pixmap(QSize(40, 40), devicePixelRatioF()));
    header->addWidget(icon);
    auto* heading = new QVBoxLayout;
    heading->setSpacing(2);
    auto* title = new QLabel(tr("Sign in to MdsScope"), this);
    QFont titleFont = font();
    if (titleFont.pointSizeF() > 0) {
        titleFont.setPointSizeF(titleFont.pointSizeF() + 4);
    }
    titleFont.setWeight(QFont::DemiBold);
    title->setFont(titleFont);
    heading->addWidget(title);
    auto* subtitle = new QLabel(tr("Access EAST shot metadata."), this);
    subtitle->setObjectName("subtitle");
    heading->addWidget(subtitle);
    header->addLayout(heading, 1);
    layout->addLayout(header);
    layout->addSpacing(20);

    userEdit_ = new LoginField(this);
    passwordEdit_ = new LoginField(this);
    passwordEdit_->setEchoMode(QLineEdit::Password);
    auto addField = [this, layout](const QString& text, QLineEdit* edit) {
        auto* label = new QLabel(text, this);
        label->setBuddy(edit);
        layout->addWidget(label);
        layout->addSpacing(4);
        layout->addWidget(edit);
    };
    addField(tr("Username"), userEdit_);
    layout->addSpacing(10);
    addField(tr("Password"), passwordEdit_);
    layout->addSpacing(8);
    rememberPassword_ = new RememberCheckBox(tr("Remember password"), this);
    rememberPassword_->setAttribute(Qt::WA_LayoutUsesWidgetRect);
    layout->addWidget(rememberPassword_, 0, Qt::AlignLeft);

    statusLabel_ = new QLabel(this);
    statusLabel_->setObjectName("error");
    statusLabel_->setContentsMargins(0, 8, 0, 0);
    statusLabel_->setWordWrap(true);
    statusLabel_->hide();
    layout->addWidget(statusLabel_);

#ifdef Q_OS_MACOS
    if (macApiNeedsUserAction()) {
        layout->addSpacing(12);
        MacKeychainRestore::addToDialog(this, layout, QStringLiteral(
            "Sign in with the account above, or unlock your saved login."), authorizeMacApiAccess);
    }
#endif

    layout->addSpacing(18);
    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);
    auto* secondary = new QPushButton(allowSkip ? tr("Skip for now") : tr("Sign out"), this);
    secondary->setObjectName("secondary");
    secondary->setAutoDefault(false);
    if (allowSkip) {
        secondary->setToolTip(tr("Continue to MdsScope and configure SSH or sign in later from the toolbar"));
        connect(secondary, &QPushButton::clicked, this, [this] { done(Skipped); });
    } else {
        logoutButton_ = secondary;
        connect(logoutButton_, &QPushButton::clicked, this, &LoginDialog::logout);
    }
    footer->addWidget(secondary);
    footer->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    loginButton_ = new QPushButton(tr("Sign in"), this);
    loginButton_->setObjectName("primary");
    buttons->addButton(loginButton_, QDialogButtonBox::AcceptRole);
    loginButton_->setDefault(true);
    footer->addWidget(buttons);
    layout->addLayout(footer);

    connect(loginButton_, &QPushButton::clicked, this, &LoginDialog::tryLogin);
    connect(passwordEdit_, &QLineEdit::returnPressed, this, &LoginDialog::tryLogin);
    connect(userEdit_, &QLineEdit::returnPressed, passwordEdit_, qOverload<>(&QWidget::setFocus));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    loadProperties();
}

void LoginDialog::loadProperties()
{
    properties_ = readApiSettings(rootPath_);
    CachedAuth auth;
    if (loadApiAuth(&auth)) {
        userEdit_->setText(auth.userName);
        passwordEdit_->setText(auth.password);
        rememberPassword_->setChecked(!auth.password.isEmpty());
        if (logoutButton_) {
            logoutButton_->setVisible(!auth.userName.isEmpty()
                                      || !auth.password.isEmpty()
                                      || !auth.token.isEmpty());
        }
    } else if (logoutButton_) {
        logoutButton_->setVisible(false);
    }
    if (properties_.value("ApiUrl").trimmed().isEmpty()) {
        statusLabel_->setText("Missing API configuration.");
        statusLabel_->show();
        loginButton_->setEnabled(false);
        return;
    }
    statusLabel_->clear();
    statusLabel_->hide();
    if (userEdit_->text().trimmed().isEmpty()) {
        userEdit_->setFocus();
    } else {
        passwordEdit_->setFocus();
    }
}

void LoginDialog::tryLogin()
{
    if (loginInProgress_) {
        return;
    }
    loginInProgress_ = true;
    loginButton_->setEnabled(false);
    loginButton_->setText(tr("Signing in…"));
    statusLabel_->hide();
    submitWhenConnected(userEdit_->text().trimmed(), passwordEdit_->text(), rememberPassword_->isChecked());
}

void LoginDialog::submitWhenConnected(const QString& userName, const QString& password, bool rememberPassword)
{
    if (!isVisible()) return;
    if (tunnel_.preparationInProgress()) {
        connect(&tunnel_, &SshTunnelManager::preparationFinished, this, [this, userName, password, rememberPassword] {
            submitWhenConnected(userName, password, rememberPassword);
        }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
        return;
    }

    QString api;
    QString error;
    // Tunnel setup processes UI events. Cancel may close and destroy the dialog.
    QPointer<LoginDialog> dialog(this);
    const bool ready = tunnel_.prepareUrl(properties_.value("ApiUrl"), &api, &error);
    if (!dialog || !dialog->isVisible()) return;
    if (!ready) {
        loginInProgress_ = false;
        loginButton_->setEnabled(true);
        loginButton_->setText(tr("Sign in"));
        statusLabel_->setText(error.isEmpty() ? tr("Could not connect to the login service.") : error);
        statusLabel_->show();
        return;
    }
    const QString charset = properties_.value("Charset", "UTF-8");
    auto* watcher = new QFutureWatcher<ApiLoginResult>(this);
    connect(watcher, &QFutureWatcher<ApiLoginResult>::finished, this,
            [this, watcher, userName, password, rememberPassword] {
        const ApiLoginResult result = watcher->result();
        watcher->deleteLater();
        if (!isVisible()) return;
        loginInProgress_ = false;
        loginButton_->setText(tr("Sign in"));
        loginButton_->setEnabled(true);
        if (result.ok && !result.token.isEmpty()) {
#ifdef Q_OS_MACOS
            if (!rememberPassword) {
                useApiLoginForSession(userName, result.token);
                accept();
                return;
            }
#endif
            CachedAuth auth;
#ifndef Q_OS_MACOS
            loadApiAuth(&auth);
#endif
            auth.userName = userName;
            auth.password = rememberPassword ? password : QString();
            auth.token = result.token;
            QString saveError;
#ifdef Q_OS_MACOS
            const bool saved = rememberMacApiLogin(auth, &saveError);
#else
            const bool saved = saveCachedAuth(auth, &saveError);
#endif
            if (!saved) {
                statusLabel_->setText(tr("Could not remember this login in %1. %2")
                                      .arg(credentialStoreName(), saveError));
                statusLabel_->show();
                return;
            }
            accept();
            return;
        }
        statusLabel_->setText(result.error.isEmpty() ? QStringLiteral("Failed to login.") : result.error);
        statusLabel_->show();
        userEdit_->clear();
        passwordEdit_->clear();
        userEdit_->setFocus();
    });
    watcher->setFuture(QtConcurrent::run([api, charset, userName, password] {
        return requestApiToken(api, charset, userName, password);
    }));
}

void LoginDialog::logout()
{
    if (!clearCachedApiAuth()) {
        statusLabel_->setText(QStringLiteral("Failed to clear saved login information."));
        statusLabel_->show();
        return;
    }
    done(LoggedOut);
}
