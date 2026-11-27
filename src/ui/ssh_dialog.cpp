// SPDX-FileCopyrightText: 2026 Weikang Wang
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ssh_dialog.hpp"
#ifdef Q_OS_MACOS
#include "ui/macos_keychain_restore.hpp"
#endif

#include "ssh/ssh_tunnel_manager.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

SshDialog::SshDialog(SshTunnelManager* manager, QWidget* parent)
    : QDialog(parent), manager_(manager)
{
    setWindowTitle(QStringLiteral("SSH Remote Access"));
    setModal(true);
    setMinimumWidth(460);

    bool needsAuthorization = false;
    auto settings = loadSshSettings(&needsAuthorization);
    if (settings.host.trimmed().isEmpty() && settings.mode == SshMode::Disabled) {
        settings.mode = SshMode::Auto;
        settings.port = 22;
    }

    auto* layout = new QVBoxLayout(this);
    auto* description = new QLabel(
        QStringLiteral("Use SSH automatically when an MDS server is not reachable directly.\n"
                       "Enter a password, select an identity file, or leave both empty to use OpenSSH defaults."), this);
    description->setWordWrap(true);
    layout->addWidget(description);

    auto* form = new QFormLayout;
    modeCombo_ = new QComboBox(this);
    modeCombo_->addItem(QStringLiteral("Disabled"), static_cast<int>(SshMode::Disabled));
    modeCombo_->addItem(QStringLiteral("Automatic fallback"), static_cast<int>(SshMode::Auto));
    modeCombo_->addItem(QStringLiteral("Always use SSH"), static_cast<int>(SshMode::Always));
    modeCombo_->setCurrentIndex(std::max(0, modeCombo_->findData(static_cast<int>(settings.mode))));
    hostEdit_ = new QLineEdit(settings.host, this);
    hostEdit_->setPlaceholderText(QStringLiteral("SSH host, IP, or ~/.ssh/config alias"));
    portSpin_ = new QSpinBox(this);
    portSpin_->setRange(1, 65535);
    portSpin_->setValue(settings.port > 0 ? settings.port : 22);
    userEdit_ = new QLineEdit(settings.user, this);
    userEdit_->setPlaceholderText(QStringLiteral("Optional when defined by SSH config"));
    passwordEdit_ = new QLineEdit(settings.password, this);
    passwordEdit_->setEchoMode(QLineEdit::Password);
    passwordEdit_->setPlaceholderText(QStringLiteral("Optional: use password authentication"));
    identityEdit_ = new QLineEdit(settings.identityFile, this);
    identityEdit_->setPlaceholderText(QStringLiteral("Empty: use default SSH keys / ssh-agent"));
    auto* identityRow = new QWidget(this);
    auto* identityLayout = new QHBoxLayout(identityRow);
    identityLayout->setContentsMargins(0, 0, 0, 0);
    identityLayout->setSpacing(6);
    identityLayout->addWidget(identityEdit_, 1);
    auto* browseIdentity = new QPushButton(QStringLiteral("Browse..."), identityRow);
    identityLayout->addWidget(browseIdentity);
    form->addRow(QStringLiteral("Mode"), modeCombo_);
    form->addRow(QStringLiteral("Host / IP"), hostEdit_);
    form->addRow(QStringLiteral("Port"), portSpin_);
    form->addRow(QStringLiteral("Username"), userEdit_);
    form->addRow(QStringLiteral("Password"), passwordEdit_);
    form->addRow(QStringLiteral("Identity file"), identityRow);
    layout->addLayout(form);

#ifdef Q_OS_MACOS
    const auto clearSavedPassword = [this] {
        if (!passwordEdit_->isModified()) {
            passwordEdit_->clear();
        }
    };
    connect(hostEdit_, &QLineEdit::textEdited, this, clearSavedPassword);
    connect(userEdit_, &QLineEdit::textEdited, this, clearSavedPassword);
    connect(portSpin_, &QSpinBox::valueChanged, this, clearSavedPassword);
#endif
    connect(passwordEdit_, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (!text.isEmpty()) {
            identityEdit_->clear();
        }
    });
    connect(identityEdit_, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (!text.isEmpty()) {
            passwordEdit_->clear();
        }
    });
    connect(browseIdentity, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Select SSH Identity File"),
            identityEdit_->text().trimmed().isEmpty() ? QDir::homePath() + QStringLiteral("/.ssh")
                                                       : identityEdit_->text().trimmed());
        if (!path.isEmpty()) {
            identityEdit_->setText(path);
            passwordEdit_->clear();
        }
    });

    statusLabel_ = new QLabel(this);
    statusLabel_->setWordWrap(true);
    statusLabel_->hide();
    layout->addWidget(statusLabel_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    testButton_ = buttons->addButton(QStringLiteral("Test Connection"), QDialogButtonBox::ActionRole);
#ifdef Q_OS_MACOS
    if (needsAuthorization) {
        MacKeychainRestore::addToDialog(this, layout, QStringLiteral(
            "Enter a new password or leave it empty to use SSH keys. "
            "To retrieve the old settings, choose Use Saved Credentials."), authorizeMacSshSettings);
    }
#endif
    layout->addWidget(buttons);
    connect(testButton_, &QPushButton::clicked, this, &SshDialog::testConnection);
    connect(buttons->button(QDialogButtonBox::Save), &QPushButton::clicked, this, &SshDialog::saveAndAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

SshSettings SshDialog::currentSettings() const
{
    SshSettings settings;
    settings.mode = static_cast<SshMode>(modeCombo_->currentData().toInt());
    settings.host = hostEdit_->text().trimmed();
    settings.port = portSpin_->value();
    settings.user = userEdit_->text().trimmed();
    settings.password = passwordEdit_->text();
    settings.identityFile = identityEdit_->text().trimmed();
    return settings;
}

bool SshDialog::validateSettings(const SshSettings& settings)
{
    if (settings.mode != SshMode::Disabled && settings.host.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("SSH Remote Access"), QStringLiteral("Enter an SSH host or disable SSH."));
        hostEdit_->setFocus();
        return false;
    }
    if (!settings.identityFile.isEmpty()) {
        QString identity = settings.identityFile;
        if (identity == QStringLiteral("~")) {
            identity = QDir::homePath();
        } else if (identity.startsWith(QStringLiteral("~/"))) {
            identity = QDir::home().filePath(identity.mid(2));
        }
        const QFileInfo info(identity);
        if (!info.isFile() || !info.isReadable()) {
            QMessageBox::warning(this, QStringLiteral("SSH Remote Access"), QStringLiteral("The selected identity file is not readable."));
            identityEdit_->setFocus();
            return false;
        }
    }
    return true;
}

bool SshDialog::saveSettings(const SshSettings& settings)
{
    QString saveError;
    if (!storeSshSettings(settings, &saveError)) {
        QMessageBox::warning(
            this,
            QStringLiteral("SSH Remote Access"),
            saveError);
        return false;
    }
    manager_->disconnectAll();
    manager_->reloadSettings();
    return true;
}

void SshDialog::testConnection()
{
    const SshSettings settings = currentSettings();
    if (!validateSettings(settings)) {
        return;
    }
#ifndef Q_OS_MACOS
    if (!saveSettings(settings)) {
        return;
    }
#endif
    if (settings.mode == SshMode::Disabled) {
        statusLabel_->setText(QStringLiteral("SSH is disabled."));
        statusLabel_->show();
        return;
    }
    testButton_->setEnabled(false);
    statusLabel_->setText(QStringLiteral("Testing SSH login..."));
    statusLabel_->show();
    QString error;
#ifdef Q_OS_MACOS
    SshTunnelManager testManager;
    const bool ok = testManager.testConnection(settings, &error);
#else
    const bool ok = manager_->testConnection(settings, &error);
#endif
    statusLabel_->setText(ok ? QStringLiteral("SSH login succeeded.") : error);
    statusLabel_->setStyleSheet(ok ? QStringLiteral("color: #15803d;") : QStringLiteral("color: #b91c1c;"));
    testButton_->setEnabled(true);
}

void SshDialog::saveAndAccept()
{
    const SshSettings settings = currentSettings();
    if (validateSettings(settings) && saveSettings(settings)) {
        accept();
    }
}
